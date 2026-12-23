// Implements the editor's searchable entity/asset reference-picker widgets
// declared in editor_reference_pickers.h.

#include "editor_reference_pickers.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cfloat>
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
#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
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
    char label[kEntityLabelSize] = {};
    entity_display_label(world, entity, label, sizeof(label));
    if (!core::contains_ignoring_case(label, effectiveQuery)) {
      return;
    }
    const runtime::PersistentId persistentId = world.persistent_id(entity);
    if (persistentId == runtime::kInvalidPersistentId) {
      return;
    }
    EntityPickerResult &result = outResults[written];
    result.persistentId = persistentId;
    std::snprintf(result.name, sizeof(result.name), "%s", label);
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
  static_cast<void>(draw_cut_text(text, nullptr, ImVec2(x, y),
                                  frame.Max.x - combo_chevron_room(),
                                  theme_color_vec4(ink)));
  if (named && (look.full[0] != '\0') &&
      ImGui::IsMouseHoveringRect(frame.Min, frame.Max) &&
      ImGui::IsWindowHovered()) {
    show_tooltip("%s", look.full);
  }
}

/// The top of a picker's list: its search, emptied and given the keyboard
/// each time the list opens, so typing filters at once. Escape closes the
/// list, which without this it only did the second time: the first took
/// the keyboard from the search.
void draw_search(char *query, std::size_t querySize) noexcept {
  if (ImGui::IsWindowAppearing()) {
    query[0] = '\0';
    ImGui::SetKeyboardFocusHere();
  }
  static_cast<void>(
      search_field("##search", "Search", query, querySize, -FLT_MIN));
  ImGui::Dummy(ImVec2(0.0F, editor_px(1.0F)));
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    ImGui::CloseCurrentPopup();
  }
}

/// The empty choice, `emptyName` or without one None, checked while
/// `empty`. True when it was chosen.
bool empty_row(const char *emptyName, bool empty) noexcept {
  return menu_item((emptyName != nullptr) ? emptyName : "None", nullptr, empty);
}

/// Whether Enter ended the search `query`. Enter on a row the arrow keys
/// reached is that row's: the search has lost the keyboard by then.
bool search_entered(const char *query) noexcept {
  return (query[0] != '\0') && ImGui::GetIO().WantTextInput &&
         (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
          ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
}

/// The list's `index`th match, checked while `chosen`. True when it was
/// clicked, and for the first match when Enter ended the search, as Add
/// Component's does. A menu's row, not a choice_item, which would take the
/// keyboard from the search as the list opens.
bool match_row(Symbol symbol, const char *name, std::size_t index, bool chosen,
               const char *query) noexcept {
  ImGui::PushID(static_cast<int>(index));
  const bool clicked = menu_item(symbol, name, nullptr, chosen);
  ImGui::PopID();
  const bool entered = (index == 0U) && search_entered(query);
  if (entered) {
    ImGui::CloseCurrentPopup();
  }
  return clicked || entered;
}

/// What stands under the matches: that nothing answers the search, that
/// there is no `what` to choose, or that more match than the `shown`
/// listed.
void draw_match_note(std::size_t shown, bool more, const char *query,
                     const char *what) noexcept {
  if ((shown == 0U) && (query[0] != '\0')) {
    ImGui::TextDisabled("No matches");
  } else if (shown == 0U) {
    ImGui::TextDisabled("No %s to choose yet", what);
  } else if (more) {
    ImGui::TextDisabled("The first %zu; search to narrow them", shown);
  }
}

/// Says under a value that it names something which is gone, `what`, over
/// a button that empties it; true on its click. It is drawn in one group
/// with the value, so that the row's help and menu stay the value's.
bool draw_missing_note(const char *what) noexcept {
  quiet_note(what, ThemeTone::Danger);
  return ImGui::Button("Clear");
}

/// The symbol of the entity `id` names, as its row in the Entities panel
/// shows it; the plain entity's for one that is gone.
Symbol reference_symbol(const runtime::World &world,
                        runtime::PersistentId id) noexcept {
  return entity_type_symbol(
      entity_type_facts(world, world.find_entity_by_persistent_id(id)));
}

/// The entity picker's list: a search, None, then the named entities that
/// match it; true when one was chosen.
bool entity_choices(runtime::World &world, char *query, std::size_t querySize,
                    runtime::PersistentId *value,
                    EntityPickerFilter filter) noexcept {
  bool changed = false;
  draw_search(query, querySize);
  if (empty_row(nullptr, *value == runtime::kInvalidPersistentId)) {
    *value = runtime::kInvalidPersistentId;
    changed = true;
  }

  constexpr std::size_t kMaxHits = 64U;
  EntityPickerResult hits[kMaxHits];
  const std::size_t hitCount =
      filter_entities_by_name(world, query, hits, kMaxHits, filter);
  for (std::size_t i = 0U; i < hitCount; ++i) {
    if (match_row(reference_symbol(world, hits[i].persistentId), hits[i].name,
                  i, *value == hits[i].persistentId, query)) {
      *value = hits[i].persistentId;
      changed = true;
    }
  }
  draw_match_note(hitCount, hitCount == kMaxHits, query, "entity");
  return changed;
}

/// The asset picker's list: a search, the empty choice (`emptyName`, or
/// None), then the assets of the type that match it; true when one was
/// chosen through `assign`.
template <typename Assign>
bool asset_choices(content::AssetTypeTag typeTag, char *query,
                   std::size_t querySize, std::uint64_t value,
                   const char *emptyName, Assign &assign) noexcept {
  bool changed = false;
  draw_search(query, querySize);
  if (empty_row(emptyName, value == 0ULL)) {
    assign(content::kInvalidAssetId);
    changed = true;
  }

  constexpr std::size_t kMaxHits = 64U;
  runtime::EditorAssetSearchResult hits[kMaxHits];
  std::size_t matchCount = 0U;
  const std::size_t hitCount = runtime::editor_query_assets(
      typeTag, query, hits, kMaxHits, &matchCount);
  const Symbol symbol = asset_type_symbol(typeTag);
  for (std::size_t i = 0U; i < hitCount; ++i) {
    if (match_row(symbol, hits[i].path, i, value == hits[i].assetId, query)) {
      assign(hits[i].assetId);
      changed = true;
    }
  }
  draw_match_note(hitCount, matchCount > hitCount, query,
                  content::asset_type_label(typeTag));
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

  char previewText[kEntityLabelSize] = {};
  if (resolved) {
    entity_display_label(*world, world->find_entity_by_persistent_id(*value),
                         previewText, sizeof(previewText));
  }

  char *query = editor_session().pickers.entityQuery;
  constexpr std::size_t kQuerySize = sizeof(ReferencePickerState::entityQuery);
  ReferenceLook look{};
  look.symbol = reference_symbol(*world, *value);
  look.name = previewText;
  look.full = previewText;
  look.empty = *value == runtime::kInvalidPersistentId;
  look.missing = !look.empty && !resolved;
  cap_value_width(kChoiceWidth);
  const ImRect frame = reference_frame();
  ImGui::BeginGroup();
  if (begin_combo("##picker", nullptr, ImGuiComboFlags_HeightLarge)) {
    changed =
        entity_choices(*world, query, kQuerySize, value, filter) || changed;
    ImGui::EndCombo();
  }
  draw_reference_look(frame, look);
  if (look.missing && !changed) {
    char what[64] = {};
    std::snprintf(what, sizeof(what), "Missing entity (id %u)",
                  static_cast<unsigned>(*value));
    if (draw_missing_note(what)) {
      *value = runtime::kInvalidPersistentId;
      changed = true;
    }
  }
  ImGui::EndGroup();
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
  cap_value_width(kChoiceWidth);
  const ImRect frame = reference_frame();
  ImGui::BeginGroup();
  if (begin_combo("##picker", nullptr, ImGuiComboFlags_HeightLarge)) {
    changed = asset_choices(typeTag, query, kQuerySize, *value, emptyName,
                            assign) ||
              changed;
    ImGui::EndCombo();
  }
  draw_reference_look(frame, look);
  if (look.missing && !changed) {
    char what[64] = {};
    std::snprintf(what, sizeof(what), "Missing asset (id 0x%016llx)",
                  static_cast<unsigned long long>(*value));
    if (draw_missing_note(what)) {
      assign(content::kInvalidAssetId);
      changed = true;
    }
  }
  ImGui::EndGroup();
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

/// The rows of a path picker's list: the files with the extension that
/// match `query`; true when one was chosen.
bool path_rows(const char *extension, const char *query, char *pathBuffer,
               std::size_t pathBufferSize) noexcept {
  bool changed = false;
  constexpr std::size_t kMaxHits = 64U;
  // Scratch for this frame's hits only; nothing reads it across frames.
  static char hits[kMaxHits][196];
  const std::size_t hitCount = scan_paths_by_extension(
      editor_asset_root(), 0U, extension, query, hits, kMaxHits, 0U);
  const Symbol symbol = extension_symbol(extension);
  for (std::size_t i = 0U; i < hitCount; ++i) {
    if (match_row(symbol, hits[i], i, std::strcmp(pathBuffer, hits[i]) == 0,
                  query)) {
      std::snprintf(pathBuffer, pathBufferSize, "%s", hits[i]);
      changed = true;
    }
  }
  char what[48] = {};
  std::snprintf(what, sizeof(what), "%s file", extension);
  draw_match_note(hitCount, hitCount == kMaxHits, query, what);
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
  char *const query = editor_session().pickers.pathQuery;
  draw_search(query, sizeof(ReferencePickerState::pathQuery));
  return path_rows(extension, query, pathBuffer, pathBufferSize);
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
  cap_value_width(kChoiceWidth);
  const ImRect frame = reference_frame();
  ImGui::BeginGroup();
  if (begin_combo("##picker", nullptr, ImGuiComboFlags_HeightLarge)) {
    draw_search(query, kQuerySize);
    if (empty_row(nullptr, !hasPath)) {
      pathBuffer[0] = '\0';
      changed = true;
    }
    changed =
        path_rows(extension, query, pathBuffer, pathBufferSize) || changed;
    ImGui::EndCombo();
  }
  draw_reference_look(frame, look);
  if (look.missing && !changed) {
    char what[256] = {};
    std::snprintf(what, sizeof(what), "Missing file: %s", pathBuffer);
    if (draw_missing_note(what)) {
      pathBuffer[0] = '\0';
      changed = true;
    }
  }
  ImGui::EndGroup();
  end_property();
  return changed;
}

} // namespace engine::editor
