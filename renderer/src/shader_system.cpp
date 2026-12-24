// Implements shader system behavior for the Engine renderer system.

#include "engine/renderer/shader_system.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/content/asset_type_table.h"
#include "engine/core/diagnostic.h"
#include "engine/core/hash.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"
#include "engine/renderer/render_device.h"
#include "program_capacity.h"

namespace engine::renderer {

namespace {

// Every program the renderer may hold goes through this table.
constexpr std::size_t kMaxShaderPrograms = kMaxPrograms;
constexpr std::size_t kMaxPathLength = 128U;
constexpr std::size_t kMaxShaderVariants = kMaxShaderPrograms;
constexpr std::size_t kMaxShaderDefines = 16U;
constexpr std::size_t kMaxDefineNameLength = 48U;
constexpr std::size_t kMaxDefineValueLength = 64U;
constexpr const char *kEnabledDefineValue = "1";

/// Stores copied shader define strings for reloadable variants.
struct ShaderDefineCopy final {
  char name[kMaxDefineNameLength] = {};
  char value[kMaxDefineValueLength] = {};
  ShaderStages stages = ShaderStages::Both;
};

/// Copies a shader VFS path into a registry entry.
void safe_copy_path(char *dst, const char *src) noexcept {
  core::copy_string(dst, kMaxPathLength, src);
}

/// Stores one cached shader variant key and its compiled program handle.
struct ShaderVariantEntry final {
  bool active = false;
  ShaderVariantKey key{};
  ShaderProgramHandle handle{};
};

struct ShaderEntry final {
  bool active = false;
  std::uint32_t generation = 1U;
  char vertPath[kMaxPathLength] = {};
  char fragPath[kMaxPathLength] = {};
  ShaderDefineCopy defines[kMaxShaderDefines] = {};
  std::size_t defineCount = 0U;
  DeviceProgramHandle deviceProgram{};
  // The cooked binary paths the last successful load linked, watched by
  // check_shader_reload so a recook hot-reloads the program.
  char watchVertPath[kMaxPathLength * 2U] = {};
  char watchFragPath[kMaxPathLength * 2U] = {};
  // Mtimes of the last *attempted* input generation, not the last success:
  // a failed relink records them too, so a corrupt recook is diagnosed once
  // and retried only when the cooked files change again — the poll runs
  // every rendered frame and must not repeat file reads, link attempts, and
  // error logs for content already known bad. deviceProgram independently
  // keeps the last successful link across failed attempts.
  std::int64_t vertMtime = 0;
  std::int64_t fragMtime = 0;
};

ShaderEntry g_entries[kMaxShaderPrograms] = {};
ShaderVariantEntry g_variants[kMaxShaderVariants] = {};
bool g_initialized = false;

/// Never reset, so external caches always observe a change after any
/// relink — including one that straddles a shader-system restart.
std::uint64_t g_reloadEpoch = 0U;

std::uint32_t next_generation(std::uint32_t generation) noexcept {
  ++generation;
  return generation == 0U ? 1U : generation;
}

/// Empties `entry`, whose program the caller has released, and gives it
/// `generation`.
void clear_shader_entry(ShaderEntry &entry, std::uint32_t generation) noexcept {
  // WORKAROUND: GCC 13.3 and 14.2 crash on the second `x = T{}` in one file
  // when T holds a defaulted array of structs with a default that is no
  // literal, here ShaderDefineCopy::stages; 13.4 and 15.1 do not. Assigning
  // a named value is safe with all of them.
  const ShaderEntry empty{};
  entry = empty;
  entry.generation = generation;
}

void reset_shader_entry(std::size_t index) noexcept {
  clear_shader_entry(g_entries[index],
                     next_generation(g_entries[index].generation));
}

bool is_current_handle(ShaderProgramHandle handle) noexcept {
  if ((handle.id == 0U) || (handle.id > kMaxShaderPrograms) ||
      !g_initialized) {
    return false;
  }

  const ShaderEntry &entry = g_entries[handle.id - 1U];
  return entry.active && (entry.generation == handle.generation);
}

/// Returns the effective value used for valueless shader defines.
const char *normalized_define_value(const ShaderDefine &define) noexcept {
  if ((define.value == nullptr) || (define.value[0] == '\0')) {
    return "1";
  }
  return define.value;
}

/// Checks whether a string fits in a fixed-size copied field.
bool string_fits(const char *text, std::size_t fieldSize) noexcept {
  if ((text == nullptr) || (fieldSize == 0U)) {
    return false;
  }

  std::size_t i = 0U;
  while ((i < fieldSize) && (text[i] != '\0')) {
    ++i;
  }
  return i < fieldSize;
}

/// Compares two shader defines by their normalized name and value.
int compare_shader_define(const ShaderDefine &a,
                          const ShaderDefine &b) noexcept {
  const int nameOrder = std::strcmp(a.name, b.name);
  if (nameOrder != 0) {
    return nameOrder;
  }
  return std::strcmp(normalized_define_value(a),
                     normalized_define_value(b));
}

/// Validates one shader define before it is copied or hashed.
bool validate_shader_define(const ShaderDefine &define) noexcept {
  if ((define.name == nullptr) || (define.name[0] == '\0')) {
    return false;
  }
  if (!string_fits(define.name, kMaxDefineNameLength)) {
    return false;
  }
  return string_fits(normalized_define_value(define), kMaxDefineValueLength);
}

/// Validates a variant descriptor before cache lookup or compilation.
bool validate_shader_variant_desc(const ShaderVariantDesc &desc) noexcept {
  if ((desc.vertPath == nullptr) || (desc.fragPath == nullptr)) {
    return false;
  }
  if (!string_fits(desc.vertPath, kMaxPathLength) ||
      !string_fits(desc.fragPath, kMaxPathLength)) {
    return false;
  }
  if (desc.defineCount > kMaxShaderDefines) {
    return false;
  }
  if ((desc.defineCount > 0U) && (desc.defines == nullptr)) {
    return false;
  }

  for (std::size_t i = 0U; i < desc.defineCount; ++i) {
    if (!validate_shader_define(desc.defines[i])) {
      return false;
    }
    for (std::size_t j = i + 1U; j < desc.defineCount; ++j) {
      if ((desc.defines[j].name != nullptr) &&
          (std::strcmp(desc.defines[i].name, desc.defines[j].name) == 0)) {
        return false;
      }
    }
  }

  return true;
}

/// Adds a null-terminated string plus a separator to an FNV-1a hash.
void hash_string(std::uint64_t &hash, const char *text) noexcept {
  for (std::size_t i = 0U; text[i] != '\0'; ++i) {
    hash = core::fnv1a_64_append(hash, static_cast<std::uint8_t>(text[i]));
  }
  hash = core::fnv1a_64_append(hash, 0U);
}

/// Sorts shader define pointers so a define set has an order-independent key.
void sort_shader_defines(
    std::array<const ShaderDefine *, kMaxShaderDefines> &sorted,
    std::size_t count) noexcept {
  for (std::size_t i = 1U; i < count; ++i) {
    const ShaderDefine *current = sorted[i];
    std::size_t j = i;
    while ((j > 0U) && (compare_shader_define(*current, *sorted[j - 1U]) < 0)) {
      sorted[j] = sorted[j - 1U];
      --j;
    }
    sorted[j] = current;
  }
}

/// Copies descriptor defines into a reloadable shader registry entry.
void copy_shader_defines(ShaderEntry &entry, const ShaderDefine *defines,
                         std::size_t defineCount) noexcept {
  entry.defineCount = defineCount;
  for (std::size_t i = 0U; i < defineCount; ++i) {
    core::copy_string(entry.defines[i].name, kMaxDefineNameLength,
                     defines[i].name);
    core::copy_string(entry.defines[i].value, kMaxDefineValueLength,
                     normalized_define_value(defines[i]));
    entry.defines[i].stages = defines[i].stages;
  }
}

/// Removes cached variant keys that reference a shader program handle.
void remove_variants_for_handle(ShaderProgramHandle handle) noexcept {
  for (auto &variant : g_variants) {
    if (variant.active && (variant.handle == handle)) {
      variant = ShaderVariantEntry{};
    }
  }
}

/// The cache key of a loaded entry's paths and defines.
ShaderVariantKey entry_variant_key(const ShaderEntry &entry) noexcept {
  ShaderDefine defines[kMaxShaderDefines] = {};
  for (std::size_t i = 0U; i < entry.defineCount; ++i) {
    defines[i] = ShaderDefine{entry.defines[i].name, entry.defines[i].value,
                              entry.defines[i].stages};
  }
  return shader_variant_key(ShaderVariantDesc{entry.vertPath, entry.fragPath,
                                              defines, entry.defineCount});
}

/// The one of `moves` whose source was at `path`; nullptr when it did not
/// move.
const ShaderSourceMove *find_source_move(const ShaderSourceMove *moves,
                                         std::size_t count,
                                         const char *path) noexcept {
  for (std::size_t i = 0U; i < count; ++i) {
    if (std::strcmp(moves[i].from, path) == 0) {
      return &moves[i];
    }
  }
  return nullptr;
}

/// Whether `define` changes `stage`, one of a program's two.
bool changes_stage(const ShaderDefineCopy &define,
                   ShaderStages stage) noexcept {
  return (static_cast<std::uint8_t>(define.stages) &
          static_cast<std::uint8_t>(stage)) != 0U;
}

/// Points one stage of an entry where `move`, the one of its source, puts
/// it, and its watch, the cooked binary it linked, at the same binary there;
/// nothing for a source that did not move. A binary whose new path does not
/// fit is not watched, as it could not be read.
void relocate_stage(const ShaderSourceMove *move, char (&path)[kMaxPathLength],
                    char (&watch)[kMaxPathLength * 2U]) noexcept {
  if (move == nullptr) {
    return;
  }
  const char *from = move->from;
  const char *to = move->to;
  safe_copy_path(path, to);
  char fromBase[kMaxPathLength * 2U] = {};
  char toBase[kMaxPathLength * 2U] = {};
  char moved[kMaxPathLength * 2U] = {};
  if (cooked_shader_base_path(from, fromBase, sizeof(fromBase)) &&
      cooked_shader_base_path(to, toBase, sizeof(toBase)) &&
      (std::strncmp(watch, fromBase, std::strlen(fromBase)) == 0)) {
    const int written = std::snprintf(moved, sizeof(moved), "%s%s", toBase,
                                      watch + std::strlen(fromBase));
    if ((written <= 0) ||
        (static_cast<std::size_t>(written) >= sizeof(moved))) {
      moved[0] = '\0';
    }
  }
  core::copy_string(watch, sizeof(watch), moved);
}

/// One stage to find the cooked binary of: its source, which of a program's
/// stages it is, and the defines the program is asked for with. A compute
/// program's one stage has none.
struct StageSource final {
  const char *path = nullptr;
  ShaderStages stage = ShaderStages::Both;
  const ShaderDefineCopy *defines = nullptr;
  std::size_t defineCount = 0U;
};

/// Builds the cooked shader binary path beside a source path:
/// "<dir>/bgfx/cooked/<file>.<variantKey>.<profile>.bin",
/// where variantKey is the names of the defines that change the stage,
/// sorted and joined with '-' ("default" when none does). False when one
/// of them carries a value (the cook keys flag defines only) or the result
/// would not fit.
bool build_cooked_shader_path(const StageSource &source, const char *profile,
                              char *out, std::size_t outSize) noexcept {
  if (source.defineCount > kMaxShaderDefines) {
    return false;
  }
  const char *sorted[kMaxShaderDefines] = {};
  std::size_t defineCount = 0U;
  for (std::size_t i = 0U; i < source.defineCount; ++i) {
    const ShaderDefineCopy &define = source.defines[i];
    if (!changes_stage(define, source.stage)) {
      continue;
    }
    if (std::strcmp(define.value, kEnabledDefineValue) != 0) {
      return false;
    }
    sorted[defineCount++] = define.name;
  }
  // Insertion sort: at most kMaxShaderDefines entries, and GCC 16's
  // -Werror=array-bounds false-positives on std::sort's inlined
  // introsort over the fixed-size array.
  for (std::size_t i = 1U; i < defineCount; ++i) {
    const char *current = sorted[i];
    std::size_t j = i;
    while ((j > 0U) && (std::strcmp(current, sorted[j - 1U]) < 0)) {
      sorted[j] = sorted[j - 1U];
      --j;
    }
    sorted[j] = current;
  }

  char key[kMaxShaderDefines * kMaxDefineNameLength] = {};
  if (defineCount == 0U) {
    core::copy_string(key, sizeof(key), "default");
  } else {
    std::size_t used = 0U;
    for (std::size_t i = 0U; i < defineCount; ++i) {
      const int written = std::snprintf(key + used, sizeof(key) - used,
                                        (i > 0U) ? "-%s" : "%s", sorted[i]);
      if (written < 0) {
        return false;
      }
      used += static_cast<std::size_t>(written);
      if (used >= sizeof(key)) {
        return false;
      }
    }
  }

  char base[kMaxPathLength * 2U] = {};
  if (!cooked_shader_base_path(source.path, base, sizeof(base))) {
    return false;
  }
  const int written =
      std::snprintf(out, outSize, "%s.%s.%s.bin", base, key, profile);
  return (written > 0) && (static_cast<std::size_t>(written) < outSize);
}

/// Whether the backend's `profile` binaries need their spirv siblings as
/// introspection sidecars. GLSL-family binaries embed no uniform table,
/// and the D3D tables are incomplete: fxc (dx11) and DXC (dxil) both drop
/// the sampler of any texture read only through Load/texelFetch, so the
/// tile/light-data samplers vanish and the deferred path would disable
/// itself on D3D. Spirv stays the canonical table; Metal keeps a full one.
bool needs_spirv_sidecar(const char *profile) noexcept {
  return (std::strcmp(profile, "glsl") == 0) ||
         (std::strcmp(profile, "essl") == 0) ||
         (std::strcmp(profile, "dx11") == 0) ||
         (std::strcmp(profile, "dxil") == 0);
}

/// A stage's cooked binary, and its spirv sibling where the profile needs
/// one and it is there. Both are the VFS's memory (free_cooked_stage).
struct CookedStage final {
  void *data = nullptr;
  std::size_t size = 0U;
  void *meta = nullptr;
  std::size_t metaSize = 0U;
};

void free_cooked_stage(const CookedStage &stage) noexcept {
  core::vfs_free(stage.data);
  core::vfs_free(stage.meta);
}

/// Reads the binary cooked for `source` in `profile` into `out`, and the
/// path it came from into `loadedPath`. False, with nothing to free and
/// that path as it was, when it is missing or unreadable.
bool read_cooked_stage(const StageSource &source, const char *profile,
                       CookedStage *out,
                       char (&loadedPath)[kMaxPathLength * 2U]) noexcept {
  char path[kMaxPathLength * 2U] = {};
  if (!build_cooked_shader_path(source, profile, path, sizeof(path)) ||
      !core::vfs_read_binary(path, &out->data, &out->size)) {
    return false;
  }
  core::copy_string(loadedPath, sizeof(loadedPath), path);
  if (needs_spirv_sidecar(profile) &&
      (!build_cooked_shader_path(source, "spirv", path, sizeof(path)) ||
       !core::vfs_read_binary(path, &out->meta, &out->metaSize))) {
    out->meta = nullptr;
    out->metaSize = 0U;
  }
  return true;
}

/// The vertex stage of `entry`, or the compute stage of one that has no
/// other.
StageSource first_stage(const ShaderEntry &entry) noexcept {
  return StageSource{entry.vertPath, ShaderStages::Vertex, entry.defines,
                     entry.defineCount};
}

StageSource fragment_stage(const ShaderEntry &entry) noexcept {
  return StageSource{entry.fragPath, ShaderStages::Fragment, entry.defines,
                     entry.defineCount};
}

/// Links `entry`'s compute stage from its cooked binary, noting the path it
/// was read from; invalid when the device has no compute or the binary is
/// missing.
DeviceProgramHandle try_cooked_compute(ShaderEntry &entry) noexcept {
  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || !dev->caps.compute || !dev->caps.cookedPrograms ||
      (dev->create_compute_program_binary == nullptr) ||
      (dev->cooked_program_profile == nullptr)) {
    return kInvalidDeviceProgram;
  }
  CookedStage stage{};
  if (!read_cooked_stage(first_stage(entry), dev->cooked_program_profile(),
                         &stage, entry.watchVertPath)) {
    return kInvalidDeviceProgram;
  }
  const DeviceProgramHandle program = dev->create_compute_program_binary(
      stage.data, static_cast<std::ptrdiff_t>(stage.size), stage.meta,
      static_cast<std::ptrdiff_t>(stage.metaSize));
  free_cooked_stage(stage);
  return program;
}

/// Links two cooked stages, through their spirv siblings' uniform tables
/// where `profile` needs those and the device takes them.
DeviceProgramHandle link_cooked_stages(const RenderDevice *dev,
                                       const char *profile,
                                       const CookedStage &vertex,
                                       const CookedStage &fragment) noexcept {
  const auto size = [](std::size_t bytes) noexcept {
    return static_cast<std::ptrdiff_t>(bytes);
  };
  if (needs_spirv_sidecar(profile) &&
      (dev->create_program_binary_introspected != nullptr)) {
    return dev->create_program_binary_introspected(
        vertex.data, size(vertex.size), fragment.data, size(fragment.size),
        vertex.meta, size(vertex.metaSize), fragment.meta,
        size(fragment.metaSize));
  }
  return dev->create_program_binary(vertex.data, size(vertex.size),
                                    fragment.data, size(fragment.size));
}

/// Links `entry`'s two stages from their cooked binaries, noting the paths
/// they were read from; invalid when the backend does not consume cooked
/// programs or a binary is missing.
DeviceProgramHandle try_cooked_program(ShaderEntry &entry) noexcept {
  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || !dev->caps.cookedPrograms ||
      (dev->create_program_binary == nullptr) ||
      (dev->cooked_program_profile == nullptr)) {
    return kInvalidDeviceProgram;
  }
  const char *profile = dev->cooked_program_profile();
  CookedStage vertex{};
  CookedStage fragment{};
  DeviceProgramHandle program = kInvalidDeviceProgram;
  if (read_cooked_stage(first_stage(entry), profile, &vertex,
                        entry.watchVertPath) &&
      read_cooked_stage(fragment_stage(entry), profile, &fragment,
                        entry.watchFragPath)) {
    program = link_cooked_stages(dev, profile, vertex, fragment);
  }
  free_cooked_stage(vertex);
  free_cooked_stage(fragment);
  return program;
}

/// Logs one shader diagnostic with its path carried in the record.
void log_shader_path_error(const char *path, const char *reason) noexcept {
  core::log_path_diagnostic(core::LogLevel::Error, core::LogChannel::Shader,
                            path, reason);
}

/// The first stage of `entry` no cooked binary was read for; one without a
/// path when the device was given a binary for each.
StageSource uncooked_stage(const ShaderEntry &entry) noexcept {
  if (entry.watchVertPath[0] == '\0') {
    return first_stage(entry);
  }
  return ((entry.fragPath[0] != '\0') && (entry.watchFragPath[0] == '\0'))
             ? fragment_stage(entry)
             : StageSource{};
}

/// What cooks the shader source at `path`: a project's surface is an asset
/// of its own, the engine's shaders are cooked with the build.
const char *cook_advice(const char *path) noexcept {
  return (content::classify_asset_path(path).tag ==
          content::AssetTypeTag::Surface)
             ? "Reimport it, or run asset_packer on it, to cook it"
             : "the shader cook, bgfx_shader_cook, writes it";
}

/// Writes why `entry`'s first load linked no program to `out`, and returns
/// the source to look at.
const char *describe_failed_load(const ShaderEntry &entry, char *out,
                                 std::size_t capacity) noexcept {
  const RenderDevice *dev = render_device();
  if ((entry.fragPath[0] == '\0') && ((dev == nullptr) || !dev->caps.compute)) {
    std::snprintf(out, capacity, "%s: the device has no compute stage",
                  entry.vertPath);
    return entry.vertPath;
  }
  const char *profile =
      ((dev != nullptr) && (dev->cooked_program_profile != nullptr))
          ? dev->cooked_program_profile()
          : "unknown";
  const char *between = (entry.fragPath[0] != '\0') ? " " : "";
  const StageSource uncooked = uncooked_stage(entry);
  if (uncooked.path == nullptr) {
    std::snprintf(out, capacity,
                  "%s%s%s: the device did not link the cooked shader binaries "
                  "for the '%s' profile",
                  entry.vertPath, between, entry.fragPath, profile);
    return entry.vertPath;
  }
  char expected[kMaxPathLength * 2U] = {};
  if (!build_cooked_shader_path(uncooked, profile, expected,
                                sizeof(expected))) {
    expected[0] = '\0';
  }
  std::snprintf(out, capacity,
                "%s%s%s: the cooked binary of %s for the '%s' profile is "
                "missing or unreadable (looked for %s); %s",
                entry.vertPath, between, entry.fragPath, uncooked.path, profile,
                expected, cook_advice(uncooked.path));
  return uncooked.path;
}

bool try_reload_entry(ShaderEntry &entry) noexcept {
  // Programs link exclusively from the shaderc cook; there is no
  // runtime source-compile fallback. The watched paths are the
  // cooked binaries the successful link read, so
  // a recook hot-reloads; a failed load keeps the old program.
  // A compute program is an entry with no fragment stage.
  const DeviceProgramHandle cooked = (entry.fragPath[0] == '\0')
                                         ? try_cooked_compute(entry)
                                         : try_cooked_program(entry);
  if (cooked == kInvalidDeviceProgram) {
    // The failed generation is recorded as attempted so the per-frame
    // watcher does not retry (and re-log) it every frame; the next recook
    // moves the mtimes again and earns exactly one new attempt.
    entry.vertMtime = core::vfs_file_mtime(entry.watchVertPath);
    entry.fragMtime = core::vfs_file_mtime(entry.watchFragPath);
    char message[1280] = {};
    const char *about = entry.vertPath;
    if (entry.deviceProgram == kInvalidDeviceProgram) {
      // A first load has no old program to keep: say why there is none.
      about = describe_failed_load(entry, message, sizeof(message));
    } else {
      std::snprintf(message, sizeof(message),
                    "%s %s: cooked shader binaries unavailable — keeping old "
                    "program until the cooked files change again",
                    entry.vertPath, entry.fragPath);
    }
    // The record names one stage's source; the text names both.
    core::Diagnostic record = core::make_diagnostic(
        core::LogLevel::Error, core::LogChannel::Shader, message);
    core::diagnostic_set_path(&record, about);
    core::log_diagnostic(record);
    return false;
  }
  const RenderDevice *dev = render_device();
  if ((dev != nullptr) && (dev->destroy_program != nullptr) &&
      (entry.deviceProgram != kInvalidDeviceProgram)) {
    dev->destroy_program(entry.deviceProgram);
  }
  entry.deviceProgram = cooked;
  entry.vertMtime = core::vfs_file_mtime(entry.watchVertPath);
  entry.fragMtime = core::vfs_file_mtime(entry.watchFragPath);
  ++g_reloadEpoch;
  return true;
}

/// Loads a shader program entry with an optional copied define set.
ShaderProgramHandle load_shader_program_internal(
    const char *vertPath, const char *fragPath, const ShaderDefine *defines,
    std::size_t defineCount) noexcept {
  std::size_t slot = kMaxShaderPrograms;
  for (std::size_t i = 0U; i < kMaxShaderPrograms; ++i) {
    if (!g_entries[i].active) {
      slot = i;
      break;
    }
  }

  if (slot == kMaxShaderPrograms) {
    log_shader_path_error(vertPath, "shader program registry full");
    return kInvalidShaderProgram;
  }

  ShaderEntry &entry = g_entries[slot];
  clear_shader_entry(entry, entry.generation);
  safe_copy_path(entry.vertPath, vertPath);
  safe_copy_path(entry.fragPath, fragPath);
  if (defineCount > 0U) {
    copy_shader_defines(entry, defines, defineCount);
  }
  entry.active = true;

  if (!try_reload_entry(entry)) {
    reset_shader_entry(slot);
    return kInvalidShaderProgram;
  }

  return ShaderProgramHandle{static_cast<std::uint32_t>(slot + 1U),
                             entry.generation};
}

} // namespace

/// Initializes the owning system for shader system.
bool initialize_shader_system() noexcept {
  if (g_initialized) {
    return true;
  }

  for (std::size_t i = 0U; i < kMaxShaderPrograms; ++i) {
    reset_shader_entry(i);
  }
  for (auto &variant : g_variants) {
    variant = ShaderVariantEntry{};
  }

  g_initialized = true;
  return true;
}

/// Shuts down the owning system for shader system.
void shutdown_shader_system() noexcept {
  if (!g_initialized) {
    return;
  }

  const RenderDevice *dev = render_device();
  for (std::size_t i = 0U; i < kMaxShaderPrograms; ++i) {
    ShaderEntry &e = g_entries[i];
    if (e.active && (e.deviceProgram != kInvalidDeviceProgram) &&
        (dev != nullptr) && (dev->destroy_program != nullptr)) {
      dev->destroy_program(e.deviceProgram);
    }
    reset_shader_entry(i);
  }
  for (auto &variant : g_variants) {
    variant = ShaderVariantEntry{};
  }

  g_initialized = false;
}

/// Loads the requested resource for shader program.
ShaderProgramHandle load_shader_program(const char *vertPath,
                                        const char *fragPath) noexcept {
  if ((vertPath == nullptr) || (fragPath == nullptr) || !g_initialized ||
      !string_fits(vertPath, kMaxPathLength) ||
      !string_fits(fragPath, kMaxPathLength)) {
    return kInvalidShaderProgram;
  }

  return load_shader_program_internal(vertPath, fragPath, nullptr, 0U);
}

ShaderProgramHandle load_compute_program(const char *computePath) noexcept {
  if ((computePath == nullptr) || (computePath[0] == '\0') || !g_initialized ||
      !string_fits(computePath, kMaxPathLength)) {
    return kInvalidShaderProgram;
  }
  return load_shader_program_internal(computePath, "", nullptr, 0U);
}

/// Computes a stable key for a shader path pair and unordered define set.
ShaderVariantKey shader_variant_key(const ShaderVariantDesc &desc) noexcept {
  if (!validate_shader_variant_desc(desc)) {
    return ShaderVariantKey{};
  }

  std::array<const ShaderDefine *, kMaxShaderDefines> sorted{};
  for (std::size_t i = 0U; i < desc.defineCount; ++i) {
    sorted[i] = &desc.defines[i];
  }
  sort_shader_defines(sorted, desc.defineCount);

  std::uint64_t hash = core::kFnv1a64Offset;
  hash_string(hash, desc.vertPath);
  hash_string(hash, desc.fragPath);
  for (std::size_t i = 0U; i < desc.defineCount; ++i) {
    hash_string(hash, sorted[i]->name);
    hash_string(hash, normalized_define_value(*sorted[i]));
    hash = core::fnv1a_64_append(hash,
                                 static_cast<std::uint8_t>(sorted[i]->stages));
  }

  return ShaderVariantKey{hash != 0U ? hash : 1U};
}

/// Loads a shader variant, compiling and caching it when the key is absent.
ShaderProgramHandle load_shader_variant(const ShaderVariantDesc &desc) noexcept {
  if (!g_initialized) {
    return kInvalidShaderProgram;
  }

  const ShaderVariantKey key = shader_variant_key(desc);
  if (key.value == 0U) {
    return kInvalidShaderProgram;
  }

  for (const auto &variant : g_variants) {
    if (variant.active && (variant.key == key)) {
      return variant.handle;
    }
  }

  std::size_t variantSlot = kMaxShaderVariants;
  for (std::size_t i = 0U; i < kMaxShaderVariants; ++i) {
    if (!g_variants[i].active) {
      variantSlot = i;
      break;
    }
  }
  if (variantSlot == kMaxShaderVariants) {
    log_shader_path_error(desc.vertPath, "shader variant cache full");
    return kInvalidShaderProgram;
  }

  const ShaderProgramHandle handle = load_shader_program_internal(
      desc.vertPath, desc.fragPath, desc.defines, desc.defineCount);
  if (handle == kInvalidShaderProgram) {
    return kInvalidShaderProgram;
  }

  g_variants[variantSlot].active = true;
  g_variants[variantSlot].key = key;
  g_variants[variantSlot].handle = handle;
  return handle;
}

/// Destroys or releases the requested object, handle, or resource for shader program.
void destroy_shader_program(ShaderProgramHandle handle) noexcept {
  if (!is_current_handle(handle)) {
    return;
  }

  ShaderEntry &entry = g_entries[handle.id - 1U];
  if (!entry.active) {
    return;
  }

  const RenderDevice *dev = render_device();
  if ((dev != nullptr) && (dev->destroy_program != nullptr) &&
      (entry.deviceProgram != kInvalidDeviceProgram)) {
    dev->destroy_program(entry.deviceProgram);
  }

  remove_variants_for_handle(handle);
  reset_shader_entry(handle.id - 1U);
}

std::size_t loaded_shader_program_count() noexcept {
  return static_cast<std::size_t>(
      std::count_if(std::begin(g_entries), std::end(g_entries),
                    [](const ShaderEntry &entry) { return entry.active; }));
}

std::size_t shader_program_capacity() noexcept { return kMaxShaderPrograms; }

DeviceProgramHandle shader_device_program(ShaderProgramHandle handle) noexcept {
  if (!is_current_handle(handle)) {
    return kInvalidDeviceProgram;
  }

  const ShaderEntry &entry = g_entries[handle.id - 1U];
  return entry.deviceProgram;
}

std::uint64_t shader_reload_epoch() noexcept { return g_reloadEpoch; }

bool cooked_shader_base_path(const char *sourcePath, char *out,
                             std::size_t capacity) noexcept {
  if ((sourcePath == nullptr) || (out == nullptr) || (capacity == 0U)) {
    return false;
  }
  const char *file = sourcePath;
  for (const char *at = sourcePath; *at != '\0'; ++at) {
    if ((*at == '/') || (*at == '\\')) {
      file = at + 1;
    }
  }
  const int written = std::snprintf(out, capacity, "%.*s%s/%s",
                                    static_cast<int>(file - sourcePath),
                                    sourcePath, kCookedShaderFolder, file);
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

bool shader_is_cooked(const char *sourcePath) noexcept {
  const RenderDevice *dev = render_device();
  if ((sourcePath == nullptr) || (dev == nullptr) ||
      (dev->cooked_program_profile == nullptr)) {
    return false;
  }
  char path[kMaxPathLength * 2U] = {};
  return build_cooked_shader_path(StageSource{sourcePath},
                                  dev->cooked_program_profile(), path,
                                  sizeof(path)) &&
         core::vfs_file_exists(path);
}

bool cooked_surface_index_path(const char *surfacePath, char *out,
                               std::size_t capacity) noexcept {
  if (!cooked_shader_base_path(surfacePath, out, capacity)) {
    return false;
  }
  const std::size_t length = std::strlen(out);
  const int written = std::snprintf(out + length, capacity - length, "%s",
                                    kCookedSurfaceIndexSuffix);
  return (written > 0) &&
         (static_cast<std::size_t>(written) < (capacity - length));
}

void check_shader_reload() noexcept {
  if (!g_initialized) {
    return;
  }

  for (auto &entry : g_entries) {
    if (!entry.active) {
      continue;
    }

    const std::int64_t vertMtime = core::vfs_file_mtime(entry.watchVertPath);
    const std::int64_t fragMtime = core::vfs_file_mtime(entry.watchFragPath);

    if ((vertMtime != entry.vertMtime) || (fragMtime != entry.fragMtime)) {
      char message[640] = {};
      std::snprintf(message, sizeof(message), "%s %s: reloading modified shader",
                    entry.vertPath, entry.fragPath);
      core::log_message(core::LogLevel::Info, "shader", message);
      try_reload_entry(entry);
    }
  }
}

bool relocate_shader_source(const char *from, const char *to) noexcept {
  if ((from == nullptr) || (to == nullptr)) {
    return false;
  }
  const ShaderSourceMove move{from, to};
  return relocate_shader_sources(&move, 1U);
}

bool relocate_shader_sources(const ShaderSourceMove *moves,
                             std::size_t count) noexcept {
  const char *refused = nullptr;
  for (std::size_t i = 0U; i < kMaxShaderPrograms; ++i) {
    ShaderEntry &entry = g_entries[i];
    if (!entry.active) {
      continue;
    }
    const ShaderSourceMove *vertex =
        find_source_move(moves, count, entry.vertPath);
    const ShaderSourceMove *fragment =
        find_source_move(moves, count, entry.fragPath);
    if ((vertex == nullptr) && (fragment == nullptr)) {
      continue;
    }
    const bool vertexFits =
        (vertex == nullptr) || string_fits(vertex->to, kMaxPathLength);
    if (!vertexFits ||
        ((fragment != nullptr) && !string_fits(fragment->to, kMaxPathLength))) {
      refused = vertexFits ? fragment->to : vertex->to;
      continue;
    }
    relocate_stage(vertex, entry.vertPath, entry.watchVertPath);
    relocate_stage(fragment, entry.fragPath, entry.watchFragPath);
    // A later load of the new path is this program, not a second one.
    const ShaderProgramHandle handle{static_cast<std::uint32_t>(i + 1U),
                                     entry.generation};
    for (ShaderVariantEntry &variant : g_variants) {
      if (variant.active && (variant.handle == handle)) {
        variant.key = entry_variant_key(entry);
      }
    }
  }
  if (refused != nullptr) {
    char reason[192] = {};
    std::snprintf(reason, sizeof(reason),
                  "a loaded shader moved to a path past the %zu characters "
                  "the shader system holds; it draws as it last loaded and "
                  "follows no recook there",
                  kMaxPathLength - 1U);
    log_shader_path_error(refused, reason);
  }
  return refused == nullptr;
}

} // namespace engine::renderer
