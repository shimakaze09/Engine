// Implements the editor font chain declared in editor_fonts.h.

#include "editor_fonts.h"

#include "engine/core/logging.h"
#include "engine/core/vfs.h"

#include <imgui.h>
#include <imgui_internal.h>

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

/// Merges the font at `path` into the atlas's last font. The atlas owns
/// the bytes from here on, whether or not ImGui accepts them.
bool merge_font(ImFontAtlas *atlas, const char *path,
                float sizePixels) noexcept {
  int bytes = 0;
  void *data = read_font(path, &bytes);
  if (data == nullptr) {
    return false;
  }
  ImFontConfig config{};
  config.MergeMode = true;
  return atlas->AddFontFromMemoryTTF(data, bytes, sizePixels, &config) !=
         nullptr;
}

/// Resolves a font shipped under the engine mount to its OS path; false
/// when the mount is absent or the path does not fit.
bool resolve_bundled_font(const char *virtualPath, char *outPath,
                          std::size_t capacity) noexcept {
  return core::vfs_resolve_os_path(virtualPath, outPath, capacity);
}

/// Adds the bundled Latin face at `virtualPath` as a new font; null when
/// it is missing or ImGui refuses it.
ImFont *add_latin_font(ImFontAtlas *atlas, const char *virtualPath,
                       float sizePixels) noexcept {
  // Read here and handed over as memory: ImGui's own path-based loader
  // asserts on an unreadable file in assert-enabled builds, which would
  // turn a missing asset into an abort instead of the fallback.
  int bytes = 0;
  char path[512] = {};
  void *data = resolve_bundled_font(virtualPath, path, sizeof(path))
                   ? read_font(path, &bytes)
                   : nullptr;
  return (data != nullptr)
             ? atlas->AddFontFromMemoryTTF(data, bytes, sizePixels)
             : nullptr;
}

/// Merges the first CJK face that loads into the atlas's last font: the
/// author's, the bundled one, then the system's. Records which in
/// `result` and its OS path in `osPath`, so a second font can merge the
/// same face.
void merge_cjk_chain(ImFontAtlas *atlas, float sizePixels,
                     const char *cjkOverride, EditorFontResult *result,
                     char *osPath, std::size_t osPathCapacity) noexcept {
  const auto chosen = [&](const char *shown, const char *path) noexcept {
    result->cjk = true;
    std::snprintf(result->cjkPath, sizeof(result->cjkPath), "%s", shown);
    std::snprintf(osPath, osPathCapacity, "%s", path);
  };
  const bool hasOverride = (cjkOverride != nullptr) && (cjkOverride[0] != '\0');
  if (hasOverride && merge_font(atlas, cjkOverride, sizePixels)) {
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
      merge_font(atlas, bundledPath, sizePixels)) {
    chosen(kBundledCjkFontPath, bundledPath);
    return;
  }
  for (const char *candidate : kCjkCandidates) {
    if (merge_font(atlas, candidate, sizePixels)) {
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
  result.latin = add_latin_font(atlas, kLatinFontPath, sizePixels) != nullptr;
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
  merge_cjk_chain(atlas, sizePixels, cjkOverride, &result, cjkOsPath,
                  sizeof(cjkOsPath));
  log_cjk_result(result);

  // The title face, with the same CJK face behind it, so a Chinese name
  // reads in a title as it does in a row.
  result.title = add_latin_font(atlas, kTitleFontPath, sizePixels);
  if ((result.title != nullptr) && result.cjk) {
    static_cast<void>(merge_font(atlas, cjkOsPath, sizePixels));
  }
  g_titleFont = result.title;
  return result;
}

ImFont *editor_title_font() noexcept { return g_titleFont; }
} // namespace engine::editor
