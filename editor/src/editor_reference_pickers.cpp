// Implements the editor's searchable entity/asset reference-picker widgets
// declared in editor_reference_pickers.h.

#include "editor_reference_pickers.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "engine/content/asset_catalog.h"
#include "engine/core/string_util.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"

#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_facet_combos.h"
#include "editor_facet_properties.h"
#include "editor_session.h"
#include "editor_theme.h"

namespace engine::editor {

std::size_t filter_entities_by_name(const runtime::World &world,
                                    const char *query,
                                    EntityPickerResult *outResults,
                                    std::size_t maxResults,
                                    EntityPickerFilter filter) noexcept {
  if ((outResults == nullptr) || (maxResults == 0U)) {
    return 0U;
  }
  const char *effectiveQuery = (query != nullptr) ? query : "";
  std::size_t written = 0U;
  world.for_each_alive([&](runtime::Entity entity) noexcept {
    if (written >= maxResults) {
      return;
    }
    if ((filter.test != nullptr) &&
        !filter.test(world, entity, filter.context)) {
      return;
    }
    runtime::NameComponent name{};
    if (!world.get_name_component(entity, &name)) {
      return;
    }
    if (!core::contains_ignoring_case(name.name, effectiveQuery)) {
      return;
    }
    const runtime::PersistentId persistentId = world.persistent_id(entity);
    if (persistentId == runtime::kInvalidPersistentId) {
      return;
    }
    EntityPickerResult &result = outResults[written];
    result.persistentId = persistentId;
    std::snprintf(result.name, sizeof(result.name), "%s", name.name);
    ++written;
  });
  return written;
}

namespace {

/// What a reference field shows in its frame: the referenced thing's
/// symbol and short name, with its whole name on hover; "None" faint when
/// it is empty, or `emptyName` like any name when the empty value names
/// one; "Missing" in the danger tone when it no longer resolves.
struct ReferenceLook final {
  Symbol symbol = Symbol::File;
  const char *name = "";
  const char *full = "";
  const char *emptyName = nullptr;
  bool empty = false;
  bool missing = false;
};


/// Where the combo about to be drawn will put its frame.
ImRect reference_frame() noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  return ImRect(min, ImVec2(min.x + ImGui::CalcItemWidth(),
                            min.y + ImGui::GetFrameHeight()));
}

/// Draws `look` in the combo's `frame`, clear of its arrow, as the Facet
/// mockup's reference pills read: the symbol, then the name cut to fit.
void draw_reference_look(const ImRect &frame,
                         const ReferenceLook &look) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float pad = ImGui::GetStyle().FramePadding.x;
  const float glyph = ImGui::GetFontSize();
  const float y = frame.Min.y + ((frame.GetHeight() - glyph) * 0.5F);
  float x = frame.Min.x + pad;
  const bool named = !look.empty || (look.emptyName != nullptr);
  if (named) {
    draw_symbol(list, look.symbol, ImVec2(x, y), glyph,
                theme_color_u32(look.missing ? tokens.dangerText : tokens.icon));
    x += glyph + editor_px(6.0F);
  }
  const char *emptyText = named ? look.emptyName : "None";
  const char *text =
      look.empty ? emptyText : (look.missing ? "Missing" : look.name);
  const ThemeColor ink = !named ? tokens.textTertiary
                                : (look.missing ? tokens.dangerText : tokens.text);
  const float right = frame.Max.x - combo_chevron_room();
  const ImVec2 size = ImGui::CalcTextSize(text);
  ImGui::PushStyleColor(ImGuiCol_Text, theme_color_vec4(ink));
  ImGui::RenderTextEllipsis(list, ImVec2(x, y), ImVec2(right, y + size.y),
                            right, text, nullptr, &size);
  ImGui::PopStyleColor();
  ImGui::LogText("%s", text);
  if (named && (look.full[0] != '\0') &&
      ImGui::IsMouseHoveringRect(frame.Min, frame.Max) &&
      ImGui::IsWindowHovered()) {
    ImGui::SetTooltip("%s", look.full);
  }
}

/// The entity picker's popup: a search, None, then the named entities
/// that match it; true when one was chosen.
bool entity_choices(runtime::World &world, char *query, std::size_t querySize,
                    runtime::PersistentId *value,
                    EntityPickerFilter filter) noexcept {
  bool changed = false;
  if (ImGui::IsWindowAppearing()) {
    query[0] = '\0';
  }
  ImGui::SetNextItemWidth(-1.0F);
  ImGui::InputTextWithHint("##search", "Search...", query, querySize);

  if (ImGui::Selectable("<none>", *value == runtime::kInvalidPersistentId)) {
    *value = runtime::kInvalidPersistentId;
    changed = true;
  }

  constexpr std::size_t kMaxHits = 64U;
  EntityPickerResult hits[kMaxHits];
  const std::size_t hitCount =
      filter_entities_by_name(world, query, hits, kMaxHits, filter);
  for (std::size_t i = 0U; i < hitCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    const bool isSelected = (*value == hits[i].persistentId);
    if (ImGui::Selectable(hits[i].name, isSelected)) {
      *value = hits[i].persistentId;
      changed = true;
    }
    ImGui::PopID();
  }
  if (hitCount == kMaxHits) {
    ImGui::TextDisabled("More results than shown -- refine the search.");
  }
  return changed;
}

/// The asset picker's popup: a search, the empty choice (`emptyName`, or
/// "<none>"), then the assets of the type that match it; true when one was
/// chosen through `assign`.
template <typename Assign>
bool asset_choices(content::AssetTypeTag typeTag, char *query,
                   std::size_t querySize, std::uint64_t value,
                   const char *emptyName, Assign &assign) noexcept {
  bool changed = false;
  if (ImGui::IsWindowAppearing()) {
    query[0] = '\0';
  }
  ImGui::SetNextItemWidth(-1.0F);
  ImGui::InputTextWithHint("##search", "Search...", query, querySize);

  if (ImGui::Selectable((emptyName != nullptr) ? emptyName : "<none>",
                        value == 0ULL)) {
    assign(content::kInvalidAssetId);
    changed = true;
  }

  constexpr std::size_t kMaxHits = 64U;
  runtime::EditorAssetSearchResult hits[kMaxHits];
  std::size_t matchCount = 0U;
  const std::size_t hitCount = runtime::editor_query_assets(
      typeTag, query, hits, kMaxHits, &matchCount);
  for (std::size_t i = 0U; i < hitCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    const bool isSelected = (value == hits[i].assetId);
    if (ImGui::Selectable(hits[i].path, isSelected)) {
      assign(hits[i].assetId);
      changed = true;
    }
    ImGui::PopID();
  }
  if (matchCount > hitCount) {
    ImGui::TextDisabled("Showing %zu of %zu -- refine the search.", hitCount,
                        matchCount);
  }
  return changed;
}

} // namespace

bool entity_reference_is_live(const runtime::World &world,
                              runtime::PersistentId persistentId) noexcept {
  if (persistentId == runtime::kInvalidPersistentId) {
    return false;
  }
  return world.find_entity_by_persistent_id(persistentId) !=
        runtime::kInvalidEntity;
}

bool draw_entity_reference_picker(const char *label,
                                  runtime::PersistentId *value,
                                  EntityPickerFilter filter) noexcept {
  if ((label == nullptr) || (value == nullptr)) {
    return false;
  }
  runtime::World *const world = editor_session().world;
  if (world == nullptr) {
    return false;
  }

  bool changed = false;
  begin_property(label);

  const bool resolved = entity_reference_is_live(*world, *value);

  char previewText[runtime::NameComponent::kMaxNameLength + 1U] = "<none>";
  if (resolved) {
    const runtime::Entity resolvedEntity =
        world->find_entity_by_persistent_id(*value);
    runtime::NameComponent name{};
    if (world->get_name_component(resolvedEntity, &name)) {
      std::snprintf(previewText, sizeof(previewText), "%s", name.name);
    } else {
      std::snprintf(previewText, sizeof(previewText), "Entity %u",
                    static_cast<unsigned>(*value));
    }
  } else if (*value != runtime::kInvalidPersistentId) {
    std::snprintf(previewText, sizeof(previewText), "<missing>");
  }

  char *query = editor_session().pickers.entityQuery;
  constexpr std::size_t kQuerySize = sizeof(ReferencePickerState::entityQuery);
  ReferenceLook look{};
  look.symbol = Symbol::Entity;
  look.name = previewText;
  look.full = previewText;
  look.empty = *value == runtime::kInvalidPersistentId;
  look.missing = !look.empty && !resolved;
  const ImRect frame = reference_frame();
  if (begin_combo("##picker", nullptr)) {
    changed =
        entity_choices(*world, query, kQuerySize, value, filter) || changed;
    ImGui::EndCombo();
  }
  draw_reference_look(frame, look);

  if ((*value != runtime::kInvalidPersistentId) && !resolved) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Missing entity (id %u)",
                       static_cast<unsigned>(*value));
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
      *value = runtime::kInvalidPersistentId;
      changed = true;
    }
  }
  end_property();
  return changed;
}

bool draw_asset_reference_picker(const char *label,
                                 content::AssetTypeTag typeTag,
                                 std::uint64_t *value, core::AssetRef *outRef,
                                 const char *emptyName) noexcept {
  if ((label == nullptr) || (value == nullptr)) {
    return false;
  }
  // Every branch below that moves the id moves the identity with it.
  const auto assign = [value, outRef](std::uint64_t assetId) noexcept {
    *value = assetId;
    if (outRef != nullptr) {
      *outRef = runtime::editor_asset_ref(assetId);
    }
  };

  bool changed = false;
  begin_property(label);

  char displayPath[260] = {};
  const bool resolved =
      (*value != 0ULL) &&
      runtime::editor_asset_display_path(*value, displayPath,
                                         sizeof(displayPath));

  char *query = editor_session().pickers.assetQuery;
  constexpr std::size_t kQuerySize = sizeof(ReferencePickerState::assetQuery);
  ReferenceLook look{};
  look.symbol = asset_type_symbol(typeTag);
  look.name = path_leaf(displayPath);
  look.emptyName = emptyName;
  look.full = ((*value == 0ULL) && (emptyName != nullptr)) ? emptyName
                                                            : displayPath;
  look.empty = *value == 0ULL;
  look.missing = !look.empty && !resolved;
  const ImRect frame = reference_frame();
  if (begin_combo("##picker", nullptr)) {
    changed = asset_choices(typeTag, query, kQuerySize, *value, emptyName,
                            assign) ||
              changed;
    ImGui::EndCombo();
  }
  draw_reference_look(frame, look);

  if ((*value != 0ULL) && !resolved) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Missing asset (id 0x%016llx)",
                       static_cast<unsigned long long>(*value));
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
      assign(content::kInvalidAssetId);
      changed = true;
    }
  }
  end_property();
  return changed;
}

namespace {

/// The symbol of the files a path picker lists, by their extension.
Symbol extension_symbol(const char *extension) noexcept {
  if (extension == nullptr) {
    return Symbol::File;
  }
  struct Row final {
    const char *extension;
    Symbol symbol;
  };
  constexpr Row kRows[] = {
      {".lua", Symbol::Script},       {".animctrl", Symbol::State},
      {".navmesh", Symbol::Navmesh},  {".scene", Symbol::Scene},
      {".prefab", Symbol::Prefab},    {".mat", Symbol::Material},
  };
  for (const Row &row : kRows) {
    if (std::strcmp(extension, row.extension) == 0) {
      return row.symbol;
    }
  }
  return Symbol::File;
}

/// Hard bound on the path picker's directory walk (mirrors the asset
/// browser panel's kMaxAssetTreeDepth so both stay loop-free on the same
/// class of pathological filesystem layouts).
constexpr std::size_t kMaxPickerScanDepth = 32U;

/// Whether `filename` ends in `extension`; any name does when the
/// extension is null or empty.
bool has_extension(const std::string &filename,
                   const char *extension) noexcept {
  if ((extension == nullptr) || (extension[0] == '\0')) {
    return true;
  }
  const std::size_t extLen = std::strlen(extension);
  return (filename.size() >= extLen) &&
         (filename.compare(filename.size() - extLen, extLen, extension) == 0);
}

/// Collects up to maxResults VFS virtual paths ("<mount>/rel/...") under
/// the editor asset root ending in `extension`, filtered by a case-
/// insensitive substring `query`; returns the count written.
std::size_t scan_paths_by_extension(const std::filesystem::path &dir,
                                    std::size_t depth, const char *extension,
                                    const char *query,
                                    char outPaths[][196],
                                    std::size_t maxResults,
                                    std::size_t written) noexcept {
  if ((depth >= kMaxPickerScanDepth) || (written >= maxResults)) {
    return written;
  }
  std::error_code ec{};
  std::filesystem::directory_iterator it(dir, ec);
  if (ec) {
    return written;
  }
  for (const auto &entry : it) {
    if (written >= maxResults) {
      break;
    }
    // What the catalog hides is not content a reference can name; a
    // folder's parents were checked on the way down.
    if (content::is_hidden_content_path(
            entry.path().filename().generic_string().c_str())) {
      continue;
    }
    std::error_code entryEc{};
    if (entry.is_directory(entryEc) && !entryEc &&
        !entry.is_symlink(entryEc)) {
      written = scan_paths_by_extension(entry.path(), depth + 1U, extension,
                                        query, outPaths, maxResults, written);
      continue;
    }
    if (!entry.is_regular_file(entryEc) || entryEc) {
      continue;
    }
    if (!has_extension(entry.path().filename().string(), extension)) {
      continue;
    }
    std::error_code relEc{};
    const std::filesystem::path relative =
        std::filesystem::relative(entry.path(), editor_asset_root(), relEc);
    if (relEc || relative.empty()) {
      continue;
    }
    const std::string generic = relative.generic_string();
    if (!core::contains_ignoring_case(generic.c_str(), query)) {
      continue;
    }
    std::snprintf(outPaths[written], 196, "%s/%s",
                  engine::active_config().assetMount, generic.c_str());
    ++written;
  }
  return written;
}

/// Resolves a "<mount>/rel/..." virtual path to an OS path under the asset
/// root, or an empty path when it does not carry the expected mount prefix
/// (never true for anything this picker itself wrote, but a defensive
/// check against hand-edited/legacy component data).
std::filesystem::path resolve_virtual_path(const char *virtualPath) noexcept {
  const char *mount = engine::active_config().assetMount;
  const std::size_t mountLen = std::strlen(mount);
  const std::size_t pathLen = std::strlen(virtualPath);
  if ((pathLen <= mountLen + 1U) ||
      (std::strncmp(virtualPath, mount, mountLen) != 0) ||
      (virtualPath[mountLen] != '/')) {
    return {};
  }
  return std::filesystem::path(editor_asset_root()) /
        (virtualPath + mountLen + 1U);
}

/// The path picker's popup: a search, None, then the files with the
/// extension that match it; true when one was chosen.
bool path_choices(const char *extension, char *query, std::size_t querySize,
                  char *pathBuffer, std::size_t pathBufferSize) noexcept {
  bool changed = false;
  if (ImGui::IsWindowAppearing()) {
    query[0] = '\0';
  }
  ImGui::SetNextItemWidth(-1.0F);
  ImGui::InputTextWithHint("##search", "Search...", query, querySize);

  if (ImGui::Selectable("<none>", pathBuffer[0] == '\0')) {
    pathBuffer[0] = '\0';
    changed = true;
  }

  constexpr std::size_t kMaxHits = 64U;
  // Scratch for this frame's hits only; nothing reads it across frames.
  static char hits[kMaxHits][196];
  const std::size_t hitCount = scan_paths_by_extension(
      editor_asset_root(), 0U, extension, query, hits, kMaxHits, 0U);
  for (std::size_t i = 0U; i < hitCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    const bool isSelected = (std::strcmp(pathBuffer, hits[i]) == 0);
    if (ImGui::Selectable(hits[i], isSelected)) {
      std::snprintf(pathBuffer, pathBufferSize, "%s", hits[i]);
      changed = true;
    }
    ImGui::PopID();
  }
  if (hitCount == kMaxHits) {
    ImGui::TextDisabled("More results than shown -- refine the search.");
  }
  return changed;
}

} // namespace

const char *path_leaf(const char *path) noexcept {
  const char *slash = std::strrchr(path, '/');
  return (slash != nullptr) ? slash + 1 : path;
}

bool draw_path_choices(const char *extension, char *pathBuffer,
                       std::size_t pathBufferSize) noexcept {
  if ((extension == nullptr) || (pathBuffer == nullptr) ||
      (pathBufferSize == 0U)) {
    return false;
  }
  return path_choices(extension, editor_session().pickers.pathQuery,
                      sizeof(ReferencePickerState::pathQuery), pathBuffer,
                      pathBufferSize);
}

bool draw_path_reference_picker(const char *label, char *pathBuffer,
                                std::size_t pathBufferSize,
                                const char *extension) noexcept {
  if ((label == nullptr) || (pathBuffer == nullptr) ||
      (pathBufferSize == 0U)) {
    return false;
  }

  bool changed = false;
  begin_property(label);

  const bool hasPath = pathBuffer[0] != '\0';
  const std::filesystem::path resolvedOsPath =
      hasPath ? resolve_virtual_path(pathBuffer) : std::filesystem::path();
  const bool resolvesOnDisk =
      hasPath && !resolvedOsPath.empty() &&
      std::filesystem::exists(resolvedOsPath);


  char *query = editor_session().pickers.pathQuery;
  constexpr std::size_t kQuerySize = sizeof(ReferencePickerState::pathQuery);
  ReferenceLook look{};
  look.symbol = extension_symbol(extension);
  look.name = path_leaf(pathBuffer);
  look.full = pathBuffer;
  look.empty = !hasPath;
  look.missing = hasPath && !resolvesOnDisk;
  const ImRect frame = reference_frame();
  if (begin_combo("##picker", nullptr)) {
    changed = path_choices(extension, query, kQuerySize, pathBuffer, pathBufferSize) || changed;
    ImGui::EndCombo();
  }
  draw_reference_look(frame, look);

  if (hasPath && !resolvesOnDisk) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "Missing file: %s",
                       pathBuffer);
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
      pathBuffer[0] = '\0';
      changed = true;
    }
  }
  end_property();
  return changed;
}

} // namespace engine::editor
