// Implements the private editor session state and session lifecycle
// (play snapshot/start/pause/stop, thumbnail cache, editability checks).
// Split out of editor.cpp (REVIEW_FINDINGS A3).

#include "editor_session.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "engine/core/atomic_file.h"
#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/file_read.h"
#include "engine/core/hash.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/mem_tracker.h"
#include "engine/core/platform.h"
#include "engine/core/profiler.h"
#include "engine/core/project_data.h"
#include "engine/core/reflect.h"
#include "engine/core/string_util.h"
#include "engine/editor/editor_camera.h"
#include "engine/engine.h"
#include "engine/math/transform.h"
#include "engine/math/vec2.h"
#include "engine/math/vec4.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include "ImGuizmo.h"

#include "editor_console_capture.h"
#include "engine/content/asset_type_table.h"
#include "engine/editor/command_history.h"

#include <stb_image.h>

namespace engine::editor {

namespace {

/// Process-wide editor session storage behind editor_session().
EditorSession g_session{};

} // namespace

/// Returns the process-wide editor session state.
EditorSession &editor_session() noexcept { return g_session; }

/// Returns the configured editor scene path.
const char *editor_scene_path() noexcept {
  const char *path = active_config().editorScenePath;
  return (path != nullptr) ? path : "";
}

/// Returns the configured editor asset browser root.
const char *editor_asset_root() noexcept {
  const char *path = active_config().editorAssetRoot;
  return (path != nullptr) ? path : "";
}

/// Loads the requested resource for thumbnail texture.
renderer::TextureDesc thumbnail_texture_desc(int width, int height,
                                             const void *pixels) noexcept {
  renderer::TextureDesc desc{};
  desc.kind = renderer::TextureKind::Tex2D;
  desc.format = renderer::TextureFormat::RGBA8;
  desc.width = width;
  desc.height = height;
  desc.mipLevels = 1;
  desc.filter = renderer::TextureFilter::Linear;
  desc.wrap = renderer::TextureWrap::ClampEdge;
  desc.pixels = pixels;
  return desc;
}

namespace {

constexpr const char *kThumbnailBudgetCvar = "editor.thumbnail_cache_kb";
constexpr int kDefaultThumbnailBudgetKb = 64 * 1024;
bool g_thumbnailCacheFullWarned = false;

/// The cache's texture-byte budget.
std::size_t thumbnail_budget_bytes() noexcept {
  const int kilobytes =
      core::cvar_get_int(kThumbnailBudgetCvar, kDefaultThumbnailBudgetKb);
  return static_cast<std::size_t>((kilobytes > 0) ? kilobytes : 1) * 1024U;
}

/// Bytes a thumbnail texture of this size holds (RGBA8, one level).
std::size_t thumbnail_bytes(int width, int height) noexcept {
  return static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
         4U;
}

/// Evicts least-recently drawn thumbnails, never one drawn this frame,
/// until a new entry of `bytes` fits in a free slot and the budget.
bool make_thumbnail_room(std::size_t bytes) noexcept {
  EditorSession &session = editor_session();
  const std::size_t budget = thumbnail_budget_bytes();
  while ((session.thumbnailCount >= kMaxThumbnails) ||
         ((session.thumbnailBytes + bytes > budget) &&
          (session.thumbnailBytes > 0U))) {
    std::size_t oldest = session.thumbnailCount;
    for (std::size_t i = 0U; i < session.thumbnailCount; ++i) {
      const ThumbnailEntry &entry = session.thumbnailCache[i];
      if ((entry.lastUsedFrame < session.thumbnailFrame) &&
          ((oldest == session.thumbnailCount) ||
           (entry.lastUsedFrame <
            session.thumbnailCache[oldest].lastUsedFrame))) {
        oldest = i;
      }
    }
    if (oldest == session.thumbnailCount) {
      if (!g_thumbnailCacheFullWarned) {
        g_thumbnailCacheFullWarned = true;
        core::log_message(core::LogLevel::Warning, "editor",
                          "every cached thumbnail is on screen and the cache "
                          "is full; raise editor.thumbnail_cache_kb to show "
                          "more at once");
      }
      return false;
    }
    ThumbnailEntry &victim = session.thumbnailCache[oldest];
    const renderer::RenderDevice *device = renderer::render_device();
    if ((victim.texture != renderer::kInvalidDeviceTexture) &&
        (device != nullptr) && (device->destroy_texture != nullptr)) {
      device->destroy_texture(victim.texture);
    }
    session.thumbnailBytes -= thumbnail_bytes(victim.width, victim.height);
    victim = session.thumbnailCache[session.thumbnailCount - 1U];
    session.thumbnailCache[session.thumbnailCount - 1U] = ThumbnailEntry{};
    --session.thumbnailCount;
  }
  return true;
}

} // namespace

void register_thumbnail_cache_cvars() noexcept {
  static_cast<void>(core::cvar_register_int(
      kThumbnailBudgetCvar, kDefaultThumbnailBudgetKb,
      "Texture memory the content browser's thumbnails may hold (KB); the "
      "least recently drawn are released first"));
}

void advance_thumbnail_frame() noexcept { ++editor_session().thumbnailFrame; }

renderer::DeviceTextureHandle
load_thumbnail_texture(const char *assetPath) noexcept {
  if (assetPath == nullptr) {
    return renderer::kInvalidDeviceTexture;
  }

  EditorSession &session = editor_session();
  for (std::size_t i = 0U; i < session.thumbnailCount; ++i) {
    ThumbnailEntry &cached = session.thumbnailCache[i];
    if (std::strcmp(cached.path, assetPath) == 0) {
      cached.lastUsedFrame = session.thumbnailFrame;
      return cached.texture;
    }
  }
  // A thumbnail that cannot be produced is remembered as such, so a
  // missing or corrupt file is not opened and decoded again every frame
  // the row is visible; clear_thumbnail_cache forgets it.
  const auto remember_missing = [assetPath]() noexcept {
    if (!make_thumbnail_room(0U)) {
      return renderer::kInvalidDeviceTexture;
    }
    EditorSession &owner = editor_session();
    auto &entry = owner.thumbnailCache[owner.thumbnailCount];
    std::snprintf(entry.path, sizeof(entry.path), "%s", assetPath);
    entry.texture = renderer::kInvalidDeviceTexture;
    entry.width = 0;
    entry.height = 0;
    entry.lastUsedFrame = owner.thumbnailFrame;
    ++owner.thumbnailCount;
    return renderer::kInvalidDeviceTexture;
  };

  std::string assetStr(assetPath);
  std::size_t lastSlash = assetStr.find_last_of("/\\");
  std::string thumbPath;
  if (lastSlash != std::string::npos) {
    thumbPath = assetStr.substr(0, lastSlash) + "/.thumbnails/" +
                assetStr.substr(lastSlash + 1U) + ".png";
  } else {
    thumbPath = ".thumbnails/" + assetStr + ".png";
  }

  // Load file into memory (stbi_load not available: renderer uses
  // STBI_NO_STDIO).
  FILE *fp = nullptr;
#ifdef _WIN32
  if (fopen_s(&fp, thumbPath.c_str(), "rb") != 0) {
    fp = nullptr;
  }
#else
  fp = std::fopen(thumbPath.c_str(), "rb");
#endif
  if (fp == nullptr) {
    return remember_missing();
  }
  std::fseek(fp, 0, SEEK_END);
  const long fileLen = std::ftell(fp);
  std::fseek(fp, 0, SEEK_SET);
  if ((fileLen <= 0) ||
      (static_cast<unsigned long>(fileLen) >
       static_cast<unsigned long>(std::numeric_limits<int>::max()))) {
    std::fclose(fp);
    return remember_missing();
  }
  std::vector<unsigned char> fileData(static_cast<std::size_t>(fileLen));
  const std::size_t bytesRead =
      std::fread(fileData.data(), 1U, fileData.size(), fp);
  std::fclose(fp);
  if (bytesRead != fileData.size()) {
    return remember_missing();
  }

  int w = 0;
  int h = 0;
  int channels = 0;
  const int stbSize = static_cast<int>(fileData.size());
  unsigned char *pixels = stbi_load_from_memory(
      fileData.data(), stbSize, &w, &h, &channels, 4);
  if (pixels == nullptr) {
    return remember_missing();
  }

  // Routed through the renderer's RenderDevice instead of
  // calling glGenTextures/glTexImage2D directly: the graphics API stays
  // inside the renderer backend, and the editor only ever sees the opaque
  // device texture handle create_texture returns.
  if (!make_thumbnail_room(thumbnail_bytes(w, h))) {
    stbi_image_free(pixels);
    return renderer::kInvalidDeviceTexture;
  }
  renderer::DeviceTextureHandle tex{};
  const renderer::RenderDevice *device = renderer::render_device();
  if ((device != nullptr) && (device->create_texture != nullptr)) {
    tex = device->create_texture(thumbnail_texture_desc(w, h, pixels));
  }
  stbi_image_free(pixels);

  if (tex != renderer::kInvalidDeviceTexture) {
    auto &entry = session.thumbnailCache[session.thumbnailCount];
    std::snprintf(entry.path, sizeof(entry.path), "%s", assetPath);
    entry.texture = tex;
    entry.width = w;
    entry.height = h;
    entry.lastUsedFrame = session.thumbnailFrame;
    session.thumbnailBytes += thumbnail_bytes(w, h);
    ++session.thumbnailCount;
    return tex;
  }
  return remember_missing();
}

/// Releases cached thumbnail textures owned by the editor through the
/// renderer's RenderDevice.
void clear_thumbnail_cache() noexcept {
  const renderer::RenderDevice *device = renderer::render_device();
  for (std::size_t i = 0U; i < editor_session().thumbnailCount; ++i) {
    const renderer::DeviceTextureHandle tex =
        editor_session().thumbnailCache[i].texture;
    if ((tex != renderer::kInvalidDeviceTexture) && (device != nullptr) &&
        (device->destroy_texture != nullptr)) {
      device->destroy_texture(tex);
    }
    editor_session().thumbnailCache[i] = ThumbnailEntry{};
  }
  editor_session().thumbnailCount = 0U;
  editor_session().thumbnailBytes = 0U;
  g_thumbnailCacheFullWarned = false;
}

/// ImGui image id for a device texture (see editor_session.h contract).
std::uint64_t
imgui_texture_id(renderer::DeviceTextureHandle texture) noexcept {
  const renderer::RenderDevice *device = renderer::render_device();
  if ((device == nullptr) || (device->native_texture_id == nullptr)) {
    return 0U;
  }
  return device->native_texture_id(texture);
}

std::uint64_t asset_picture(const AssetIndexEntry &entry) noexcept {
  const AssetIndexEntry *pictured =
      entry.hasThumbnail ? &entry : asset_index_entry(entry.thumbnailPart);
  return (pictured != nullptr)
             ? imgui_texture_id(load_thumbnail_texture(pictured->osPath))
             : 0U;
}

namespace {

constexpr const char *kContentBrowserLogChannel = "editor.content_browser";
constexpr const char *kContentBrowserStateFileName =
    "editor_content_browser_state.json";
char g_contentBrowserDirectoryOverride[512] = {};

/// Resolves the content-browser state directory: the test override when
/// set, otherwise the open project's per-user data directory, so each
/// project keeps its own browser state, as Unity keeps the Project
/// window's in the project's UserSettings. False with no project open:
/// the hub has no browser state to keep.
bool resolve_content_browser_directory(char *out,
                                       std::size_t capacity) noexcept {
  if (g_contentBrowserDirectoryOverride[0] != '\0') {
    const int written =
        std::snprintf(out, capacity, "%s", g_contentBrowserDirectoryOverride);
    return (written > 0) && (static_cast<std::size_t>(written) < capacity);
  }
  return core::project_data_named() && core::project_data_dir(out, capacity);
}

/// The browser folder as a path below the project's asset root, "" for
/// the root itself or for a folder outside it, which is never stored.
void folder_below_asset_root(const char *folder, char *out,
                             std::size_t capacity) noexcept {
  out[0] = '\0';
  if ((folder == nullptr) || (folder[0] == '\0')) {
    return;
  }
  const std::filesystem::path relative =
      std::filesystem::path(folder).lexically_relative(
          std::filesystem::path(active_config().editorAssetRoot));
  const std::string text = relative.generic_string();
  if (relative.empty() || (text == ".") || (text.rfind("..", 0) == 0)) {
    return;
  }
  static_cast<void>(core::copy_string_strict(out, capacity, text.c_str()));
}

/// Resolves a stored folder, a path below the asset root, to the folder
/// the browser lists. True with "" for the root. False, leaving `out`
/// empty, for a path that leaves the root (absolute, or naming "." or
/// "..") or a folder that no longer exists.
bool folder_from_asset_root(const char *stored, char *out,
                            std::size_t capacity) noexcept {
  out[0] = '\0';
  if (stored[0] == '\0') {
    return true;
  }
  const std::filesystem::path relative(stored);
  if (relative.has_root_name() || relative.has_root_directory()) {
    return false;
  }
  for (const std::filesystem::path &part : relative) {
    if ((part == ".") || (part == "..")) {
      return false;
    }
  }
  const std::filesystem::path folder =
      std::filesystem::path(active_config().editorAssetRoot) / relative;
  std::error_code ec{};
  if (!std::filesystem::is_directory(folder, ec) || ec) {
    return false;
  }
  return core::copy_string_strict(out, capacity,
                                  folder.generic_string().c_str());
}

bool build_content_browser_state_path(char *out,
                                      std::size_t capacity) noexcept {
  char directory[900] = {};
  if (!resolve_content_browser_directory(directory, sizeof(directory))) {
    return false;
  }
  const int written = std::snprintf(out, capacity, "%s/%s", directory,
                                    kContentBrowserStateFileName);
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

/// Latched when a stored content-browser state file exists but could not be
/// read (or outgrew the read buffer). Persisting is refused while it is
/// set: the state file is editor-settings data under the authored-data
/// rule, and the alternative is that the defaults adopted moments later
/// are atomically committed over a file whose contents we failed to read.
/// A genuine ENOENT stays the ordinary fresh-profile case and keeps
/// persisting normally (the editor_layout latch pattern).
bool g_contentBrowserLoadFailed = false;

/// True once the refusal above has been logged, so a session that keeps
/// navigating logs the reason once rather than once per navigation.
bool g_contentBrowserRefusalLogged = false;

} // namespace

void content_browser_state_set_directory_override_for_tests(
    const char *directory) noexcept {
  std::snprintf(g_contentBrowserDirectoryOverride,
               sizeof(g_contentBrowserDirectoryOverride), "%s",
               (directory != nullptr) ? directory : "");
  // A new override points at a different stored state, so any latch from
  // the previous location is stale; the next load re-arms it if that
  // state is also unreadable.
  g_contentBrowserLoadFailed = false;
  g_contentBrowserRefusalLogged = false;
}

void content_browser_state_reset() noexcept {
  editor_session().contentBrowser = ContentBrowserState{};
  g_contentBrowserLoadFailed = false;
  g_contentBrowserRefusalLogged = false;
}

void content_browser_state_persist() noexcept {
  if (g_contentBrowserLoadFailed) {
    if (!g_contentBrowserRefusalLogged) {
      g_contentBrowserRefusalLogged = true;
      core::log_message(
          core::LogLevel::Warning, kContentBrowserLogChannel,
          "not saving content browser state: the stored one could not be "
          "read this session, and overwriting it would discard it");
    }
    return;
  }
  const ContentBrowserState &cb = editor_session().contentBrowser;

  char directory[900] = {};
  if (resolve_content_browser_directory(directory, sizeof(directory)) &&
      !core::create_directories_durably(directory)) {
    return;
  }

  char path[1024] = {};
  if (!build_content_browser_state_path(path, sizeof(path))) {
    return;
  }

  // Relative to the asset root, so a moved project keeps its folder and
  // no other project can be sent to it.
  char folder[kMaxAssetIndexPath] = {};
  folder_below_asset_root(cb.filter.folder, folder, sizeof(folder));
  core::JsonWriter writer{};
  writer.begin_object();
  writer.write_string("folder", folder);
  writer.write_uint("typeMask", cb.filter.typeMask);
  // How many type bits the mask was written with, so a later session with
  // more asset types shows the new ones instead of reading them as hidden.
  writer.write_uint("typeMaskKinds",
                    static_cast<std::uint32_t>(content::kAssetTypeCount));
  writer.end_object();
  if (writer.failed()) {
    core::log_message(core::LogLevel::Error, kContentBrowserLogChannel,
                      "failed to serialize content browser state");
    return;
  }

  if (!core::atomic_write_file(path, writer.result(), writer.result_size())) {
    core::log_message(core::LogLevel::Error, kContentBrowserLogChannel,
                      "failed to write content browser state");
  }
}

void content_browser_state_load_once() noexcept {
  ContentBrowserState &cb = editor_session().contentBrowser;
  if (cb.persistedStateLoaded) {
    return;
  }
  cb.persistedStateLoaded = true;

  char path[1024] = {};
  if (!build_content_browser_state_path(path, sizeof(path))) {
    return;
  }

  char buffer[2048] = {};
  std::size_t size = 0U;
  const core::FileReadResult result =
      core::read_whole_file(path, buffer, sizeof(buffer), &size);
  if (result != core::FileReadResult::Ok) {
    // Absent is the fresh-profile case: defaults, and persisting stays
    // enabled so a first session still stores its state. A fault is
    // latched instead — see g_contentBrowserLoadFailed.
    if (result != core::FileReadResult::Absent) {
      g_contentBrowserLoadFailed = true;
      core::log_message(
          core::LogLevel::Error, kContentBrowserLogChannel,
          "stored content browser state could not be read; using defaults "
          "and leaving the stored file untouched for this session");
    }
    return;
  }

  core::JsonParser parser{};
  if (!parser.parse(buffer, size)) {
    return;
  }
  const core::JsonValue *root = parser.root();
  if ((root == nullptr) || (root->type != core::JsonValue::Type::Object)) {
    return;
  }
  core::JsonReadTracker readTracker{};
  if (readTracker.reset_for(buffer, size)) {
    parser.set_read_tracker(&readTracker);
  }

  char stored[kMaxAssetIndexPath] = {};
  const core::JsonValue *folderValue = parser.get_object_field(*root, "folder");
  if ((folderValue != nullptr) &&
      parser.copy_string(*folderValue, stored, sizeof(stored))) {
    char folder[kMaxAssetIndexPath] = {};
    if (folder_from_asset_root(stored, folder, sizeof(folder))) {
      std::snprintf(cb.filter.folder, sizeof(cb.filter.folder), "%s", folder);
    } else {
      char message[kMaxAssetIndexPath + 96] = {};
      std::snprintf(message, sizeof(message),
                    "the stored folder '%s' is not in this project's assets; "
                    "starting at the root",
                    stored);
      core::log_message(core::LogLevel::Info, kContentBrowserLogChannel,
                        message);
    }
  }

  const core::JsonValue *maskValue =
      parser.get_object_field(*root, "typeMask");
  if (maskValue != nullptr) {
    std::uint32_t mask = kAssetKindMaskAll;
    if (parser.as_uint(*maskValue, &mask) && (mask != 0U)) {
      // Files written before the width was recorded carried the nine
      // original types; every type added since is visible until the
      // author hides it.
      constexpr std::uint32_t kLegacyTypeKinds = 9U;
      std::uint32_t knownKinds = kLegacyTypeKinds;
      const core::JsonValue *kindsValue =
          parser.get_object_field(*root, "typeMaskKinds");
      if (kindsValue != nullptr) {
        static_cast<void>(parser.as_uint(*kindsValue, &knownKinds));
      }
      const std::uint32_t knownBits =
          (knownKinds >= 32U) ? 0xFFFFFFFFU : ((1U << knownKinds) - 1U);
      cb.filter.typeMask =
          (mask | (kAssetKindMaskAll & ~knownBits)) & kAssetKindMaskAll;
    }
  }
  // The state is rewritten from what was read, so a key this build does
  // not read is named before the next save drops it.
  static_cast<void>(core::json_log_unread_members(
      *root, readTracker, kContentBrowserLogChannel, path,
      "the next change to the browser state drops it"));
}

bool content_browser_expanded(const ContentBrowserState &browser,
                              const char *osPath) noexcept {
  const std::uint64_t key = core::fnv1a_64(osPath);
  for (std::size_t i = 0U; i < browser.expandedCount; ++i) {
    if (browser.expanded[i] == key) {
      return true;
    }
  }
  return false;
}

void content_browser_toggle_expanded(ContentBrowserState &browser,
                                     const char *osPath) noexcept {
  const std::uint64_t key = core::fnv1a_64(osPath);
  for (std::size_t i = 0U; i < browser.expandedCount; ++i) {
    if (browser.expanded[i] == key) {
      for (std::size_t j = i + 1U; j < browser.expandedCount; ++j) {
        browser.expanded[j - 1U] = browser.expanded[j];
      }
      --browser.expandedCount;
      return;
    }
  }
  if (browser.expandedCount == browser.expanded.size()) {
    for (std::size_t j = 1U; j < browser.expandedCount; ++j) {
      browser.expanded[j - 1U] = browser.expanded[j];
    }
    --browser.expandedCount;
  }
  browser.expanded[browser.expandedCount++] = key;
}

void content_browser_navigate(const char *folder) noexcept {
  EditorSession &session = editor_session();
  ContentBrowserState &cb = session.contentBrowser;
  ContentBrowserNavHistory &hist = cb.navHistory;
  if (hist.count == 0U) {
    // The history starts where the browser is, which a restored session
    // may have put in a folder: seeded with the root instead, a step to
    // the root read as no step at all, and the Assets button did nothing.
    std::snprintf(hist.entries[0], kMaxAssetIndexPath, "%s", cb.filter.folder);
    hist.count = 1U;
    hist.position = 0U;
  }

  // An asset at the root names its folder by the root's own path.
  const bool toRoot = (folder == nullptr) ||
                      (std::strcmp(folder, asset_index_root_folder()) == 0);
  const char *target = toRoot ? "" : folder;
  // Compared with where the browser is, not with the history's step: the
  // folder can be set without a step (a restored session, a reset view),
  // and a step to it must still go there.
  if (std::strcmp(cb.filter.folder, target) == 0) {
    cb.filter.query[0] = '\0';
    return;
  }

  std::size_t newPosition = hist.position + 1U;
  if (newPosition >= ContentBrowserNavHistory::kMaxEntries) {
    // History is full: drop the oldest entry to make room for the new one.
    std::memmove(hist.entries[0], hist.entries[1],
                (ContentBrowserNavHistory::kMaxEntries - 1U) *
                    kMaxAssetIndexPath);
    newPosition = ContentBrowserNavHistory::kMaxEntries - 1U;
  }
  std::snprintf(hist.entries[newPosition], kMaxAssetIndexPath, "%s", target);
  hist.count = newPosition + 1U;
  hist.position = newPosition;

  std::snprintf(cb.filter.folder, sizeof(cb.filter.folder), "%s", target);
  cb.filter.query[0] = '\0';
  content_browser_state_persist();
}

void content_browser_reveal(const AssetIndexEntry &entry) noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  const AssetIndexEntry *source = asset_index_entry(entry.parent);
  if ((source != nullptr) &&
      !content_browser_expanded(browser, source->osPath)) {
    content_browser_toggle_expanded(browser, source->osPath);
  }
  if ((browser.filter.typeMask & asset_kind_bit(entry.kind)) == 0U) {
    browser.filter.typeMask |= asset_kind_bit(entry.kind);
    content_browser_state_persist();
  }
  content_browser_navigate(entry.folder);
  select_asset(entry.osPath);
}

bool content_browser_can_go_back() noexcept {
  return editor_session().contentBrowser.navHistory.position > 0U;
}

bool content_browser_can_go_forward() noexcept {
  const ContentBrowserNavHistory &hist =
      editor_session().contentBrowser.navHistory;
  return (hist.position + 1U) < hist.count;
}

void content_browser_go_back() noexcept {
  if (!content_browser_can_go_back()) {
    return;
  }
  ContentBrowserState &cb = editor_session().contentBrowser;
  --cb.navHistory.position;
  std::snprintf(cb.filter.folder, sizeof(cb.filter.folder), "%s",
               cb.navHistory.entries[cb.navHistory.position]);
  cb.filter.query[0] = '\0';
  content_browser_state_persist();
}

void content_browser_go_forward() noexcept {
  if (!content_browser_can_go_forward()) {
    return;
  }
  ContentBrowserState &cb = editor_session().contentBrowser;
  ++cb.navHistory.position;
  std::snprintf(cb.filter.folder, sizeof(cb.filter.folder), "%s",
               cb.navHistory.entries[cb.navHistory.position]);
  cb.filter.query[0] = '\0';
  content_browser_state_persist();
}

bool world_is_editable() noexcept {
  return world_can_load_scene() && !editor_session().worldRestoreFailed;
}

bool game_owns_keyboard() noexcept {
  const EditorSession &session = editor_session();
  return (session.playState != PlayState::Stopped) && session.gameViewFocused &&
         !ImGui::GetIO().WantTextInput;
}

// Everything world_is_editable requires except the restore latch: after a
// failed Stop restore the preserved world must still be replaceable (New,
// Open) and exportable (Save As), because that is the recovery path the
// Inspector advertises; gating those on the latch bricked the editor.
// A Stop the runtime has not finished still has the played World bound: a
// save then would write it over the scene, and an edit would be lost to
// the restore.
bool world_can_load_scene() noexcept {
  const EditorSession &session = editor_session();
  return (session.world != nullptr) &&
         (session.playState == PlayState::Stopped) &&
         !session.playStopPending &&
         (session.world->current_phase() == runtime::WorldPhase::Input);
}

/// Returns whether the default scene file is available on disk.
bool default_scene_file_exists() noexcept {
  std::error_code ec{};
  return std::filesystem::is_regular_file(editor_scene_path(), ec) && !ec;
}

bool capture_play_snapshot() noexcept {
  if (editor_session().world == nullptr) {
    return false;
  }
  // Serialized once into a buffer sized to the document: guessing a size
  // and retrying logged a capacity Error on the first Play of any scene
  // past a few hundred entities, and serialized the world again per try.
  std::unique_ptr<char[]> snapshot{};
  std::size_t snapshotSize = 0U;
  if (!runtime::save_scene(*editor_session().world, &snapshot, &snapshotSize)) {
    return false;
  }
  editor_session().playSnapshotBuffer = std::move(snapshot);
  editor_session().playSnapshotSize = snapshotSize;
  editor_session().hasPlaySnapshot = true;
  editor_session().playSnapshotWorld = editor_session().world;
  return true;
}

bool selection_epoch_valid() noexcept {
  const EditorSession &session = editor_session();
  return (session.world != nullptr) &&
         (session.selectionEpoch == session.world->content_epoch());
}

/// Rewrites the index map for members from `first` on, after an insert,
/// removal or compaction moved them.
static void reindex_selection_from(std::size_t first) noexcept {
  EditorSession &session = editor_session();
  for (std::size_t i = first; i < session.selectedEntityCount; ++i) {
    session.selectedSlotByIndex[session.selectedEntities[i].index] =
        static_cast<std::uint32_t>(i + 1U);
  }
}

/// Empties the selection, clearing only the index map entries it set.
static void reset_selection_members() noexcept {
  EditorSession &session = editor_session();
  for (std::size_t i = 0U; i < session.selectedEntityCount; ++i) {
    session.selectedSlotByIndex[session.selectedEntities[i].index] = 0U;
  }
  session.selectedEntityCount = 0U;
}

/// The member position holding exactly this handle, or the count when the
/// entity is not a member.
static std::size_t selection_position(runtime::Entity entity) noexcept {
  const EditorSession &session = editor_session();
  if (entity.index >= EditorSession::kMaxSelectedEntities) {
    return session.selectedEntityCount;
  }
  const std::uint32_t slot = session.selectedSlotByIndex[entity.index];
  if ((slot == 0U) || (slot > session.selectedEntityCount) ||
      (session.selectedEntities[slot - 1U] != entity)) {
    return session.selectedEntityCount;
  }
  return slot - 1U;
}

bool is_entity_selected(runtime::Entity entity) noexcept {
  if (!selection_epoch_valid()) {
    return false;
  }
  const EditorSession &session = editor_session();
  if (!session.world->is_alive(entity)) {
    return false;
  }
  return selection_position(entity) < session.selectedEntityCount;
}

void select_entity(runtime::Entity entity, bool additive) noexcept {
  EditorSession &session = editor_session();
  session.selectedAssetPath[0] = '\0';
  if (!selection_epoch_valid()) {
    clear_entity_selection();
  }
  if (session.world != nullptr) {
    session.selectionEpoch = session.world->content_epoch();
  }
  if (!additive) {
    reset_selection_members();
  }
  if (additive && is_entity_selected(entity)) {
    // Order-preserving removal: the primary is the last pick, so the
    // members after the removed one keep their order and shift down.
    const std::size_t removed = selection_position(entity);
    session.selectedSlotByIndex[entity.index] = 0U;
    for (std::size_t i = removed + 1U; i < session.selectedEntityCount; ++i) {
      session.selectedEntities[i - 1U] = session.selectedEntities[i];
    }
    --session.selectedEntityCount;
    reindex_selection_from(removed);
    const std::size_t count = session.selectedEntityCount;
    session.selectedEntity = (count > 0U) ? session.selectedEntities[count - 1U]
                                          : runtime::kInvalidEntity;
    return;
  }
  if (entity.index >= EditorSession::kMaxSelectedEntities) {
    return;
  }
  // The primary selection must always be a member of the retained set —
  // the Inspector edits the set while the gizmo drives the primary, so a
  // primary outside the set would let the two panels act on different
  // entities. At capacity the pick is therefore refused whole (set and
  // primary both unchanged) and the limit is surfaced to the console.
  if (session.selectedEntityCount >= EditorSession::kMaxSelectedEntities) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "selection is at capacity; entity not added");
    return;
  }
  session.selectedEntities[session.selectedEntityCount++] = entity;
  session.selectedSlotByIndex[entity.index] =
      static_cast<std::uint32_t>(session.selectedEntityCount);
  session.selectedEntity = entity;
}

void clear_entity_selection() noexcept {
  reset_selection_members();
  editor_session().selectedEntity = runtime::kInvalidEntity;
}

void select_asset(const char *osPath) noexcept {
  EditorSession &session = editor_session();
  const char *path = (osPath != nullptr) ? osPath : "";
  if (std::strlen(path) >= sizeof(session.selectedAssetPath)) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "asset path too long to select; selection unchanged");
    return;
  }
  std::memcpy(session.selectedAssetPath, path, std::strlen(path) + 1U);
  if (path[0] != '\0') {
    clear_entity_selection();
  }
}

runtime::Entity selected_entity() noexcept {
  EditorSession &session = editor_session();
  if (!selection_epoch_valid()) {
    clear_entity_selection();
    return runtime::kInvalidEntity;
  }
  if (session.selectedEntity == runtime::kInvalidEntity) {
    return runtime::kInvalidEntity;
  }
  if (!session.world->is_alive(session.selectedEntity)) {
    prune_entity_selection();
    return runtime::kInvalidEntity;
  }
  return session.selectedEntity;
}

void prune_entity_selection() noexcept {
  EditorSession &session = editor_session();
  if (!selection_epoch_valid()) {
    clear_entity_selection();
    return;
  }
  std::size_t write = 0U;
  for (std::size_t i = 0U; i < session.selectedEntityCount; ++i) {
    const runtime::Entity member = session.selectedEntities[i];
    if (session.world->is_alive(member)) {
      session.selectedEntities[write++] = member;
    } else {
      session.selectedSlotByIndex[member.index] = 0U;
    }
  }
  session.selectedEntityCount = write;
  reindex_selection_from(0U);
  if ((session.selectedEntity != runtime::kInvalidEntity) &&
      !session.world->is_alive(session.selectedEntity)) {
    session.selectedEntity = (write > 0U) ? session.selectedEntities[write - 1U]
                                          : runtime::kInvalidEntity;
  }
}

void use_authoring_ids(runtime::World *world) noexcept {
  if (world == nullptr) {
    return;
  }
  runtime::PersistentIdPolicy policy = world->persistent_id_policy();
  policy.source = runtime::PersistentIdSource::Scattered;
  if (!core::platform_random_bytes(&policy.streamState,
                                   sizeof(policy.streamState))) {
    // No OS entropy: the clock still separates two authors' machines far
    // better than the next small integer would.
    policy.streamState = core::platform_ticks_ns();
  }
  world->set_persistent_id_policy(policy);
}

} // namespace engine::editor
