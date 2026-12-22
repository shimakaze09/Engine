// Implements the editor font chain declared in editor_fonts.h.

#include "editor_fonts.h"

#include "engine/core/logging.h"
#include "engine/core/vfs.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

namespace engine::editor {

namespace {

/// The Latin faces that ship with the engine, under the engine mount:
/// the body's weight and the titles'.
constexpr const char *kLatinFontPath = "engine/fonts/Inter-Medium.otf";
constexpr const char *kTitleFontPath = "engine/fonts/Inter-SemiBold.otf";

/// The title face, once loaded.
ImFont *g_titleFont = nullptr;

#if defined(_WIN32)
constexpr const char *kCjkCandidates[] = {
    "C:/Windows/Fonts/msyh.ttc",    "C:/Windows/Fonts/msyh.ttf",
    "C:/Windows/Fonts/YuGothM.ttc", "C:/Windows/Fonts/meiryo.ttc",
    "C:/Windows/Fonts/simhei.ttf",  "C:/Windows/Fonts/simsun.ttc",
};
#elif defined(__APPLE__)
constexpr const char *kCjkCandidates[] = {
    "/System/Library/Fonts/PingFang.ttc",
    "/System/Library/Fonts/Hiragino Sans GB.ttc",
    "/System/Library/Fonts/STHeiti Medium.ttc",
    "/Library/Fonts/Arial Unicode.ttf",
};
#else
constexpr const char *kCjkCandidates[] = {
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
    "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
    "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
    "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
};
#endif

// ImGui asserts on font data this size or smaller, which in an
// assert-enabled build would let a mistyped editor.cjk_font abort the
// editor; no real font is anywhere near it.
constexpr std::size_t kMinFontBytes = 100U;

/// Reads a whole font file into ImGui-owned memory; null when it cannot be
/// read, is too small to be a font, or does not fit the int size ImGui
/// takes.
void *read_font(const char *path, int *outBytes) noexcept {
  std::size_t bytes = 0U;
  void *data = ImFileLoadToMemory(path, "rb", &bytes);
  if (data == nullptr) {
    return nullptr;
  }
  if ((bytes <= kMinFontBytes) ||
      (bytes > static_cast<std::size_t>(std::numeric_limits<int>::max()))) {
    IM_FREE(data);
    return nullptr;
  }
  *outBytes = static_cast<int>(bytes);
  return data;
}

/// A font file's bytes, whose tables hold big-endian numbers.
struct FontBytes final {
  const unsigned char *data = nullptr;
  std::size_t size = 0U;

  /// The number in the `width` bytes at `at`; 0 past the end.
  std::uint32_t number(std::size_t at, std::size_t width) const noexcept {
    if ((at > size) || (width > (size - at))) {
      return 0U;
    }
    std::uint32_t value = 0U;
    for (std::size_t i = 0U; i < width; ++i) {
      value = (value << 8U) | data[at + i];
    }
    return value;
  }

  /// Where the table named `tag` starts in the first face; 0 for none.
  std::size_t table(std::uint32_t tag) const noexcept {
    constexpr std::uint32_t kCollection = 0x74746366U; // "ttcf"
    const std::size_t face =
        (number(0U, 4U) == kCollection) ? number(12U, 4U) : 0U;
    const std::size_t count = number(face + 4U, 2U);
    for (std::size_t i = 0U; i < count; ++i) {
      const std::size_t record = face + 12U + (i * 16U);
      if (number(record, 4U) == tag) {
        return number(record + 8U, 4U);
      }
    }
    return 0U;
  }
};

/// A face's measures as ratios of each other: ImGui sizes a face by its
/// line, its ascent less its descent, while its characters are drawn to its
/// em. Both 0 when the file does not say.
struct FaceMeasures final {
  /// The line, in ems.
  float lineInEms = 0.0F;
  /// The part of the line above the baseline, in lines.
  float ascentInLines = 0.0F;
};

FaceMeasures face_measures(const FontBytes &font) noexcept {
  constexpr std::uint32_t kHead = 0x68656164U; // "head"
  constexpr std::uint32_t kHhea = 0x68686561U; // "hhea"
  const std::size_t head = font.table(kHead);
  const std::size_t hhea = font.table(kHhea);
  const std::uint32_t em = (head != 0U) ? font.number(head + 18U, 2U) : 0U;
  if ((em == 0U) || (hhea == 0U)) {
    return {};
  }
  const auto ascent = static_cast<std::int16_t>(font.number(hhea + 4U, 2U));
  const auto descent = static_cast<std::int16_t>(font.number(hhea + 6U, 2U));
  const float line = static_cast<float>(ascent) - static_cast<float>(descent);
  if (line <= 0.0F) {
    return {};
  }
  return {line / static_cast<float>(em), static_cast<float>(ascent) / line};
}

/// Prepares a face at one size as ImGui's own loader does, then puts its
/// baseline on the pixel nearest its place in the line. ImGui takes the
/// next pixel down, which at some sizes, 15 among them, sets all text a
/// pixel low: off the middle of its button, and with the tails of its
/// letters below its line, where text cut to its line loses them.
bool init_face_at_size(ImFontAtlas *atlas, ImFontConfig *source,
                       ImFontBaked *baked, void *data) noexcept {
  const ImFontLoader *loader = ImFontAtlasGetFontLoaderForStbTruetype();
  if (!loader->FontBakedInit(atlas, source, baked, data)) {
    return false;
  }
  const FaceMeasures face =
      face_measures({static_cast<const unsigned char *>(source->FontData),
                     static_cast<std::size_t>(source->FontDataSize)});
  // A merged face is set on the baseline of the one it is merged into.
  if (!source->MergeMode && (face.ascentInLines > 0.0F)) {
    baked->Ascent = std::round(baked->Size * face.ascentInLines);
  }
  return true;
}

/// ImGui's font loader with that baseline, for the Latin faces.
const ImFontLoader *latin_font_loader() noexcept {
  static const ImFontLoader loader = []() noexcept {
    ImFontLoader own = *ImFontAtlasGetFontLoaderForStbTruetype();
    own.FontBakedInit = &init_face_at_size;
    return own;
  }();
  return &loader;
}

/// The font being built and the size it is asked for.
struct FontBuild final {
  ImFontAtlas *atlas = nullptr;
  /// Its line, in pixels.
  float sizePixels = 0.0F;
  /// Its em, in pixels, once its own face is in; 0 when that is not known.
  float emPixels = 0.0F;
};

/// Merges the font at `path` into the atlas's last font, at the size that
/// gives both the same em, as a browser sets the faces of one line: at the
/// same line height instead, a CJK face's characters, whose line is taller
/// for its em than Inter's, stand a sixth smaller than the text beside
/// them. The atlas owns the bytes from here on, whether or not ImGui
/// accepts them.
bool merge_font(const FontBuild &build, const char *path) noexcept {
  int bytes = 0;
  void *data = read_font(path, &bytes);
  if (data == nullptr) {
    return false;
  }
  const float line = face_measures({static_cast<const unsigned char *>(data),
                                    static_cast<std::size_t>(bytes)})
                         .lineInEms;
  const bool known = (line > 0.0F) && (build.emPixels > 0.0F);
  ImFontConfig config{};
  config.MergeMode = true;
  return build.atlas->AddFontFromMemoryTTF(
             data, bytes, known ? (build.emPixels * line) : build.sizePixels,
             &config) != nullptr;
}

/// Resolves a font shipped under the engine mount to its OS path; false
/// when the mount is absent or the path does not fit.
bool resolve_bundled_font(const char *virtualPath, char *outPath,
                          std::size_t capacity) noexcept {
  return core::vfs_resolve_os_path(virtualPath, outPath, capacity);
}

/// Adds the bundled Latin face at `virtualPath` as a new font and notes its
/// em in `build`; null when it is missing or ImGui refuses it.
ImFont *add_latin_font(FontBuild *build, const char *virtualPath) noexcept {
  // Read here and handed over as memory: ImGui's own path-based loader
  // asserts on an unreadable file in assert-enabled builds, which would
  // turn a missing asset into an abort instead of the fallback.
  int bytes = 0;
  char path[512] = {};
  void *data = resolve_bundled_font(virtualPath, path, sizeof(path))
                   ? read_font(path, &bytes)
                   : nullptr;
  build->emPixels = 0.0F;
  if (data == nullptr) {
    return nullptr;
  }
  const float line = face_measures({static_cast<const unsigned char *>(data),
                                    static_cast<std::size_t>(bytes)})
                         .lineInEms;
  build->emPixels = (line > 0.0F) ? (build->sizePixels / line) : 0.0F;
  ImFontConfig config{};
  config.FontLoader = latin_font_loader();
  return build->atlas->AddFontFromMemoryTTF(data, bytes, build->sizePixels,
                                            &config);
}

/// Merges the first CJK face that loads into the atlas's last font: the
/// author's, the bundled one, then the system's. Records which in
/// `result` and its OS path in `osPath`, so a second font can merge the
/// same face.
void merge_cjk_chain(const FontBuild &build, const char *cjkOverride,
                     EditorFontResult *result, char *osPath,
                     std::size_t osPathCapacity) noexcept {
  const auto chosen = [&](const char *shown, const char *path) noexcept {
    result->cjk = true;
    std::snprintf(result->cjkPath, sizeof(result->cjkPath), "%s", shown);
    std::snprintf(osPath, osPathCapacity, "%s", path);
  };
  const bool hasOverride = (cjkOverride != nullptr) && (cjkOverride[0] != '\0');
  if (hasOverride && merge_font(build, cjkOverride)) {
    chosen(cjkOverride, cjkOverride);
    return;
  }
  if (hasOverride) {
    char message[640] = {};
    std::snprintf(message, sizeof(message),
                  "editor.cjk_font could not be loaded; using the bundled "
                  "face: %s",
                  cjkOverride);
    core::log_message(core::LogLevel::Warning, "editor", message);
  }
  char bundledPath[512] = {};
  if (resolve_bundled_font(kBundledCjkFontPath, bundledPath,
                           sizeof(bundledPath)) &&
      merge_font(build, bundledPath)) {
    chosen(kBundledCjkFontPath, bundledPath);
    return;
  }
  for (const char *candidate : kCjkCandidates) {
    if (merge_font(build, candidate)) {
      chosen(candidate, candidate);
      return;
    }
  }
}

/// Logs which CJK face the editor uses, or that it has none.
void log_cjk_result(const EditorFontResult &result) noexcept {
  if (result.cjk) {
    char message[640] = {};
    std::snprintf(message, sizeof(message), "editor CJK font: %s",
                  result.cjkPath);
    core::log_message(core::LogLevel::Trace, "editor", message);
    return;
  }
  core::log_message(core::LogLevel::Warning, "editor",
                    "no CJK font found (the bundled face is missing too); "
                    "Chinese and Japanese text will draw as boxes. Choose a "
                    ".ttf/.ttc/.otf file that has them in Edit > "
                    "Preferences");
}

} // namespace

const char *const *editor_cjk_font_candidates(std::size_t *outCount) noexcept {
  if (outCount != nullptr) {
    *outCount = sizeof(kCjkCandidates) / sizeof(kCjkCandidates[0]);
  }
  return kCjkCandidates;
}

EditorFontResult load_editor_fonts(ImFontAtlas *atlas, float sizePixels,
                                   const char *cjkOverride) noexcept {
  EditorFontResult result{};
  g_titleFont = nullptr;
  if (atlas == nullptr) {
    return result;
  }
  FontBuild build{atlas, sizePixels};
  result.latin = add_latin_font(&build, kLatinFontPath) != nullptr;
  if (!result.latin) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "editor font missing; using ImGui default");
    // The merge needs a font to merge into, and at an explicit size: ImGui
    // refuses to merge a sized face into a font whose size was implied.
    ImFontConfig fallback{};
    fallback.SizePixels = sizePixels;
    atlas->AddFontDefault(&fallback);
  }
  char cjkOsPath[512] = {};
  merge_cjk_chain(build, cjkOverride, &result, cjkOsPath, sizeof(cjkOsPath));
  log_cjk_result(result);

  // The title face, with the same CJK face behind it, so a Chinese name
  // reads in a title as it does in a row.
  result.title = add_latin_font(&build, kTitleFontPath);
  if ((result.title != nullptr) && result.cjk) {
    static_cast<void>(merge_font(build, cjkOsPath));
  }
  g_titleFont = result.title;
  return result;
}

ImFont *editor_title_font() noexcept { return g_titleFont; }
} // namespace engine::editor
