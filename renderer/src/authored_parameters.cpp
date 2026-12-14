// Implements the registration of an authored surface's parameters from
// its cook's index (authored_parameters.h).

#include "authored_parameters.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <span>

#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {
namespace {

/// The index version this reader knows.
constexpr std::uint32_t kSurfaceIndexVersion = 1U;

/// One declaration's type by its name in the index, and its components.
struct IndexType final {
  const char *name;
  ProgramParameterType type;
  std::size_t components;
};

constexpr IndexType kIndexTypes[] = {
    {"float", ProgramParameterType::Float, 1U},
    {"vec2", ProgramParameterType::Vec2, 2U},
    {"vec3", ProgramParameterType::Vec3, 3U},
    {"vec4", ProgramParameterType::Vec4, 4U},
    {"texture", ProgramParameterType::Texture, 0U}};

/// The declarations an index holds, with the names they point into.
struct ReadDeclarations final {
  std::array<std::array<char, kProgramParameterNameCapacity>,
             kMaxProgramParameters>
      names{};
  std::array<ProgramParameter, kMaxProgramParameters> parameters{};
  std::size_t count = 0U;
};

/// Reads one declaration object into `out`'s next entry.
bool read_declaration(const core::JsonParser &parser,
                      const core::JsonValue &object,
                      ReadDeclarations *out) noexcept {
  if (out->count == kMaxProgramParameters) {
    return false;
  }
  core::JsonValue name{};
  core::JsonValue type{};
  core::JsonValue defaults{};
  char typeName[8] = {};
  std::array<char, kProgramParameterNameCapacity> &nameText =
      out->names[out->count];
  if (!parser.get_object_field(object, "name", &name) ||
      !parser.get_object_field(object, "type", &type) ||
      !parser.get_object_field(object, "default", &defaults) ||
      !parser.copy_string_strict(name, nameText.data(), nameText.size()) ||
      !parser.copy_string_strict(type, typeName, sizeof(typeName)) ||
      (defaults.type != core::JsonValue::Type::Array)) {
    return false;
  }
  for (const IndexType &candidate : kIndexTypes) {
    float values[4] = {};
    if ((std::strcmp(typeName, candidate.name) != 0) ||
        (parser.array_size(defaults) != candidate.components) ||
        ((candidate.components != 0U) &&
         !parser.as_float_array(defaults, values, candidate.components))) {
      continue;
    }
    ProgramParameter &parameter = out->parameters[out->count++];
    parameter.name = nameText.data();
    parameter.type = candidate.type;
    parameter.defaultValue =
        math::Vec4(values[0], values[1], values[2], values[3]);
    return true;
  }
  return false;
}

/// Reads the index `text`'s declarations into `out`.
bool read_index(const char *text, std::size_t size,
                ReadDeclarations *out) noexcept {
  core::JsonParser parser{};
  if (!parser.parse(text, size) || (parser.root() == nullptr)) {
    return false;
  }
  const core::JsonValue &root = *parser.root();
  core::JsonValue version{};
  core::JsonValue declared{};
  std::uint32_t versionNumber = 0U;
  if (!parser.get_object_field(root, "version", &version) ||
      !parser.as_uint(version, &versionNumber) ||
      (versionNumber != kSurfaceIndexVersion) ||
      !parser.get_object_field(root, "parameters", &declared) ||
      (declared.type != core::JsonValue::Type::Array)) {
    return false;
  }
  for (std::size_t i = 0U; i < parser.array_size(declared); ++i) {
    core::JsonValue element{};
    if (!parser.get_array_element(declared, i, &element) ||
        !read_declaration(parser, element, out)) {
      return false;
    }
  }
  return true;
}

/// "<dir>/bgfx/cooked/<file>.index": the surface cook's index for the
/// surface at `surfacePath`; false when it does not fit.
bool index_path(const char *surfacePath, char *out,
                std::size_t capacity) noexcept {
  char base[512] = {};
  if (!cooked_shader_base_path(surfacePath, base, sizeof(base))) {
    return false;
  }
  const int written = std::snprintf(out, capacity, "%s.index", base);
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

/// Reads `surfacePath`'s declarations into `out`; null, or why not.
const char *read_declarations(const char *surfacePath,
                              ReadDeclarations *out) noexcept {
  char path[512] = {};
  if (!index_path(surfacePath, path, sizeof(path))) {
    return "its cook's index path does not fit";
  }
  char *text = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_text(path, &text, &size)) {
    return "its cook's index cannot be read";
  }
  const bool read = read_index(text, size, out);
  core::vfs_free(text);
  return read ? nullptr : "its cook's index is not one this build reads";
}

} // namespace

bool register_authored_parameters(ProgramParameterStore &store,
                                  std::uint8_t programId,
                                  const char *surfacePath) noexcept {
  ReadDeclarations declarations{};
  const char *why = read_declarations(surfacePath, &declarations);
  if ((why == nullptr) &&
      (register_program_parameters(
           store, programId,
           std::span<const ProgramParameter>(declarations.parameters.data(),
                                             declarations.count),
           kAuthoredSurfaceTextureUnits) ==
       ProgramParametersResult::Registered)) {
    return true;
  }
  // Whatever the id declared before belongs to binaries that are gone.
  static_cast<void>(register_program_parameters(
      store, programId, std::span<const ProgramParameter>{}));
  char message[512] = {};
  std::snprintf(message, sizeof(message),
                "authored surface '%s': its parameters are not registered, "
                "since %s; its parameters read as zero until it cooks "
                "again",
                surfacePath,
                (why != nullptr) ? why
                                 : "the renderer refused a declaration "
                                   "(logged above)");
  core::log_message(core::LogLevel::Warning, "renderer", message);
  return false;
}

} // namespace engine::renderer
