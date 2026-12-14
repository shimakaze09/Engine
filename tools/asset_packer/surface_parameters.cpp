// Implements the surface cook's parameter reader and index writer
// (surface_parameters.h).

#include "surface_parameters.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>

#include "engine/core/json.h"
#include "engine/core/text_parse.h"
#include "engine/renderer/program_parameters.h"

namespace engine::tools {
namespace {

/// One declaration macro: its name after ENGINE_PARAM_, the type the
/// index records, and how many numbers it takes.
struct ParameterMacro final {
  std::string_view suffix;
  const char *type;
  std::size_t components;
};

constexpr ParameterMacro kMacros[] = {{"FLOAT", "float", 1U},
                                      {"VEC2", "vec2", 2U},
                                      {"VEC3", "vec3", 3U},
                                      {"VEC4", "vec4", 4U},
                                      {"TEXTURE", "texture", 0U}};

constexpr std::string_view kTextureType = "texture";

constexpr std::string_view kPrefix = "ENGINE_PARAM_";

/// Steps `at` past spaces and tabs in `line`.
void skip_blanks(std::string_view line, std::size_t *at) {
  while ((*at < line.size()) && ((line[*at] == ' ') || (line[*at] == '\t'))) {
    ++*at;
  }
}

/// Reads the identifier at `*at`; empty when there is none.
std::string_view read_identifier(std::string_view line, std::size_t *at) {
  const std::size_t start = *at;
  while ((*at < line.size()) &&
         ((std::isalnum(static_cast<unsigned char>(line[*at])) != 0) ||
          (line[*at] == '_'))) {
    ++*at;
  }
  const std::string_view name = line.substr(start, *at - start);
  if (!name.empty() &&
      (std::isdigit(static_cast<unsigned char>(name[0])) != 0)) {
    return {};
  }
  return name;
}

/// Reads the finite number at `*at`: the token up to the next blank,
/// comma or parenthesis, parsed whole as the engine parses every number
/// token.
bool read_number(std::string_view line, std::size_t *at, float *out) {
  std::size_t end = *at;
  while ((end < line.size()) && (line[end] != ',') && (line[end] != ')') &&
         (line[end] != ' ') && (line[end] != '\t')) {
    ++end;
  }
  const std::string token(line.substr(*at, end - *at));
  if (!core::parse_float_token(token.c_str(), out)) {
    return false;
  }
  *at = end;
  return true;
}

/// Whether nothing but a semicolon and a comment follows `at`.
bool only_trailer(std::string_view line, std::size_t at) {
  skip_blanks(line, &at);
  if ((at < line.size()) && (line[at] == ';')) {
    ++at;
    skip_blanks(line, &at);
  }
  return (at == line.size()) || (line.substr(at, 2U) == "//");
}

/// Parses one declaration line; false with `*why` when it is not one.
bool parse_declaration(std::string_view line, SurfaceParameter *out,
                       const char **why) {
  std::size_t at = kPrefix.size();
  const ParameterMacro *macro = nullptr;
  for (const ParameterMacro &candidate : kMacros) {
    if (line.substr(at, candidate.suffix.size()) == candidate.suffix) {
      macro = &candidate;
    }
  }
  *why = "not ENGINE_PARAM_FLOAT, _VEC2, _VEC3, _VEC4 or _TEXTURE";
  if (macro == nullptr) {
    return false;
  }
  at += macro->suffix.size();
  skip_blanks(line, &at);
  *why = "no opening parenthesis";
  if ((at >= line.size()) || (line[at++] != '(')) {
    return false;
  }
  skip_blanks(line, &at);
  const std::string_view name = read_identifier(line, &at);
  *why = "the name is not an identifier of at most 31 characters";
  if (name.empty() || (name.size() > kMaxSurfaceParameterName)) {
    return false;
  }
  out->name = std::string(name);
  out->type = macro->type;
  out->defaults.clear();
  *why = "not one finite number per component";
  for (std::size_t i = 0U; i < macro->components; ++i) {
    skip_blanks(line, &at);
    if ((at >= line.size()) || (line[at++] != ',')) {
      return false;
    }
    skip_blanks(line, &at);
    float value = 0.0F;
    if (!read_number(line, &at, &value)) {
      return false;
    }
    out->defaults.push_back(value);
  }
  skip_blanks(line, &at);
  return (at < line.size()) && (line[at] == ')') && only_trailer(line, at + 1U);
}

/// How many of `parameters` are textures.
std::size_t texture_count(const std::vector<SurfaceParameter> &parameters) {
  return static_cast<std::size_t>(
      std::ranges::count_if(parameters, [](const SurfaceParameter &parameter) {
        return parameter.type == kTextureType;
      }));
}

/// "line N: <what>" for an error.
std::string at_line(std::size_t number, const std::string &what) {
  return "line " + std::to_string(number) + ": " + what;
}

} // namespace

bool parse_surface_parameters(const std::string &text,
                              std::vector<SurfaceParameter> *outParameters,
                              std::string *outError) {
  outParameters->clear();
  std::size_t number = 0U;
  for (std::size_t start = 0U; start <= text.size();) {
    const std::size_t end = std::min(text.find('\n', start), text.size());
    std::string_view line(text.data() + start, end - start);
    start = end + 1U;
    ++number;
    if (!line.empty() && (line.back() == '\r')) {
      line.remove_suffix(1U);
    }
    std::size_t at = 0U;
    skip_blanks(line, &at);
    line.remove_prefix(at);
    if (line.substr(0U, kPrefix.size()) != kPrefix) {
      continue;
    }
    SurfaceParameter parameter{};
    const char *why = nullptr;
    if (!parse_declaration(line, &parameter, &why)) {
      *outError = at_line(number, why);
      return false;
    }
    for (const SurfaceParameter &earlier : *outParameters) {
      if (earlier.name == parameter.name) {
        *outError = at_line(number, parameter.name + " is declared twice");
        return false;
      }
    }
    if (outParameters->size() == kMaxSurfaceParameters) {
      *outError = at_line(number, "more than 16 parameters");
      return false;
    }
    if ((parameter.type == kTextureType) &&
        (texture_count(*outParameters) ==
         renderer::kAuthoredSurfaceTextureUnits.count)) {
      *outError = at_line(number, "more than 2 textures, the units an "
                                  "authored surface has (5 and 6)");
      return false;
    }
    outParameters->push_back(std::move(parameter));
  }
  return true;
}

std::string
surface_index_document(const std::vector<std::string> &binaries,
                       const std::vector<SurfaceParameter> &parameters) {
  core::JsonWriter writer{core::JsonLayout::Lines};
  writer.begin_object();
  writer.write_uint("version", 1U);
  writer.begin_array("binaries");
  for (const std::string &binary : binaries) {
    writer.write_string_value(binary.c_str());
  }
  writer.end_array();
  writer.begin_array("parameters");
  for (const SurfaceParameter &parameter : parameters) {
    writer.begin_object();
    writer.write_string("name", parameter.name.c_str());
    writer.write_string("type", parameter.type.c_str());
    writer.begin_array("default");
    for (const float value : parameter.defaults) {
      writer.write_float_value(value);
    }
    writer.end_array();
    writer.end_object();
  }
  writer.end_array();
  writer.end_object();
  return writer.ok() ? std::string(writer.result(), writer.result_size()) + "\n"
                     : std::string{};
}

std::string
surface_texture_units(const std::vector<SurfaceParameter> &parameters) {
  std::string text = "// The units the surface cook gave this surface's "
                     "textures.\n";
  unsigned unit = renderer::kAuthoredSurfaceTextureUnits.first;
  for (const SurfaceParameter &parameter : parameters) {
    if (parameter.type == kTextureType) {
      text += "#define ENGINE_TEXTURE_UNIT_" + parameter.name + " " +
              std::to_string(unit++) + "\n";
    }
  }
  return text;
}

} // namespace engine::tools
