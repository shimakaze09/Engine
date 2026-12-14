// Verifies the surface cook's parameter reader and index writer
// (tools/asset_packer/surface_parameters.h): every declaration macro
// reads with its type and defaults, in order, past comments and other
// lines; a malformed declaration, a name declared twice, one too many or
// a third texture is refused with the line named; the index is the same
// bytes for the same input and carries what the renderer reads; and the
// units include numbers the textures from 5.

#include <cstdio>
#include <string>
#include <vector>

#include "../test_harness.h"
#include "surface_parameters.h"

namespace {

namespace et = engine::tools;

/// Whether `text` is refused with an error naming `line`.
bool refused_at(const std::string &text, const char *line) {
  std::vector<et::SurfaceParameter> parameters{};
  std::string why{};
  return !et::parse_surface_parameters(text, &parameters, &why) &&
         (why.find(line) == 0U);
}

} // namespace

int main() {
  engine::tests::TestContext ctx;

  const std::string surface = "// a comment naming ENGINE_PARAM_FLOAT\n"
                              "ENGINE_PARAM_FLOAT(u_terminator, 0.6);\n"
                              "  ENGINE_PARAM_VEC2(u_b, -1, 2.5e-1) // note\n"
                              "ENGINE_PARAM_VEC3( u_c ,0.4,0.5 , 1.0 );\r\n"
                              "\tENGINE_PARAM_VEC4(u_d, 1, 2, 3, 4);\n"
                              "vec3 surface_light() { return u_c.xyz; }\n";
  std::vector<et::SurfaceParameter> parameters{};
  std::string why{};
  ctx.check(et::parse_surface_parameters(surface, &parameters, &why),
            "every declaration macro reads");
  ctx.check(parameters.size() == 4U, "four declarations, comments skipped");
  if (parameters.size() == 4U) {
    ctx.check((parameters[0].name == "u_terminator") &&
                  (parameters[0].type == "float") &&
                  (parameters[0].defaults == std::vector<float>{0.6F}),
              "a float with its default");
    ctx.check((parameters[1].type == "vec2") &&
                  (parameters[1].defaults == std::vector<float>{-1.0F, 0.25F}),
              "a vec2, signed and exponent numbers, a trailing comment");
    ctx.check(
        (parameters[2].name == "u_c") &&
            (parameters[2].defaults == std::vector<float>{0.4F, 0.5F, 1.0F}),
        "a vec3 with blanks around its parts and a CRLF");
    ctx.check((parameters[3].type == "vec4") &&
                  (parameters[3].defaults.size() == 4U),
              "a vec4 after a tab");
  }

  ctx.check(refused_at("\nENGINE_PARAM_MAT4(u_m, 1);\n", "line 2:"),
            "an unknown macro is refused, naming its line");
  ctx.check(refused_at("ENGINE_PARAM_VEC3(u_c, 1, 2);\n", "line 1:"),
            "too few numbers are refused");
  ctx.check(refused_at("ENGINE_PARAM_FLOAT(u_c, 1, 2);\n", "line 1:"),
            "too many numbers are refused");
  ctx.check(refused_at("ENGINE_PARAM_FLOAT(u_c, nan);\n", "line 1:"),
            "a number that is not finite is refused");
  ctx.check(refused_at("ENGINE_PARAM_FLOAT(2u, 1);\n", "line 1:"),
            "a name that is not an identifier is refused");
  ctx.check(refused_at("ENGINE_PARAM_FLOAT(u_c, 1) x\n", "line 1:"),
            "anything but a semicolon and a comment after it is refused");
  ctx.check(
      refused_at("ENGINE_PARAM_FLOAT(u_a_name_of_thirty_two_letters_x, 1)\n",
                 "line 1:"),
      "a name past 31 characters is refused");
  std::vector<et::SurfaceParameter> longest{};
  ctx.check(et::parse_surface_parameters("ENGINE_PARAM_FLOAT(u" +
                                             std::string(30U, 'a') + ", 1);\n",
                                         &longest, &why) &&
                (longest.size() == 1U) && (longest[0].name.size() == 31U),
            "a name of exactly 31 characters reads");
  ctx.check(
      refused_at("ENGINE_PARAM_FLOAT(u_x, 1);\nENGINE_PARAM_VEC2(u_x, 1, 2);\n",
                 "line 2:"),
      "a name declared twice is refused");
  std::string seventeen{};
  for (int i = 0; i < 17; ++i) {
    seventeen += "ENGINE_PARAM_FLOAT(u_" + std::to_string(i) + ", 0);\n";
  }
  ctx.check(refused_at(seventeen, "line 17:"),
            "a seventeenth parameter is refused");

  const std::vector<std::string> binaries{"s.surface.default.spirv.bin",
                                          "s.surface.SKINNED.spirv.bin"};
  const std::string index = et::surface_index_document(binaries, parameters);
  ctx.check(index == et::surface_index_document(binaries, parameters),
            "the index is the same bytes for the same input");
  ctx.check(index.find("\"version\": 1") != std::string::npos,
            "the index names its version");
  ctx.check(index.find("\"s.surface.SKINNED.spirv.bin\"") != std::string::npos,
            "the index lists the binaries");
  ctx.check((index.find("\"name\": \"u_terminator\"") != std::string::npos) &&
                (index.find("\"type\": \"vec3\"") != std::string::npos),
            "the index names each parameter and its type");
  // Textures (#1488): two read, in order among the numbers, with no
  // default; the index records them; a third is refused at its line; and
  // the units include gives them 5 and 6 in declaration order.
  std::vector<et::SurfaceParameter> textures{};
  ctx.check(et::parse_surface_parameters(
                "ENGINE_PARAM_TEXTURE(s_ramp);\n"
                "ENGINE_PARAM_FLOAT(u_x, 1);\n"
                "  ENGINE_PARAM_TEXTURE( s_tint ) // the tint\n",
                &textures, &why),
            "two texture declarations read");
  ctx.check((textures.size() == 3U) && (textures[0].name == "s_ramp") &&
                (textures[0].type == "texture") &&
                textures[0].defaults.empty() && (textures[2].name == "s_tint"),
            "each texture keeps its name and order, with no default");
  ctx.check(et::surface_texture_units(textures) ==
                "// The units the surface cook gave this surface's "
                "textures.\n"
                "#define ENGINE_TEXTURE_UNIT_s_ramp 5\n"
                "#define ENGINE_TEXTURE_UNIT_s_tint 6\n",
            "the units include gives the textures 5 and 6");
  ctx.check(et::surface_texture_units(parameters) ==
                "// The units the surface cook gave this surface's "
                "textures.\n",
            "a surface with no texture gets no unit");
  ctx.check(et::surface_index_document(binaries, textures)
                    .find("\"type\": \"texture\"") != std::string::npos,
            "the index names a texture's type");
  ctx.check(refused_at("ENGINE_PARAM_TEXTURE(s_a);\nENGINE_PARAM_TEXTURE(s_b);"
                       "\nENGINE_PARAM_TEXTURE(s_c);\n",
                       "line 3:"),
            "a third texture is refused, naming its line");
  ctx.check(refused_at("ENGINE_PARAM_TEXTURE(s_a, 1);\n", "line 1:"),
            "a texture with a default is refused");
  return ctx.finish("surface_parameters_test");
}
