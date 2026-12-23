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
#include "engine/renderer/material.h"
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

void reset_shader_entry(std::size_t index) noexcept {
  const std::uint32_t generation = next_generation(g_entries[index].generation);
  g_entries[index] = ShaderEntry{};
  g_entries[index].generation = generation;
}

bool is_current_handle(ShaderProgramHandle handle) noexcept {
  if ((handle.id == 0U) || (handle.id > kMaxShaderPrograms) ||
      !g_initialized) {
    return false;
  }

  const ShaderEntry &entry = g_entries[handle.id - 1U];
  return entry.active && (entry.generation == handle.generation);
}

/// Adds one enabled material shader define to the selection.
void append_material_shader_define(MaterialShaderVariantSelection &selection,
                                   const char *name) noexcept {
  if (selection.defineCount >= kMaxMaterialShaderDefines) {
    return;
  }

  selection.defines[selection.defineCount] = ShaderDefine{name,
                                                          kEnabledDefineValue};
  ++selection.defineCount;
}

/// Returns whether any emissive channel contributes light.
bool has_emissive_value(const math::Vec3 &emissive) noexcept {
  return (emissive.x != 0.0F) || (emissive.y != 0.0F) ||
         (emissive.z != 0.0F);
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
    defines[i] = ShaderDefine{entry.defines[i].name, entry.defines[i].value};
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

/// Builds the cooked shader binary path beside a source path:
/// "<dir>/bgfx/cooked/<file>.<variantKey>.<profile>.bin",
/// where variantKey is the entry's define names sorted and joined with
/// '-' ("default" when none). False when a define carries a value (the
/// cook keys flag defines only) or the result would not fit.
bool build_cooked_shader_path(const char *sourcePath,
                              const ShaderDefineCopy *defines,
                              std::size_t defineCount, const char *profile,
                              char *out, std::size_t outSize) noexcept {
  if (defineCount > kMaxShaderDefines) {
    return false;
  }
  const char *sorted[kMaxShaderDefines] = {};
  for (std::size_t i = 0U; i < defineCount; ++i) {
    if (std::strcmp(defines[i].value, kEnabledDefineValue) != 0) {
      return false;
    }
    sorted[i] = defines[i].name;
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
  if (!cooked_shader_base_path(sourcePath, base, sizeof(base))) {
    return false;
  }
  const int written =
      std::snprintf(out, outSize, "%s.%s.%s.bin", base, key, profile);
  return (written > 0) && (static_cast<std::size_t>(written) < outSize);
}

/// Reads one stage's cooked binary for a variant, falling back to the
/// "default" (no-define) cook when the flagged binary does not exist —
/// the manifest only cooks a variant for the stages its defines touch
/// (e.g. SKINNED changes the vertex stage; the fragment stage is the
/// default binary). *usedDefaultKey reports which cook satisfied the
/// read so the caller can pair introspection sidecars consistently.
bool read_cooked_stage(const char *sourcePath,
                       const ShaderDefineCopy *defines,
                       std::size_t defineCount, const char *profile,
                       void **outData, std::size_t *outSize,
                       bool *usedDefaultKey,
                       char *outLoadedPath) noexcept {
  char path[kMaxPathLength * 2U] = {};
  if (build_cooked_shader_path(sourcePath, defines, defineCount, profile,
                               path, sizeof(path)) &&
      core::vfs_read_binary(path, outData, outSize)) {
    *usedDefaultKey = (defineCount == 0U);
    core::copy_string(outLoadedPath, kMaxPathLength * 2U, path);
    return true;
  }
  if (defineCount == 0U) {
    return false;
  }
  if (build_cooked_shader_path(sourcePath, nullptr, 0U, profile, path,
                               sizeof(path)) &&
      core::vfs_read_binary(path, outData, outSize)) {
    *usedDefaultKey = true;
    core::copy_string(outLoadedPath, kMaxPathLength * 2U, path);
    return true;
  }
  return false;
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

/// Cooked-binary compute path: loads the compute stage's cooked binary
/// for the backend's profile, with its spirv sidecar where the profile
/// needs one, and links it via create_compute_program_binary. Invalid
/// when the backend has no compute or a binary is missing.
DeviceProgramHandle try_cooked_compute(const char *computePath,
                                       char *outCooked) noexcept {
  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || !dev->caps.compute || !dev->caps.cookedPrograms ||
      (dev->create_compute_program_binary == nullptr) ||
      (dev->cooked_program_profile == nullptr)) {
    return kInvalidDeviceProgram;
  }
  const char *profile = dev->cooked_program_profile();
  bool usedDefault = false;
  void *data = nullptr;
  std::size_t size = 0U;
  if (!read_cooked_stage(computePath, nullptr, 0U, profile, &data, &size,
                         &usedDefault, outCooked)) {
    return kInvalidDeviceProgram;
  }
  void *meta = nullptr;
  std::size_t metaSize = 0U;
  char metaPath[kMaxPathLength * 2U] = {};
  if (needs_spirv_sidecar(profile) &&
      build_cooked_shader_path(computePath, nullptr, 0U, "spirv", metaPath,
                               sizeof(metaPath)) &&
      !core::vfs_read_binary(metaPath, &meta, &metaSize)) {
    meta = nullptr;
    metaSize = 0U;
  }
  const DeviceProgramHandle program = dev->create_compute_program_binary(
      data, static_cast<std::ptrdiff_t>(size), meta,
      static_cast<std::ptrdiff_t>(metaSize));
  core::vfs_free(data);
  core::vfs_free(meta);
  return program;
}

/// Cooked-binary program path: loads both stages'
/// cooked binaries for the backend's profile through the VFS and links
/// them via create_program_binary. Invalid when the backend does not
/// consume cooked programs or a binary is missing (the caller falls
/// back to source compilation).
DeviceProgramHandle try_cooked_program(const char *vertPath,
                                       const char *fragPath,
                                       const ShaderDefineCopy *defines,
                                       std::size_t defineCount,
                                       char *outVertCooked,
                                       char *outFragCooked) noexcept {
  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || !dev->caps.cookedPrograms ||
      (dev->create_program_binary == nullptr) ||
      (dev->cooked_program_profile == nullptr)) {
    return kInvalidDeviceProgram;
  }
  const char *profile = dev->cooked_program_profile();
  bool vertUsedDefault = false;
  bool fragUsedDefault = false;
  void *vertData = nullptr;
  std::size_t vertSize = 0U;
  if (!read_cooked_stage(vertPath, defines, defineCount, profile, &vertData,
                         &vertSize, &vertUsedDefault, outVertCooked)) {
    return kInvalidDeviceProgram;
  }
  void *fragData = nullptr;
  std::size_t fragSize = 0U;
  if (!read_cooked_stage(fragPath, defines, defineCount, profile, &fragData,
                         &fragSize, &fragUsedDefault, outFragCooked)) {
    core::vfs_free(vertData);
    return kInvalidDeviceProgram;
  }

  const bool needsSidecar = needs_spirv_sidecar(profile);
  DeviceProgramHandle program = kInvalidDeviceProgram;
  if (needsSidecar && (dev->create_program_binary_introspected != nullptr)) {
    char vertMetaPath[kMaxPathLength * 2U] = {};
    char fragMetaPath[kMaxPathLength * 2U] = {};
    void *vertMeta = nullptr;
    void *fragMeta = nullptr;
    std::size_t vertMetaSize = 0U;
    std::size_t fragMetaSize = 0U;
    // Each sidecar pairs with the cook that satisfied its stage: a
    // stage that fell back to the default binary takes the default
    // spirv table.
    const std::size_t vertMetaDefines = vertUsedDefault ? 0U : defineCount;
    const std::size_t fragMetaDefines = fragUsedDefault ? 0U : defineCount;
    if (build_cooked_shader_path(vertPath, defines, vertMetaDefines, "spirv",
                                 vertMetaPath, sizeof(vertMetaPath)) &&
        build_cooked_shader_path(fragPath, defines, fragMetaDefines, "spirv",
                                 fragMetaPath, sizeof(fragMetaPath)) &&
        core::vfs_read_binary(vertMetaPath, &vertMeta, &vertMetaSize)) {
      if (!core::vfs_read_binary(fragMetaPath, &fragMeta, &fragMetaSize)) {
        core::vfs_free(vertMeta);
        vertMeta = nullptr;
      }
    }
    program = dev->create_program_binary_introspected(
        vertData, static_cast<std::ptrdiff_t>(vertSize), fragData,
        static_cast<std::ptrdiff_t>(fragSize), vertMeta,
        static_cast<std::ptrdiff_t>(vertMetaSize), fragMeta,
        static_cast<std::ptrdiff_t>(fragMetaSize));
    core::vfs_free(vertMeta);
    core::vfs_free(fragMeta);
  } else {
    program = dev->create_program_binary(
        vertData, static_cast<std::ptrdiff_t>(vertSize), fragData,
        static_cast<std::ptrdiff_t>(fragSize));
  }
  core::vfs_free(vertData);
  core::vfs_free(fragData);
  return program;
}

/// Logs one shader diagnostic with its path carried in the record.
void log_shader_path_error(const char *path, const char *reason) noexcept {
  core::log_path_diagnostic(core::LogLevel::Error, core::LogChannel::Shader,
                            path, reason);
}

/// The stage of `entry` no cooked binary was read for, or null when the
/// device was given one for each.
const char *uncooked_stage(const ShaderEntry &entry) noexcept {
  if (entry.watchVertPath[0] == '\0') {
    return entry.vertPath;
  }
  return ((entry.fragPath[0] != '\0') && (entry.watchFragPath[0] == '\0'))
             ? entry.fragPath
             : nullptr;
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
  const char *uncooked = uncooked_stage(entry);
  if (uncooked == nullptr) {
    std::snprintf(out, capacity,
                  "%s%s%s: the device did not link the cooked shader binaries "
                  "for the '%s' profile",
                  entry.vertPath, between, entry.fragPath, profile);
    return entry.vertPath;
  }
  char expected[kMaxPathLength * 2U] = {};
  if (!build_cooked_shader_path(uncooked, entry.defines, entry.defineCount,
                                profile, expected, sizeof(expected))) {
    expected[0] = '\0';
  }
  std::snprintf(out, capacity,
                "%s%s%s: the cooked binary of %s for the '%s' profile is "
                "missing or unreadable (looked for %s); %s",
                entry.vertPath, between, entry.fragPath, uncooked, profile,
                expected, cook_advice(uncooked));
  return uncooked;
}

bool try_reload_entry(ShaderEntry &entry) noexcept {
  // Programs link exclusively from the shaderc cook; there is no
  // runtime source-compile fallback. The watched paths are the
  // cooked binaries the successful link read, so
  // a recook hot-reloads; a failed load keeps the old program.
  // A compute program is an entry with no fragment stage.
  const DeviceProgramHandle cooked =
      (entry.fragPath[0] == '\0')
          ? try_cooked_compute(entry.vertPath, entry.watchVertPath)
          : try_cooked_program(entry.vertPath, entry.fragPath, entry.defines,
                               entry.defineCount, entry.watchVertPath,
                               entry.watchFragPath);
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
  const std::uint32_t generation = entry.generation;
  entry = ShaderEntry{};
  entry.generation = generation;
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

/// Selects shader defines required by a material and mesh skinning state.
MaterialShaderVariantSelection select_material_shader_defines(
    const Material &material, bool skinned) noexcept {
  MaterialShaderVariantSelection selection{};

  if (material.albedoTexture != kInvalidTextureHandle) {
    append_material_shader_define(selection, "HAS_ALBEDO_TEXTURE");
  }
  if (material.normalTexture != kInvalidTextureHandle) {
    append_material_shader_define(selection, "HAS_NORMAL_MAP");
  }
  if (has_emissive_value(material.emissive)) {
    append_material_shader_define(selection, "HAS_EMISSIVE");
  }
  if (material_is_transparent(material)) {
    append_material_shader_define(selection, "MATERIAL_TRANSLUCENT");
  }
  if (skinned) {
    append_material_shader_define(selection, "SKINNED");
  }

  return selection;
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
  return build_cooked_shader_path(sourcePath, nullptr, 0U,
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
