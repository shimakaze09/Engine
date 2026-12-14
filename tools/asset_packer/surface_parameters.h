// Declares how the surface cook reads the parameters an authored surface
// declares (surface.sh's ENGINE_PARAM_* lines) and writes them, with the
// binaries it cooked, into the cook's index: the document the renderer
// reads to register a surface's parameters for its program.

#pragma once

#include <string>
#include <vector>

namespace engine::tools {

/// The longest parameter name a surface may declare, as the renderer's
/// declarations hold it (kProgramParameterNameCapacity less its
/// terminator).
inline constexpr std::size_t kMaxSurfaceParameterName = 31U;
/// How many parameters one surface may declare (kMaxProgramParameters).
inline constexpr std::size_t kMaxSurfaceParameters = 16U;

/// One declared parameter: its uniform's name, its type as the index
/// names it ("float", "vec2", "vec3", "vec4" or "texture"), and its
/// default, one number per component and none for a texture.
struct SurfaceParameter final {
  std::string name;
  std::string type;
  std::vector<float> defaults;
};

/// Reads every ENGINE_PARAM_* line of a surface's `text`, in order. A
/// line that opens with ENGINE_PARAM_ is a declaration and must be one
/// whole: a known macro, an identifier of at most 31 characters, one
/// finite number per component, a closing parenthesis and at most a
/// semicolon and a comment after it. False, with `*outError` naming the
/// line and what is wrong, for a malformed declaration, a name declared
/// twice, more than sixteen, or more textures than the units an authored
/// surface has (renderer::kAuthoredSurfaceTextureUnits).
bool parse_surface_parameters(const std::string &text,
                              std::vector<SurfaceParameter> *outParameters,
                              std::string *outError);

/// The surface cook's index, in its one layout: the document version, the
/// file names of `binaries` in the order given, and `parameters`. Byte for
/// byte the same for the same input.
std::string
surface_index_document(const std::vector<std::string> &binaries,
                       const std::vector<SurfaceParameter> &parameters);

/// The include the cook gives the pass ahead of the surface: a
/// "#define ENGINE_TEXTURE_UNIT_<name> <unit>" line per texture in
/// `parameters`, the units of kAuthoredSurfaceTextureUnits in declaration
/// order, as the renderer registers them.
std::string
surface_texture_units(const std::vector<SurfaceParameter> &parameters);

} // namespace engine::tools
