// The editor's font chain (#610): Inter for Latin text with a CJK face
// merged behind it, so a Chinese or Japanese entity name, folder or field
// renders instead of drawing as missing-glyph boxes, in the body font and
// in the SemiBold title face alike, set to the em of the Latin text beside
// it, and every letter inside its own line. The face is the author's chosen
// file, else the Noto Sans SC that ships in the engine's content
// (engine/fonts), else a system font; so the glyph checks run on every
// machine, fonts or not. The chosen file persists as a preference in the
// layout file.

#include "editor_fonts.h"
#include "editor_preference_store.h"
#include "editor_preferences.h"

#include "../test_harness.h"

#include "../asset_root.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace {

using engine::editor::EditorFontResult;
using engine::editor::load_editor_fonts;
using engine::tests::TestContext;

/// The size the fonts are loaded at, their line's height in pixels.
constexpr float kFontSize = 17.0F;

int g_overrideWarnings = 0;

void count_override_warnings(engine::core::LogLevel level, const char *channel,
                             const char *message,
                             void * /*userData*/) noexcept {
  if ((level == engine::core::LogLevel::Warning) && (channel != nullptr) &&
      (std::strcmp(channel, "editor") == 0) && (message != nullptr) &&
      (std::strstr(message, "editor.cjk_font") != nullptr)) {
    ++g_overrideWarnings;
  }
}

/// Runs the chain in a fresh ImGui context whose renderer honours texture
/// requests, as the editor's does; `probe` then sees the loaded font.
template <typename Probe>
EditorFontResult with_fonts(const char *cjkOverride, Probe &&probe) {
  ImGuiContext *context = ImGui::CreateContext();
  ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  const EditorFontResult result =
      load_editor_fonts(ImGui::GetIO().Fonts, kFontSize, cjkOverride);
  ImFont *font = (ImGui::GetIO().Fonts->Fonts.Size > 0)
                     ? ImGui::GetIO().Fonts->Fonts[0]
                     : nullptr;
  probe(font);
  ImGui::DestroyContext(context);
  return result;
}

/// Whether `glyph`, just rasterized into `atlas`, has ink to see lower than
/// `line` pixels from the top of its line. A glyph's box is rounded out to
/// whole pixels, so its last row may hold a few thousandths of a pixel's
/// ink; white text over black covering under 1/64 of a pixel stays within
/// 4 of 255 levels of the black beside it, which no eye tells apart.
bool inks_below(const ImFontAtlas &atlas, const ImFontGlyph &glyph,
                float line) {
  constexpr unsigned char kSeenCoverage = 4U;
  ImTextureData *texture = atlas.TexData;
  const auto pixel = [](float uv, int size) noexcept {
    return static_cast<int>(std::lround(uv * static_cast<float>(size)));
  };
  const int left = pixel(glyph.U0, texture->Width);
  const int right = pixel(glyph.U1, texture->Width);
  const int bottom = pixel(glyph.V1, texture->Height);
  const int past = static_cast<int>(std::ceil(glyph.Y1 - line));
  for (int y = bottom - past; y < bottom; ++y) {
    for (int x = left; x < right; ++x) {
      const auto *at =
          static_cast<const unsigned char *>(texture->GetPixelsAt(x, y));
      if (at[texture->BytesPerPixel - 1] >= kSeenCoverage) {
        return true;
      }
    }
  }
  return false;
}

/// How many of the letters with tails `font` was asked for, and how many of
/// them have ink outside their line, over every whole size from 13 pixels to
/// 48.
struct TailCount final {
  int letters = 0;
  int hanging = 0;
};

void count_tails(ImFont *font, TailCount *count) {
  for (int size = 13; (font != nullptr) && (size <= 48); ++size) {
    const auto line = static_cast<float>(size);
    ImFontBaked *baked = font->GetFontBaked(line);
    for (const char letter : {'g', 'j', 'p', 'q', 'y'}) {
      const ImFontGlyph *glyph =
          baked->FindGlyphNoFallback(static_cast<ImWchar>(letter));
      if (glyph == nullptr) {
        continue;
      }
      ++count->letters;
      if (inks_below(*ImGui::GetIO().Fonts, *glyph, line)) {
        ++count->hanging;
        std::printf("%c hangs out of a line of %d pixels\n", letter, size);
      }
    }
  }
}

} // namespace

/// Runs this executable or test program.
int main() {
  TestContext t;
  if (!engine::tests::enter_asset_root()) {
    t.fail("locate the repository's engine_assets/fonts");
    return t.finish("editor_fonts");
  }
  // The engine mount as bootstrap makes it: the bundled faces load through
  // it.
  const std::string engineRoot = engine::tests::engine_root_path();
  const std::string interFace = engineRoot + "/fonts/Inter-Medium.otf";
  t.check(engine::core::mount("engine", engineRoot.c_str()),
          "mount the engine content");
  t.check(engine::core::initialize_logging(), "initialize logging");
  t.check(engine::core::log_register_sink(&count_override_warnings, nullptr),
          "register the warning sink");

  // --- No override: the bundled face, on any machine.
  bool glyphsResolve = false;
  const EditorFontResult system =
      with_fonts("", [&glyphsResolve](ImFont *font) {
        // 主 and 角 (Chinese), の and ア (Japanese kana).
        glyphsResolve = (font != nullptr) && font->IsGlyphInFont(0x4E3B) &&
                        font->IsGlyphInFont(0x89D2) &&
                        font->IsGlyphInFont(0x306E) &&
                        font->IsGlyphInFont(0x30A2);
      });
  t.check(system.latin, "Inter loads for Latin text");
  t.check(system.cjk && (std::strcmp(system.cjkPath,
                                     engine::editor::kBundledCjkFontPath) == 0),
          "the bundled CJK face is merged when no font is chosen");
  t.check(glyphsResolve,
          "Chinese and Japanese characters resolve to glyphs in the editor "
          "font");

  // --- The title face: Inter SemiBold beside the body font, with the same
  // CJK face behind it.
  bool titleBeside = false;
  bool titleGlyphs = false;
  const EditorFontResult titled =
      with_fonts("", [&titleBeside, &titleGlyphs](ImFont *body) {
        ImFont *title = engine::editor::editor_title_font();
        titleBeside = (title != nullptr) && (title != body);
        titleGlyphs = (title != nullptr) && title->IsGlyphInFont('A') &&
                      title->IsGlyphInFont(0x4E3B);
      });
  t.check((titled.title != nullptr) && titleBeside,
          "Inter SemiBold loads as the title face, beside the body font");
  t.check(titleGlyphs, "a Chinese title resolves to glyphs as a row does");

  // --- An ideograph is one em wide in its own face, and a line sets every
  // face to one em, so its width is Inter's em: 2048 units of a line of
  // 2478 (its ascender 1984, its descender -494). The tolerance is a
  // float's rounding over those few operations.
  float bodyWidth = 0.0F;
  float titleWidth = 0.0F;
  static_cast<void>(with_fonts("", [&](ImFont *body) {
    constexpr const char *kLord = "\xE4\xB8\xBB";
    constexpr float kAnyWidth = 1.0e6F;
    ImFont *title = engine::editor::editor_title_font();
    if ((body != nullptr) && (title != nullptr)) {
      bodyWidth = body->CalcTextSizeA(kFontSize, kAnyWidth, 0.0F, kLord).x;
      titleWidth =
          title->CalcTextSizeA(kFontSize * 2.0F, kAnyWidth, 0.0F, kLord).x;
    }
  }));
  constexpr float kInterEm = kFontSize * 2048.0F / 2478.0F;
  t.check(std::fabs(bodyWidth - kInterEm) < 1.0e-3F,
          "a Chinese character is set to the em of the text beside it");
  t.check(std::fabs(titleWidth - (kInterEm * 2.0F)) < 2.0e-3F,
          "in a title too, at any size");

  // --- The tails of letters end inside their line at every size, so text
  // cut to its line keeps them. ImGui's own baseline sets 15 pixel text a
  // pixel low, where the hub's rows, the Log and the asset tiles cut the
  // tails off.
  TailCount tails{};
  static_cast<void>(with_fonts("", [&tails](ImFont *body) {
    count_tails(body, &tails);
    count_tails(engine::editor::editor_title_font(), &tails);
  }));
  constexpr int kFacesSizesLetters = 2 * 36 * 5;
  t.check((tails.letters == kFacesSizesLetters) && (tails.hanging == 0),
          "no letter's tail hangs out of its line, in either face");

  // --- An override that cannot be read is reported and does not stop the
  // chain.
  g_overrideWarnings = 0;
  const EditorFontResult missing =
      with_fonts("no/such/font.ttc", [](ImFont *) {});
  t.check(g_overrideWarnings == 1,
          "an unreadable editor.cjk_font is reported once");
  t.check((missing.cjk == system.cjk) &&
              (std::strcmp(missing.cjkPath, system.cjkPath) == 0),
          "and the bundled face still loads");

  // --- An override too small to be a font is refused before ImGui sees
  // it: ImGui asserts on one, which would abort an assert-enabled editor.
  {
    std::FILE *file = nullptr;
#ifdef _WIN32
    if (fopen_s(&file, "editor_fonts_test_tiny.ttf", "wb") != 0) {
      file = nullptr;
    }
#else
    file = std::fopen("editor_fonts_test_tiny.ttf", "wb");
#endif
    const bool written =
        (file != nullptr) && (std::fwrite("not a font", 1U, 10U, file) == 10U);
    if (file != nullptr) {
      std::fclose(file);
    }
    t.check(written, "write a ten-byte file");
    g_overrideWarnings = 0;
    const EditorFontResult tiny =
        with_fonts("editor_fonts_test_tiny.ttf", [](ImFont *) {});
    std::remove("editor_fonts_test_tiny.ttf");
    t.check((g_overrideWarnings == 1) && (tiny.cjk == system.cjk),
            "a file too small to be a font is refused and reported");
  }

  // --- A readable override comes first. Any font file proves the order.
  const EditorFontResult chosen = with_fonts(interFace.c_str(), [](ImFont *) {});
  t.check(chosen.cjk && (std::strcmp(chosen.cjkPath, interFace.c_str()) == 0),
          "editor.cjk_font is tried before the bundled and system fonts");

  // --- The chosen file persists with the layout: the preferences section
  // written into the layout file carries it, and loading that section
  // restores it before the fonts are built.
  {
    ImGuiContext *context = ImGui::CreateContext();
    t.check(engine::core::initialize_cvars(), "initialize cvars");
    engine::editor::register_editor_preferences();
    t.check(
        engine::core::cvar_set_string("editor.cjk_font", "fonts/custom.ttf"),
        "choose a font");
    char section[256] = {};
    const std::size_t written =
        engine::editor::editor_preferences_section(section, sizeof(section));
    t.check(
        (written > 0U) &&
            (std::strstr(section, "[EnginePreferences][Editor]") != nullptr) &&
            (std::strstr(section, "CjkFont=fonts/custom.ttf") != nullptr),
        "the layout file carries the chosen font");
    t.check(engine::core::cvar_set_string("editor.cjk_font", ""),
            "forget the choice");
    ImGui::LoadIniSettingsFromMemory(section, written);
    t.check(std::strcmp(engine::core::cvar_get_string("editor.cjk_font", ""),
                        "fonts/custom.ttf") == 0,
            "loading the layout restores it");
    engine::core::shutdown_cvars();
    ImGui::DestroyContext(context);
  }

  engine::core::shutdown_logging();
  return t.finish("editor_fonts");
}
