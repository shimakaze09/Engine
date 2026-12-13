// Declares the parameter values a material document authors for its
// program (program_parameters.h): numbers, vectors and textures kept by
// name, not by a program's declaration, so a material keeps what it
// authored across a change of program, as a Unity material keeps the
// saved properties its current shader does not use, and a name the
// program does not declare is reported when the material binds rather
// than dropped from the document.
// A material inherits its parent's values the way it inherits every other
// field: each value it authors is its own, and every other is its parent's.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/content/asset_metadata.h"
#include "engine/math/vec4.h"
#include "engine/renderer/program_parameters.h"

namespace engine::renderer {

/// What one authored value is, by the shape its document gives it.
enum class AuthoredParameterKind : std::uint8_t {
  Float,
  Vec2,
  Vec3,
  Vec4,
  /// A texture asset, named by its identity.
  Texture,
  /// null: the material drops a value its parent authors.
  Cleared,
};

/// One value a material document authors: a number's or vector's
/// components first in `value`, the rest zero, or a texture's asset in
/// `texture`.
struct AuthoredParameter final {
  std::array<char, kProgramParameterNameCapacity> name{};
  AuthoredParameterKind kind = AuthoredParameterKind::Float;
  math::Vec4 value = math::Vec4(0.0F, 0.0F, 0.0F, 0.0F);
  content::AssetId texture = content::kInvalidAssetId;
};

/// The values one material authors, or resolves to through its parent
/// chain: at most one per name, as many as a program can declare.
struct MaterialParameterValues final {
  std::size_t count = 0U;
  std::array<AuthoredParameter, kMaxProgramParameters> entries{};
};

/// The entry named `name`, or null. Cannot fail.
const AuthoredParameter *
find_authored_parameter(const MaterialParameterValues &values,
                        const char *name) noexcept;

/// Puts `parameter` in `values`, in place of the entry of its name; false,
/// with `values` unchanged, when it is a new name and every entry is taken.
bool put_authored_parameter(MaterialParameterValues &values,
                            const AuthoredParameter &parameter) noexcept;

/// Removes the entry named `name`, keeping the others in order; false when
/// there is none. Cannot fail otherwise.
bool remove_authored_parameter(MaterialParameterValues &values,
                               const char *name) noexcept;

/// Applies a material's own values over `inherited`, its parent's resolved
/// ones: each replaces the inherited value of its name, and a Cleared one
/// removes it. False, with `inherited` unchanged, when the result would
/// hold more than kMaxProgramParameters values.
bool apply_authored_parameters(MaterialParameterValues &inherited,
                               const MaterialParameterValues &own) noexcept;

/// Whether `a` and `b` hold the same values in the same order, every
/// component compared exactly. Cannot fail.
bool same_authored_parameters(const MaterialParameterValues &a,
                              const MaterialParameterValues &b) noexcept;

/// How many components a value of `kind` has: 1 to 4, and 0 for a
/// texture or Cleared.
constexpr std::size_t
authored_parameter_components(AuthoredParameterKind kind) noexcept {
  switch (kind) {
  case AuthoredParameterKind::Float:
    return 1U;
  case AuthoredParameterKind::Vec2:
    return 2U;
  case AuthoredParameterKind::Vec3:
    return 3U;
  case AuthoredParameterKind::Vec4:
    return 4U;
  case AuthoredParameterKind::Texture:
  case AuthoredParameterKind::Cleared:
  default:
    return 0U;
  }
}

/// The kind of value a parameter declared as `type` takes.
constexpr AuthoredParameterKind
authored_parameter_kind(ProgramParameterType type) noexcept {
  switch (type) {
  case ProgramParameterType::Vec2:
    return AuthoredParameterKind::Vec2;
  case ProgramParameterType::Vec3:
    return AuthoredParameterKind::Vec3;
  case ProgramParameterType::Vec4:
    return AuthoredParameterKind::Vec4;
  case ProgramParameterType::Texture:
    return AuthoredParameterKind::Texture;
  case ProgramParameterType::Float:
  default:
    return AuthoredParameterKind::Float;
  }
}

/// `declared`'s default as a value a material could author: its kind,
/// name and default components, or no texture. Cannot fail.
AuthoredParameter default_authored_parameter(
    const ProgramParameterDeclaration &declared) noexcept;

} // namespace engine::renderer
