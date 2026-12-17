// Declares the static scan that reads a script's property declarations
// from its text, without running Lua, so the editor can show a script's
// properties as typed fields before anything plays. Like Defold's editor,
// which reads go.property declarations from the source, it accepts
// literals only and reports anything else as a diagnostic with its line
// rather than leaving a property out silently.
//
// A script declares its properties in one table literal at its top level,
// either assigned to a field of the module table or as a field of a
// top-level table constructor:
//
//   M.properties = {
//       speed = 0.25,                                 -- float
//       lives = 3,                                    -- integer
//       enabled = true,                               -- bool
//       target = "Player",                            -- string
//       amplitude = { type = "float", default = 2.0, min = 0.0, max = 10.0,
//                     tooltip = "How far the platform travels" },
//       offset = { type = "vec3", default = { 0, 1, 0 } },
//       tint = { type = "color", default = { 1, 0.5, 0 } },
//       mode = { type = "enum", values = { "walk", "run" }, default = "run" },
//       look = { type = "asset", kind = "mesh" },
//       body = { type = "component", of = "RigidBody" },
//   }
//
// A plain literal declares the property with that default and its type:
// a number with a '.' or an exponent is a float, any other number an
// integer, as Lua 5.4 reads them. The table form names the type and adds a
// range and a tooltip; an integer default for a float property is allowed.
// A vec3 or color is declared only in the table form, its default three
// numbers (a color's alpha then 1) or four; without a default it is zero.
// An enum is a string property limited to the values it lists, with its
// first value the default unless it names one; it is stored, and read in
// Lua, as the chosen value's string.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/asset_type_table.h"
#include "engine/math/script_behaviours.h"

namespace engine::scripting {

/// One declared property: its name, default and editor metadata.
struct ScriptPropertyDecl final {
  static constexpr std::size_t kMaxTooltipLength = 127U;
  char name[math::kMaxScriptPropertyNameLength + 1U] = {};
  math::ScriptPropertyValue defaultValue{};
  bool hasMin = false;
  bool hasMax = false;
  double minValue = 0.0;
  double maxValue = 0.0;
  char tooltip[kMaxTooltipLength + 1U] = {};
  /// Most values an enum lists.
  static constexpr std::size_t kMaxOptions = 16U;
  /// Room for all of an enum's values, each NUL-terminated.
  static constexpr std::size_t kOptionBytes = 256U;
  /// For a type = "enum" declaration, a string property whose value is one
  /// of these: how many there are and their strings, back to back in
  /// declaration order. Zero for every other declaration.
  std::uint32_t optionCount = 0U;
  char options[kOptionBytes] = {};
  /// For a type = "asset" declaration, the kind of asset it takes
  /// (kind = "mesh" names content::AssetTypeTag::Mesh); Unknown for every
  /// other declaration.
  content::AssetTypeTag assetKind = content::AssetTypeTag::Unknown;
  /// For a type = "component" declaration, an entity property limited to
  /// entities carrying the component its scene key names (of =
  /// "RigidBody"), which Lua reads as a view of that component; "" for
  /// every other declaration.
  char component[48] = {};
  /// The 1-based line of the declaration.
  std::uint32_t line = 0U;
};

/// Something the scan could not read, with the 1-based line it is on.
struct ScriptPropertyDiagnostic final {
  static constexpr std::size_t kMaxMessageLength = 159U;
  std::uint32_t line = 0U;
  char message[kMaxMessageLength + 1U] = {};
};

/// Everything one scan found: the declared properties, in declaration
/// order, and what it could not read.
struct ScriptPropertySchema final {
  static constexpr std::size_t kMaxProperties =
      math::ScriptPropertiesComponent::kMaxOverrides;
  static constexpr std::size_t kMaxDiagnostics = 16U;
  /// True when the script declares a properties table at all.
  bool declared = false;
  std::size_t count = 0U;
  ScriptPropertyDecl properties[kMaxProperties] = {};
  std::size_t diagnosticCount = 0U;
  ScriptPropertyDiagnostic diagnostics[kMaxDiagnostics] = {};
  /// Diagnostics past kMaxDiagnostics, counted but not kept.
  std::size_t droppedDiagnostics = 0U;
};

/// Scans `length` bytes of Lua source for its property declarations into
/// `out`, which is reset first. Never runs the script and never fails: what
/// it cannot read becomes a diagnostic.
void scan_script_properties(const char *source, std::size_t length,
                            ScriptPropertySchema *out) noexcept;

/// The declaration named `name`, or nullptr.
[[nodiscard]] const ScriptPropertyDecl *
find_script_property(const ScriptPropertySchema &schema,
                     const char *name) noexcept;

/// The `index`th value an enum declaration lists, or nullptr past its
/// optionCount.
[[nodiscard]] const char *script_property_option(const ScriptPropertyDecl &decl,
                                                 std::size_t index) noexcept;

/// The index of `text` among an enum declaration's values, or its
/// optionCount when `text` is none of them (or null).
[[nodiscard]] std::size_t
find_script_property_option(const ScriptPropertyDecl &decl,
                            const char *text) noexcept;

/// The name `kind = "..."` gives an asset type: its label in lower case,
/// spaces as underscores ("mesh", "anim_controller", "sound").
void script_property_kind_name(content::AssetTypeTag tag, char *out,
                               std::size_t capacity) noexcept;

/// The name a property type is declared by ("bool", "integer", "float",
/// "string", "vec3", "color").
[[nodiscard]] const char *
script_property_type_name(math::ScriptPropertyType type) noexcept;

} // namespace engine::scripting
