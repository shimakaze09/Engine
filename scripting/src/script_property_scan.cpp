// Implements the static scan of a script's property declarations: over
// lua_source_lexer.h's tokens, it counts block depth and reads the one
// literal properties table at the script's top level.

#include "engine/scripting/script_property_scan.h"

#include "lua_source_lexer.h"

#include "engine/core/string_util.h"
#include "engine/core/text_parse.h"

#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace engine::scripting {
namespace {

using detail::copy_spelling;
using detail::is_name;
using detail::is_symbol;
using detail::Lexer;
using detail::Token;
using detail::TokenKind;
using math::ScriptPropertyType;
using math::ScriptPropertyValue;

/// Records one diagnostic, counting it when the schema is full.
void diagnose(ScriptPropertySchema *out, std::uint32_t line, const char *format,
              ...) noexcept {
  if (out->diagnosticCount >= ScriptPropertySchema::kMaxDiagnostics) {
    ++out->droppedDiagnostics;
    return;
  }
  ScriptPropertyDiagnostic &entry = out->diagnostics[out->diagnosticCount++];
  entry.line = line;
  va_list args;
  va_start(args, format);
  static_cast<void>(
      std::vsnprintf(entry.message, sizeof(entry.message), format, args));
  va_end(args);
}

/// A number literal's value and whether Lua reads it as a float.
struct NumberLiteral final {
  double value = 0.0;
  std::int64_t integer = 0;
  bool isFloat = false;
  bool ok = false;
};

NumberLiteral parse_number(const Token &token, bool negative) noexcept {
  NumberLiteral number{};
  char text[64] = {};
  if (!copy_spelling(token, text, sizeof(text))) {
    return number;
  }
  const bool hex = (text[0] == '0') && ((text[1] == 'x') || (text[1] == 'X'));
  if (hex) {
    // Hexadecimal integers only; a hex float is not read.
    if (std::strpbrk(text + 2, ".pP") != nullptr) {
      return number;
    }
    char *end = nullptr;
    const unsigned long long value = std::strtoull(text + 2, &end, 16);
    if ((end == text + 2) || (*end != '\0')) {
      return number;
    }
    // Lua wraps hexadecimal integers around 2^64.
    number.integer = static_cast<std::int64_t>(value);
    number.integer = negative ? -number.integer : number.integer;
    number.value = static_cast<double>(number.integer);
    number.ok = true;
    return number;
  }
  // A property stores a float, so a float literal is read as one; one
  // past float's range is not a value a property can hold.
  number.isFloat = std::strpbrk(text, ".eE") != nullptr;
  float parsed = 0.0F;
  if (number.isFloat) {
    if (!core::parse_float_token(text, &parsed)) {
      return number;
    }
    number.value =
        negative ? -static_cast<double>(parsed) : static_cast<double>(parsed);
    number.ok = true;
    return number;
  }
  char *end = nullptr;
  errno = 0;
  const long long value = std::strtoll(text, &end, 10);
  if ((end == text) || (*end != '\0')) {
    return number;
  }
  if (errno == ERANGE) {
    // A decimal integer past int64 is a float in Lua.
    number.isFloat = true;
    number.ok = core::parse_float_token(text, &parsed);
    number.value =
        negative ? -static_cast<double>(parsed) : static_cast<double>(parsed);
    return number;
  }
  number.integer = negative ? -static_cast<std::int64_t>(value)
                            : static_cast<std::int64_t>(value);
  number.value = static_cast<double>(number.integer);
  number.ok = true;
  return number;
}

/// A literal read from the token stream: what the declaration's default or
/// a metadata field holds.
struct Literal final {
  enum class Kind : std::uint8_t {
    None,
    Bool,
    Number,
    String,
    Vector,
    /// A `{ "a", "b", ... }` of string literals, as an enum's values.
    Strings
  };
  Kind kind = Kind::None;
  bool boolValue = false;
  NumberLiteral number{};
  char text[ScriptPropertyValue::kMaxTextLength + 1U] = {};
  bool textFits = true;
  bool textReadable = true;
  /// A `{ x, y, z }` or `{ r, g, b, a }` of number literals.
  float vector[4] = {};
  /// The numbers of a Vector or the strings of a Strings.
  std::size_t components = 0U;
  /// A Strings' strings, back to back, each NUL-terminated.
  char strings[ScriptPropertyDecl::kOptionBytes] = {};
  std::size_t stringBytes = 0U;
};

/// What a table-form declaration's fields said, as read so far.
struct TableFields final {
  bool hasType = false;
  bool isEnum = false;
  ScriptPropertyType type = ScriptPropertyType::Float;
  bool hasDefault = false;
  Literal defaultLiteral{};
  bool hasValues = false;
  Literal values{};
  bool hasKind = false;
  content::AssetTypeTag kind = content::AssetTypeTag::Unknown;
  bool isComponent = false;
  bool hasOf = false;
  Literal of{};
  /// False once the type, default or values could not be read.
  bool ok = true;
};

/// Appends `text` to a Strings literal; false when it is empty or the
/// literal holds no more.
bool append_string(Literal *out, const char *text) noexcept {
  const std::size_t length = std::strlen(text);
  if ((length == 0U) || (out->components >= ScriptPropertyDecl::kMaxOptions) ||
      (out->stringBytes + length + 1U > sizeof(out->strings))) {
    return false;
  }
  std::memcpy(out->strings + out->stringBytes, text, length + 1U);
  out->stringBytes += length + 1U;
  ++out->components;
  return true;
}

/// Reads the property table and everything in it from a token stream.
class PropertyReader final {
public:
  PropertyReader(Lexer *lexer, ScriptPropertySchema *out) noexcept
      : m_lexer(lexer), m_out(out) {
    advance();
  }

  void scan() noexcept {
    // Block depth counts function/do/if/repeat bodies: a declaration
    // inside one is not top-level. Brace and paren depth say where in an
    // expression the scan is.
    int blockDepth = 0;
    int braceDepth = 0;
    int parenDepth = 0;
    Token previous{};
    while (m_token.kind != TokenKind::End) {
      if (m_token.kind == TokenKind::Error) {
        diagnose(m_out, m_token.line,
                 "unterminated string or comment; properties after line %u "
                 "were not read",
                 static_cast<unsigned>(m_token.line));
        return;
      }
      const Token current = m_token;
      if (is_name(current, "function") || is_name(current, "do") ||
          is_name(current, "if") || is_name(current, "repeat")) {
        ++blockDepth;
      } else if (is_name(current, "end") || is_name(current, "until")) {
        blockDepth = (blockDepth > 0) ? (blockDepth - 1) : 0;
      } else if (is_symbol(current, "{")) {
        ++braceDepth;
      } else if (is_symbol(current, "}")) {
        braceDepth = (braceDepth > 0) ? (braceDepth - 1) : 0;
      } else if (is_symbol(current, "(")) {
        ++parenDepth;
      } else if (is_symbol(current, ")")) {
        parenDepth = (parenDepth > 0) ? (parenDepth - 1) : 0;
      } else if (is_name(current, "properties")) {
        // `x.properties = {` as a statement, or `properties = {` as a field
        // of a table constructor; a local or global named properties is
        // neither.
        const bool asField = is_symbol(previous, ".") && (braceDepth == 0);
        const bool asTableField =
            (braceDepth > 0) &&
            (is_symbol(previous, "{") || is_symbol(previous, ",") ||
             is_symbol(previous, ";"));
        advance();
        if ((asField || asTableField) && is_symbol(m_token, "=")) {
          advance();
          if (is_symbol(m_token, "{")) {
            const bool topLevel =
                (blockDepth == 0) && (asField || (braceDepth == 1));
            read_declaration(current.line, topLevel);
            previous = Token{};
            previous.kind = TokenKind::Symbol;
            continue;
          }
        }
        previous = current;
        continue;
      }
      previous = current;
      advance();
    }
  }

private:
  void advance() noexcept { m_token = m_lexer->next(); }

  /// Reads `{ ... }` at the cursor, the declaration table found on `line`.
  void read_declaration(std::uint32_t line, bool topLevel) noexcept {
    if (!topLevel) {
      diagnose(m_out, line,
               "properties declared inside a function or a nested table are "
               "not read; declare them in the script's top-level table");
      skip_table();
      return;
    }
    if (m_out->declared) {
      diagnose(m_out, line,
               "a second properties table is not read; the first, on line "
               "%u, is",
               static_cast<unsigned>(m_firstLine));
      skip_table();
      return;
    }
    m_out->declared = true;
    m_firstLine = line;
    advance(); // past '{'
    while ((m_token.kind != TokenKind::End) &&
           (m_token.kind != TokenKind::Error) && !is_symbol(m_token, "}")) {
      read_entry();
      if (is_symbol(m_token, ",") || is_symbol(m_token, ";")) {
        advance();
      }
    }
    if (is_symbol(m_token, "}")) {
      advance();
    }
  }

  /// Reads one `name = value` entry, leaving the cursor on the separator or
  /// the closing brace.
  void read_entry() noexcept {
    const Token nameToken = m_token;
    if (nameToken.kind != TokenKind::Name) {
      diagnose(m_out, nameToken.line,
               "a property is declared as name = value; this entry is not");
      skip_value();
      return;
    }
    advance();
    if (!is_symbol(m_token, "=")) {
      diagnose(m_out, nameToken.line,
               "a property is declared as name = value; this entry is not");
      skip_value();
      return;
    }
    advance();
    ScriptPropertyDecl decl{};
    decl.line = nameToken.line;
    if (!copy_spelling(nameToken, decl.name, sizeof(decl.name)) ||
        !math::script_property_name_is_valid(decl.name)) {
      diagnose(m_out, nameToken.line,
               "property name longer than %u characters is not read",
               static_cast<unsigned>(math::kMaxScriptPropertyNameLength));
      skip_value();
      return;
    }
    bool ok = false;
    if (is_symbol(m_token, "{")) {
      ok = read_table_form(&decl);
    } else {
      Literal literal{};
      if (read_literal(&literal) && at_value_end()) {
        ok = literal_to_value(literal, decl.name, decl.line, nullptr,
                              &decl.defaultValue);
      } else {
        diagnose(m_out, decl.line,
                 "property '%s' is not a literal; its default must be a "
                 "number, string, true or false",
                 decl.name);
        skip_value();
      }
    }
    if (ok) {
      add(decl);
    }
  }

  /// Reads the `{ type = ..., default = ..., ... }` form.
  bool read_table_form(ScriptPropertyDecl *decl) noexcept {
    advance(); // past '{'
    TableFields fields{};
    while ((m_token.kind != TokenKind::End) &&
           (m_token.kind != TokenKind::Error) && !is_symbol(m_token, "}")) {
      const Token key = m_token;
      advance();
      if ((key.kind != TokenKind::Name) || !is_symbol(m_token, "=")) {
        diagnose(m_out, key.line,
                 "property '%s': each field is written key = value",
                 decl->name);
        skip_value();
      } else {
        advance();
        read_table_field(key, decl, &fields);
      }
      if (is_symbol(m_token, ",") || is_symbol(m_token, ";")) {
        advance();
      }
    }
    if (is_symbol(m_token, "}")) {
      advance();
    }
    return fields.ok && finish_table_form(fields, decl);
  }

  /// Reads one `key = value` of the table form into `fields` or `decl`.
  void read_table_field(const Token &key, ScriptPropertyDecl *decl,
                        TableFields *fields) noexcept {
    Literal literal{};
    const bool readable = read_literal(&literal) && at_value_end();
    const bool values = is_name(key, "values");
    if (!readable || (values && (literal.kind != Literal::Kind::Strings))) {
      if (values) {
        diagnose(m_out, key.line,
                 "property '%s': values is a { ... } of 1 to %u non-empty "
                 "strings",
                 decl->name,
                 static_cast<unsigned>(ScriptPropertyDecl::kMaxOptions));
      } else {
        diagnose(m_out, key.line,
                 "property '%s': field '%.*s' is not a literal", decl->name,
                 static_cast<int>(key.length), key.begin);
      }
      if (!readable) {
        skip_value();
      }
      // Only the type, the default and the values decide whether the
      // property can be shown; a bad tooltip or range is reported and left
      // out.
      fields->ok = fields->ok && !is_name(key, "type") &&
                   !is_name(key, "default") && !values &&
                   !is_name(key, "kind") && !is_name(key, "of");
    } else if (is_name(key, "type")) {
      fields->hasType = true;
      fields->ok = read_type(literal, decl, fields) && fields->ok;
    } else if (is_name(key, "default")) {
      fields->hasDefault = true;
      fields->defaultLiteral = literal;
    } else if (values) {
      fields->hasValues = true;
      fields->values = literal;
    } else if (is_name(key, "kind")) {
      fields->hasKind = true;
      fields->ok = read_kind(literal, decl, fields) && fields->ok;
    } else if (is_name(key, "of")) {
      fields->hasOf = true;
      fields->of = literal;
    } else {
      read_metadata(key, literal, decl);
    }
  }

  /// Reads a range or tooltip field; anything else is a diagnostic.
  void read_metadata(const Token &key, const Literal &literal,
                     ScriptPropertyDecl *decl) noexcept {
    if (is_name(key, "min") || is_name(key, "max")) {
      if (literal.kind != Literal::Kind::Number) {
        diagnose(m_out, key.line, "property '%s': %.*s is not a number",
                 decl->name, static_cast<int>(key.length), key.begin);
      } else if (is_name(key, "min")) {
        decl->hasMin = true;
        decl->minValue = literal.number.value;
      } else {
        decl->hasMax = true;
        decl->maxValue = literal.number.value;
      }
    } else if (is_name(key, "tooltip")) {
      if (literal.kind != Literal::Kind::String) {
        diagnose(m_out, key.line, "property '%s': tooltip is not a string",
                 decl->name);
      } else {
        std::snprintf(decl->tooltip, sizeof(decl->tooltip), "%s", literal.text);
      }
    } else {
      diagnose(m_out, key.line,
               "property '%s': unknown field '%.*s' (type, default, values, "
               "kind, of, min, max and tooltip are read)",
               decl->name, static_cast<int>(key.length), key.begin);
    }
  }

  /// Turns the table form's type, default and values into the declared
  /// default.
  bool finish_table_form(const TableFields &fields,
                         ScriptPropertyDecl *decl) noexcept {
    if (fields.isEnum != fields.hasValues) {
      diagnose(m_out, decl->line,
               fields.isEnum
                   ? "property '%s': an enum lists its values = { ... }"
                   : "property '%s': values = { ... } is read only with "
                     "type = \"enum\"",
               decl->name);
      return false;
    }
    if (fields.isEnum) {
      return enum_to_decl(fields, decl);
    }
    if (fields.isComponent || fields.hasOf) {
      return component_to_decl(fields, decl);
    }
    if ((fields.type == ScriptPropertyType::Asset) != fields.hasKind) {
      diagnose(m_out, decl->line,
               fields.hasKind
                   ? "property '%s': kind = \"...\" is read only with "
                     "type = \"asset\""
                   : "property '%s': an asset property names its kind, as "
                     "kind = \"mesh\"",
               decl->name);
      return false;
    }
    decl->assetKind = fields.kind;
    if (!fields.hasType && !fields.hasDefault) {
      diagnose(m_out, decl->line,
               "property '%s' names neither a type nor a default", decl->name);
      return false;
    }
    if (fields.hasDefault && ((fields.type == ScriptPropertyType::Entity) ||
                              (fields.type == ScriptPropertyType::Asset))) {
      diagnose(m_out, decl->line,
               "property '%s': an %s property has no default; it starts "
               "empty",
               decl->name,
               (fields.type == ScriptPropertyType::Entity) ? "entity"
                                                           : "asset");
      return false;
    }
    if (!fields.hasDefault) {
      decl->defaultValue = ScriptPropertyValue{};
      decl->defaultValue.type = fields.type;
      return true;
    }
    return literal_to_value(fields.defaultLiteral, decl->name, decl->line,
                            fields.hasType ? &fields.type : nullptr,
                            &decl->defaultValue);
  }

  /// A component property: an entity property limited to the entities
  /// carrying the component `of` names by its scene key, with no default.
  bool component_to_decl(const TableFields &fields,
                         ScriptPropertyDecl *decl) noexcept {
    if (!fields.isComponent) {
      diagnose(m_out, decl->line,
               "property '%s': of = \"...\" is read only with type = "
               "\"component\"",
               decl->name);
      return false;
    }
    if (!fields.hasOf || (fields.of.kind != Literal::Kind::String) ||
        (fields.of.text[0] == '\0') ||
        (std::strlen(fields.of.text) >= sizeof(decl->component))) {
      diagnose(m_out, decl->line,
               "property '%s': a component property names its component by "
               "its scene key, as of = \"RigidBody\"",
               decl->name);
      return false;
    }
    if (fields.hasDefault) {
      diagnose(m_out, decl->line,
               "property '%s': a component property has no default; it "
               "starts empty",
               decl->name);
      return false;
    }
    std::memcpy(decl->component, fields.of.text,
                std::strlen(fields.of.text) + 1U);
    decl->defaultValue = ScriptPropertyValue{};
    decl->defaultValue.type = ScriptPropertyType::Entity;
    return true;
  }

  /// An enum's values, which must differ, and its default, which must be
  /// one of them and is the first when the declaration names none.
  bool enum_to_decl(const TableFields &fields,
                    ScriptPropertyDecl *decl) noexcept {
    std::memcpy(decl->options, fields.values.strings, sizeof(decl->options));
    decl->optionCount = static_cast<std::uint32_t>(fields.values.components);
    for (std::size_t i = 1U; i < decl->optionCount; ++i) {
      const char *value = script_property_option(*decl, i);
      if (find_script_property_option(*decl, value) != i) {
        diagnose(m_out, decl->line,
                 "property '%s': value \"%s\" is listed twice", decl->name,
                 value);
        return false;
      }
    }
    const char *chosen = script_property_option(*decl, 0U);
    if (fields.hasDefault) {
      chosen = fields.defaultLiteral.text;
      if ((fields.defaultLiteral.kind != Literal::Kind::String) ||
          (find_script_property_option(*decl, chosen) == decl->optionCount)) {
        diagnose(m_out, decl->line,
                 "property '%s': the default is not one of its values",
                 decl->name);
        return false;
      }
    }
    decl->defaultValue = ScriptPropertyValue{};
    decl->defaultValue.type = ScriptPropertyType::String;
    std::snprintf(decl->defaultValue.text, sizeof(decl->defaultValue.text),
                  "%s", chosen);
    return true;
  }

  /// Reads `kind = "mesh"`: the asset type whose kind name it spells.
  bool read_kind(const Literal &literal, const ScriptPropertyDecl *decl,
                 TableFields *fields) noexcept {
    for (std::size_t i = 0U; (literal.kind == Literal::Kind::String) &&
                             (i < content::kAssetTypeCount);
         ++i) {
      const auto tag = static_cast<content::AssetTypeTag>(i);
      char name[32] = {};
      script_property_kind_name(tag, name, sizeof(name));
      if ((tag != content::AssetTypeTag::Unknown) &&
          (std::strcmp(literal.text, name) == 0)) {
        fields->kind = tag;
        return true;
      }
    }
    diagnose(m_out, decl->line,
             "property '%s': kind is not an asset kind (mesh, texture, "
             "material, sound, prefab, scene, animation, ...)",
             decl->name);
    return false;
  }

  bool read_type(const Literal &literal, const ScriptPropertyDecl *decl,
                 TableFields *fields) noexcept {
    if ((literal.kind == Literal::Kind::String) &&
        (std::strcmp(literal.text, "enum") == 0)) {
      fields->isEnum = true;
      fields->type = ScriptPropertyType::String;
      return true;
    }
    if ((literal.kind == Literal::Kind::String) &&
        (std::strcmp(literal.text, "component") == 0)) {
      fields->isComponent = true;
      fields->type = ScriptPropertyType::Entity;
      return true;
    }
    if (literal.kind == Literal::Kind::String) {
      for (std::uint32_t i = 0U; i < math::kScriptPropertyTypeCount; ++i) {
        const auto type = static_cast<ScriptPropertyType>(i);
        if (std::strcmp(literal.text, script_property_type_name(type)) == 0) {
          fields->type = type;
          return true;
        }
      }
    }
    diagnose(m_out, decl->line,
             "property '%s': type is one of \"bool\", \"integer\", \"float\", "
             "\"string\", \"vec3\", \"color\", \"enum\", \"entity\", "
             "\"asset\" and \"component\"",
             decl->name);
    return false;
  }

  /// A `{ ... }` default as a vector of `type`: three numbers for a vec3,
  /// three or four for a color, whose alpha is then 1.
  bool vector_to_value(const Literal &literal, const char *name,
                       std::uint32_t line, const ScriptPropertyType *type,
                       ScriptPropertyValue *out) noexcept {
    const bool vec3 = (type != nullptr) && (*type == ScriptPropertyType::Vec3);
    const bool color =
        (type != nullptr) && (*type == ScriptPropertyType::Color);
    if ((!vec3 && !color) || (vec3 && (literal.components != 3U)) ||
        (color && (literal.components < 3U))) {
      diagnose(m_out, line,
               "property '%s': a { ... } default is three numbers of a "
               "type = \"vec3\", or three or four of a type = \"color\"",
               name);
      return false;
    }
    *out = ScriptPropertyValue{};
    out->type = *type;
    std::memcpy(out->vector, literal.vector, sizeof(out->vector));
    if (color && (literal.components == 3U)) {
      out->vector[3] = 1.0F;
    }
    return true;
  }

  /// A string literal as a value, when it fits and its escapes are read.
  bool string_to_value(const Literal &literal, const char *name,
                       std::uint32_t line, ScriptPropertyValue *out) noexcept {
    if (!literal.textFits || !literal.textReadable) {
      diagnose(m_out, line,
               literal.textFits
                   ? "property '%s': the string uses an escape the editor "
                     "does not read"
                   : "property '%s': the string is longer than %u bytes",
               name,
               static_cast<unsigned>(ScriptPropertyValue::kMaxTextLength));
      return false;
    }
    out->type = ScriptPropertyType::String;
    std::memcpy(out->text, literal.text, sizeof(out->text));
    return true;
  }

  /// Converts a literal to a value of `*type`, or of the literal's own
  /// type when `type` is null.
  bool literal_to_value(const Literal &literal, const char *name,
                        std::uint32_t line, const ScriptPropertyType *type,
                        ScriptPropertyValue *out) noexcept {
    ScriptPropertyValue value{};
    switch (literal.kind) {
    case Literal::Kind::Bool:
      value.type = ScriptPropertyType::Bool;
      value.boolValue = literal.boolValue;
      break;
    case Literal::Kind::Number:
      if (literal.number.isFloat) {
        value.type = ScriptPropertyType::Float;
        value.floatValue = static_cast<float>(literal.number.value);
      } else {
        value.type = ScriptPropertyType::Integer;
        value.integerValue = literal.number.integer;
      }
      break;
    case Literal::Kind::String:
      if (!string_to_value(literal, name, line, &value)) {
        return false;
      }
      break;
    case Literal::Kind::Vector:
      if (!vector_to_value(literal, name, line, type, &value)) {
        return false;
      }
      break;
    case Literal::Kind::Strings:
      diagnose(m_out, line,
               "property '%s': a list of strings is an enum's values, not "
               "a default",
               name);
      return false;
    case Literal::Kind::None:
      return false;
    }
    if ((type != nullptr) && (*type != value.type)) {
      // An integer literal is a fine default for a float property.
      if ((*type == ScriptPropertyType::Float) &&
          (value.type == ScriptPropertyType::Integer)) {
        const auto integer = value.integerValue;
        value = ScriptPropertyValue{};
        value.type = ScriptPropertyType::Float;
        value.floatValue = static_cast<float>(integer);
      } else {
        diagnose(m_out, line, "property '%s': the default is not a %s", name,
                 script_property_type_name(*type));
        return false;
      }
    }
    if (!math::script_property_value_is_valid(value)) {
      diagnose(m_out, line, "property '%s': the default is out of range", name);
      return false;
    }
    *out = value;
    return true;
  }

  /// Reads a literal at the cursor, advancing past it; false, with the
  /// cursor unmoved past what it read, for anything else.
  bool read_literal(Literal *out) noexcept {
    if (is_name(m_token, "true") || is_name(m_token, "false")) {
      out->kind = Literal::Kind::Bool;
      out->boolValue = is_name(m_token, "true");
      advance();
      return true;
    }
    if (m_token.kind == TokenKind::String) {
      out->kind = Literal::Kind::String;
      std::memcpy(out->text, m_token.text, sizeof(out->text));
      out->textFits = m_token.textFits;
      out->textReadable = m_token.textReadable;
      advance();
      return true;
    }
    if (is_symbol(m_token, "{")) {
      advance(); // past '{'
      return (m_token.kind == TokenKind::String) ? read_strings(out)
                                                 : read_vector(out);
    }
    if (!read_number(&out->number)) {
      return false;
    }
    out->kind = Literal::Kind::Number;
    return true;
  }

  /// Reads a number literal, with its sign, at the cursor.
  bool read_number(NumberLiteral *out) noexcept {
    bool negative = false;
    if (is_symbol(m_token, "-")) {
      negative = true;
      advance();
    }
    if (m_token.kind != TokenKind::Number) {
      return false;
    }
    *out = parse_number(m_token, negative);
    advance();
    return out->ok;
  }

  /// Reads the rest of `{ n, n, n }` or `{ n, n, n, n }`, past its '{', as
  /// a vec3 or a color default is written. Anything else is skipped to its
  /// closing brace, so the table around it reads on.
  bool read_vector(Literal *out) noexcept {
    std::size_t count = 0U;
    bool ok = true;
    while (ok && !is_symbol(m_token, "}")) {
      NumberLiteral number{};
      ok = (count < 4U) && read_number(&number);
      if (ok) {
        out->vector[count++] = static_cast<float>(number.value);
        if (is_symbol(m_token, ",") || is_symbol(m_token, ";")) {
          advance();
        } else {
          ok = is_symbol(m_token, "}");
        }
      }
    }
    skip_to_closing_brace();
    out->kind = Literal::Kind::Vector;
    out->components = count;
    return ok;
  }

  /// Reads the rest of `{ "a", "b", ... }`, past its '{', as an enum's
  /// values are written; like read_vector, anything else is skipped to its
  /// closing brace.
  bool read_strings(Literal *out) noexcept {
    out->kind = Literal::Kind::Strings;
    bool ok = true;
    while (ok && !is_symbol(m_token, "}")) {
      ok = (m_token.kind == TokenKind::String) && m_token.textFits &&
           m_token.textReadable && append_string(out, m_token.text);
      if (ok) {
        advance();
        if (is_symbol(m_token, ",") || is_symbol(m_token, ";")) {
          advance();
        } else {
          ok = is_symbol(m_token, "}");
        }
      }
    }
    skip_to_closing_brace();
    return ok;
  }

  /// Advances past the `}` that closes the table the cursor is in.
  void skip_to_closing_brace() noexcept {
    int depth = 0;
    while ((m_token.kind != TokenKind::End) &&
           (m_token.kind != TokenKind::Error)) {
      if (is_symbol(m_token, "{")) {
        ++depth;
      } else if (is_symbol(m_token, "}")) {
        if (depth == 0) {
          advance();
          return;
        }
        --depth;
      }
      advance();
    }
  }

  /// True when the cursor ends a value: a separator or the closing brace.
  bool at_value_end() const noexcept {
    return is_symbol(m_token, ",") || is_symbol(m_token, ";") ||
           is_symbol(m_token, "}");
  }

  /// Skips the rest of a value, leaving the cursor on the separator or
  /// closing brace that ends it.
  void skip_value() noexcept {
    int depth = 0;
    while ((m_token.kind != TokenKind::End) &&
           (m_token.kind != TokenKind::Error)) {
      if (is_symbol(m_token, "{") || is_symbol(m_token, "(") ||
          is_symbol(m_token, "[")) {
        ++depth;
      } else if (is_symbol(m_token, "}") || is_symbol(m_token, ")") ||
                 is_symbol(m_token, "]")) {
        if (depth == 0) {
          return;
        }
        --depth;
      } else if ((depth == 0) &&
                 (is_symbol(m_token, ",") || is_symbol(m_token, ";"))) {
        return;
      }
      advance();
    }
  }

  /// Skips a whole `{ ... }` at the cursor.
  void skip_table() noexcept {
    advance();
    skip_value();
    while (!is_symbol(m_token, "}") && (m_token.kind != TokenKind::End) &&
           (m_token.kind != TokenKind::Error)) {
      advance();
      skip_value();
    }
    if (is_symbol(m_token, "}")) {
      advance();
    }
  }

  void add(const ScriptPropertyDecl &decl) noexcept {
    if (find_script_property(*m_out, decl.name) != nullptr) {
      diagnose(m_out, decl.line,
               "property '%s' is declared twice; the first "
               "declaration is read",
               decl.name);
      return;
    }
    if (m_out->count >= ScriptPropertySchema::kMaxProperties) {
      diagnose(m_out, decl.line,
               "property '%s' is past the %u a script can declare", decl.name,
               static_cast<unsigned>(ScriptPropertySchema::kMaxProperties));
      return;
    }
    m_out->properties[m_out->count++] = decl;
  }

  Lexer *m_lexer;
  ScriptPropertySchema *m_out;
  Token m_token{};
  std::uint32_t m_firstLine = 0U;
};

} // namespace

void scan_script_properties(const char *source, std::size_t length,
                            ScriptPropertySchema *out) noexcept {
  if (out == nullptr) {
    return;
  }
  *out = ScriptPropertySchema{};
  if ((source == nullptr) || (length == 0U)) {
    return;
  }
  Lexer lexer(source, length);
  PropertyReader reader(&lexer, out);
  reader.scan();
}

const ScriptPropertyDecl *
find_script_property(const ScriptPropertySchema &schema,
                     const char *name) noexcept {
  if (name == nullptr) {
    return nullptr;
  }
  for (std::size_t i = 0U; i < schema.count; ++i) {
    if (std::strcmp(schema.properties[i].name, name) == 0) {
      return &schema.properties[i];
    }
  }
  return nullptr;
}

const char *script_property_option(const ScriptPropertyDecl &decl,
                                   std::size_t index) noexcept {
  if (index >= decl.optionCount) {
    return nullptr;
  }
  const char *at = decl.options;
  for (std::size_t i = 0U; i < index; ++i) {
    at += std::strlen(at) + 1U;
  }
  return at;
}

std::size_t find_script_property_option(const ScriptPropertyDecl &decl,
                                        const char *text) noexcept {
  for (std::size_t i = 0U; (text != nullptr) && (i < decl.optionCount); ++i) {
    if (std::strcmp(script_property_option(decl, i), text) == 0) {
      return i;
    }
  }
  return decl.optionCount;
}

void script_property_kind_name(content::AssetTypeTag tag, char *out,
                               std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return;
  }
  const char *label = content::asset_type_label(tag);
  std::size_t i = 0U;
  for (; (label[i] != '\0') && (i + 1U < capacity); ++i) {
    const char c = label[i];
    out[i] = (c == ' ') ? '_' : core::ascii_lower(c);
  }
  out[i] = '\0';
}

const char *script_property_type_name(math::ScriptPropertyType type) noexcept {
  switch (type) {
  case math::ScriptPropertyType::Bool:
    return "bool";
  case math::ScriptPropertyType::Integer:
    return "integer";
  case math::ScriptPropertyType::Float:
    return "float";
  case math::ScriptPropertyType::String:
    return "string";
  case math::ScriptPropertyType::Vec3:
    return "vec3";
  case math::ScriptPropertyType::Color:
    return "color";
  case math::ScriptPropertyType::Entity:
    return "entity";
  case math::ScriptPropertyType::Asset:
    return "asset";
  }
  return "unknown";
}

} // namespace engine::scripting
