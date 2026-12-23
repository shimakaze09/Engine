// Implements the editor content browser panel: cached-index folder/search
// views, type filters, typed Open dispatch, drag-spawn, and the
// right-click menus with their Create name prompt. A selected asset is
// shown in the Inspector (editor_panels_asset_details).

#include "editor_panels_assets.h"

#include "editor_asset_create.h"
#include "editor_asset_index.h"
#include "editor_asset_labels.h"
#include "editor_asset_move.h"
#include "editor_asset_place.h"
#include "editor_asset_refresh.h"
#include "editor_asset_usages.h"
#include "editor_commands.h"
#include "editor_dialog.h"
#include "editor_entity_symbol.h"
#include "editor_facet_menus.h"
#include "editor_file_manager.h"
#include "editor_import_contents.h"
#include "editor_panel_windows.h"
#include "editor_session.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <vector>

#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_import_settings.h"
#include "editor_symbols.h"
#include "engine/content/asset_import_settings.h"
#include "engine/content/asset_metadata.h"
#include "engine/core/atomic_file.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/world.h"

#include <stb_image.h>

namespace engine::editor {

namespace {

/// Every filterable asset type in table order, which is also the bit
/// order of the persisted type mask.
constexpr content::AssetTypeTag kFilterKinds[] = {
#define ENGINE_ASSET_FILTER_KIND(Tag, label, policy, action, sources, cooked) \
  content::AssetTypeTag::Tag,
    ENGINE_ASSET_TYPE_TABLE(ENGINE_ASSET_FILTER_KIND)
#undef ENGINE_ASSET_FILTER_KIND
};
static_assert(std::size(kFilterKinds) == content::kAssetTypeCount,
              "one filter checkbox per asset type");

/// Searches the indexed documents for references to `target`, by the
/// persistent reference the catalog holds for it (what scenes, prefabs and
/// materials write) and by its path (what scripts and controllers use).
void run_find_usages(const AssetIndexEntry &target) noexcept {
  request_find_usages(
      target, runtime::editor_asset_ref(
                  runtime::editor_asset_id_for_path(target.virtualPath)));
}

/// The name prompt a Create menu item opens, as Godot's FileSystem dock
/// asks for a new folder's, scene's or script's name before writing it.
struct NewAssetPrompt final {
  bool openRequested = false;
  NewAssetKind kind = NewAssetKind::Folder;
  /// Where it goes, "" for the asset root, and what the prompt asks for,
  /// which names that folder by its path in the project.
  char folder[kMaxAssetIndexPath] = {};
  char question[kMaxAssetIndexPath + 16U] = {};
  char name[kMaxNewAssetName + 1U] = {};
  /// Why the last Create was refused, shown until the name changes.
  char error[320] = {};
  /// Gives the name field the keyboard: when the prompt opens, and after a
  /// refusal, since Enter ends the field's editing.
  bool focusName = false;
};

NewAssetPrompt g_newAsset{};

constexpr const char *kNewAssetPopup = "Create Asset";

Symbol new_asset_symbol(NewAssetKind kind) noexcept {
  return (kind == NewAssetKind::Folder)
             ? Symbol::Folder
             : asset_type_symbol(new_asset_type(kind));
}

/// Asks for a name for a new asset of `kind` in `folder`, "" for the
/// asset root.
void open_new_asset_prompt(NewAssetKind kind, const char *folder) noexcept {
  g_newAsset.openRequested = true;
  g_newAsset.kind = kind;
  std::snprintf(g_newAsset.folder, sizeof(g_newAsset.folder), "%s", folder);
  char where[kMaxAssetIndexPath] = {};
  static_cast<void>(asset_virtual_path(
      (folder[0] != '\0') ? folder : asset_index_root_folder(), where,
      sizeof(where)));
  std::snprintf(g_newAsset.question, sizeof(g_newAsset.question), "Name, in %s",
                where);
  std::snprintf(g_newAsset.name, sizeof(g_newAsset.name), "%s",
                new_asset_default_name(kind));
  g_newAsset.error[0] = '\0';
}

/// Draws an item for each thing that can be created, a folder and then the
/// asset types; the one chosen asks for a name for a new one in `folder`
/// ("" is the asset root).
void draw_create_items(const char *folder) noexcept {
  for (int i = 0; i < static_cast<int>(NewAssetKind::Count); ++i) {
    const auto kind = static_cast<NewAssetKind>(i);
    char label[64] = {};
    std::snprintf(label, sizeof(label), "%s...", new_asset_label(kind));
    if (menu_item(new_asset_symbol(kind), label)) {
      open_new_asset_prompt(kind, folder);
    }
    if (kind == NewAssetKind::Folder) {
      ImGui::Separator();
    }
  }
}

/// The Create submenu, for a new asset in `folder`.
void draw_create_menu(const char *folder) noexcept {
  if (begin_menu(Symbol::Plus, "Create")) {
    draw_create_items(folder);
    ImGui::EndMenu();
  }
}

/// Makes the asset the prompt describes and selects it. False, with the
/// reason in the prompt and its name field to type in again, when it was
/// not made.
bool create_from_prompt() noexcept {
  const NewAssetResult result =
      create_new_asset(g_newAsset.kind, g_newAsset.folder, g_newAsset.name);
  if (result.failure != NewAssetFailure::None) {
    std::snprintf(g_newAsset.error, sizeof(g_newAsset.error), "%s",
                  new_asset_failure_text(result.failure));
    g_newAsset.focusName = true;
    return false;
  }
  const AssetIndexEntry *made = asset_index_find(result.osPath);
  if (made != nullptr) {
    select_asset(made->osPath);
  }
  return true;
}

/// Draws the name prompt while it is open. Create (or Enter) makes the
/// asset and selects it; a refusal keeps the prompt open with the reason.
void draw_new_asset_prompt() noexcept {
  if (g_newAsset.openRequested) {
    g_newAsset.openRequested = false;
    g_newAsset.focusName = true;
    ImGui::OpenPopup(kNewAssetPopup);
  }
  char title[64] = {};
  std::snprintf(title, sizeof(title), "New %s",
                new_asset_label(g_newAsset.kind));
  Dialog dialog{};
  dialog.id = kNewAssetPopup;
  dialog.title = title;
  dialog.symbol = new_asset_symbol(g_newAsset.kind);
  if (!begin_dialog(dialog)) {
    return;
  }
  DialogField field{};
  field.label = g_newAsset.question;
  field.id = "##new_asset_name";
  field.text = g_newAsset.name;
  field.capacity = sizeof(g_newAsset.name);
  field.focus = g_newAsset.focusName;
  g_newAsset.focusName = false;
  if (dialog_field(field)) {
    g_newAsset.error[0] = '\0';
  }
  dialog_error(g_newAsset.error);
  constexpr DialogButton kButtons[] = {
      {"Cancel", DialogButtonRole::Cancel, nullptr},
      {"Create", DialogButtonRole::Main, nullptr},
  };
  const int pressed = dialog_buttons(kButtons);
  if ((pressed == 0) || ((pressed == 1) && create_from_prompt())) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

/// The items that rename the file or folder at `osPath` or move it to
/// another folder, each through its prompt.
void draw_relocate_items(const char *osPath) noexcept {
  AssetMovePrompt *prompt = &editor_session().contentBrowser.movePrompt;
  if (menu_item(Symbol::File, "Rename...")) {
    open_asset_rename_prompt(prompt, osPath);
  }
  if (menu_item(Symbol::Folder, "Move To...")) {
    open_asset_move_prompt(prompt, osPath);
  }
}

/// The menu of the file or folder just drawn, the last item: true while it
/// is open. A right-click selects what it opens on, as it does an entity, so
/// what the menu is about stays marked and shows in the Inspector.
bool begin_item_menu(const char *osPath) noexcept {
  if (!ImGui::BeginPopupContextItem()) {
    return false;
  }
  if (ImGui::IsWindowAppearing()) {
    select_asset(osPath);
  }
  return true;
}

/// What the asset is for: Open for a scene or one with its own editor, and
/// Place in Scene for a prefab, a mesh or a model. One of another type is
/// used by giving it to a component, so it offers neither.
void draw_use_items(const AssetIndexEntry &entry) noexcept {
  if (asset_opens(entry.kind, entry.isSource) &&
      menu_item(asset_type_symbol(entry.kind), "Open")) {
    static_cast<void>(execute_asset_open(entry));
  }
  if (asset_entry_is_placeable(entry) &&
      menu_item(asset_type_symbol(entry.kind), "Place in Scene", nullptr, false,
                world_is_editable())) {
    static_cast<void>(execute_asset_place(entry));
  }
}

/// Context menu for one browsed entry: what it is for, then where it is,
/// Rename and Move To, and Copy Reference and Find Usages. While `searching`,
/// which lists matches from every folder, it also offers the folder of one. A
/// part of a source (a cooked output) moves and is named only with its
/// source, so it offers neither Rename nor Move To.
void draw_context_menu(const AssetIndexEntry &entry, bool searching) noexcept {
  if (!begin_item_menu(entry.osPath)) {
    return;
  }
  draw_use_items(entry);
  if (searching && menu_item(Symbol::FolderOpen, "Go to Folder")) {
    content_browser_navigate(entry.folder);
  }
  show_in_file_manager_item(entry.osPath);
  ImGui::Separator();
  if (entry.parent == kNoAssetEntry) {
    draw_relocate_items(entry.osPath);
    ImGui::Separator();
  }
  if (menu_item(Symbol::Link, "Copy Reference")) {
    const char *reference =
        (entry.virtualPath[0] != '\0') ? entry.virtualPath : entry.osPath;
    ImGui::SetClipboardText(reference);
  }
  if (menu_item(Symbol::Search, "Find Usages")) {
    run_find_usages(entry);
  }
  ImGui::EndPopup();
}

/// The room on each side of a row's symbol.
float row_inset() noexcept { return editor_px(6.0F); }

/// The room a list row keeps at its left for an expander, once per level
/// of depth, so every row's symbol lines up whether it has one or not.
float row_expander() noexcept { return ImGui::GetFontSize(); }

/// Lays out a list row: a selectable as wide as the panel whose label
/// leaves room for an expander and a symbol at its left, `depth` levels
/// in, in the row's ink. Returns what the Selectable returns; the row is
/// the last item.
bool list_row(const char *text, bool selected, int depth) noexcept {
  const float symbol = ImGui::GetFontSize();
  const int pad = label_pad_spaces(
      row_inset() + (row_expander() * static_cast<float>(depth + 1)) + symbol +
      row_inset());
  char label[600] = {};
  std::snprintf(label, sizeof(label), "%*s%s", pad, "", text);
  if (selected) {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          theme_color_vec4(current_accent_colors().onBase));
  }
  const bool clicked = ImGui::Selectable(
      label, selected, ImGuiSelectableFlags_AllowDoubleClick);
  if (selected) {
    ImGui::PopStyleColor();
  }
  row_pill(selected);
  return clicked;
}

/// What one folder or asset shows: its symbol, or a thumbnail texture
/// when it has one (0 for none), and where it sits among a model's parts.
struct ItemLook final {
  Symbol symbol = Symbol::File;
  std::uint64_t thumbnail = 0U;
  /// A source with parts shows an expander, open or closed.
  bool expandable = false;
  bool expanded = false;
  /// A part of an open source: on a band in the grid, a level in in the
  /// list.
  bool part = false;
};

/// An expander's hit area over `rect`, submitted before the item it sits
/// on so that it, not the item, takes the clicks over it; the item stays
/// the last one. Restores the cursor for the item. True when clicked.
bool expander_hit(ImRect rect, bool *hovered) noexcept {
  const ImVec2 cursor = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos(rect.Min);
  const bool clicked = ImGui::InvisibleButton("##expand", rect.GetSize());
  *hovered = ImGui::IsItemHovered();
  if (*hovered) {
    show_tooltip("Show or hide what this was imported into");
  }
  ImGui::SetCursorScreenPos(cursor);
  return clicked;
}

/// Draws an expander over `rect`, on top of its item, in `ink`: a chevron
/// pointing right when closed and down when open.
void draw_expander(ImRect rect, bool expanded, ImU32 ink) noexcept {
  const float glyph = std::min(rect.GetWidth(), rect.GetHeight()) * 0.75F;
  const ImVec2 centre = rect.GetCenter();
  draw_symbol(ImGui::GetWindowDrawList(),
              expanded ? Symbol::ChevronDown : Symbol::ChevronRight,
              ImVec2(centre.x - (glyph * 0.5F), centre.y - (glyph * 0.5F)),
              glyph, ink);
}

/// Draws `look` filling `rect`, in `ink` when it is a symbol.
void draw_item_look(const ItemLook &look, ImRect rect, ImU32 ink) noexcept {
  ImDrawList *list = ImGui::GetWindowDrawList();
  if (look.thumbnail != 0U) {
    list->AddImageRounded(static_cast<ImTextureID>(look.thumbnail), rect.Min,
                          rect.Max, ImVec2(0.0F, 0.0F), ImVec2(1.0F, 1.0F),
                          IM_COL32_WHITE, editor_px(3.0F));
  } else {
    draw_symbol(list, look.symbol, rect.Min, rect.GetWidth(), ink);
  }
}

/// A grid tile's width and its symbol's side.
float tile_width() noexcept { return editor_px(84.0F); }
float tile_symbol() noexcept { return editor_px(34.0F); }

/// Where a tile's name goes on to its second line, `room` pixels being a
/// line: its end when it fits whole, else after a space, '_' or '-' or
/// before a '.'. A break in the line's first half counts only when the rest
/// of the name fits the second line, and with no other break the name parts
/// between two letters, so a short first word does not cost it its end.
const char *tile_name_break(const char *name, float room) noexcept {
  const char *cut = nullptr;
  static_cast<void>(ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), room,
                                                    0.0F, name, nullptr, &cut));
  if (*cut == '\0') {
    return cut;
  }
  const char *const half = name + ((cut - name) / 2);
  for (const char *at = cut; at > name; --at) {
    if ((*at == '.') || (std::strchr(" _-", at[-1]) != nullptr)) {
      return ((at > half) || (ImGui::CalcTextSize(at).x <= room)) ? at : cut;
    }
  }
  return cut;
}

/// A tile's name in `area`, on two centred lines at most, the second cut
/// with "..." where it does not fit and the whole name then in a tooltip
/// while `hovered`. `tile` is where ImGui's text log places it.
void draw_tile_name(const char *name, ImVec2 tile, ImRect area,
                    bool hovered) noexcept {
  const float room = area.GetWidth();
  const char *const second = tile_name_break(name, room);
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float first = ImGui::CalcTextSize(name, second).x;
  list->AddText(ImVec2(area.Min.x + ((room - first) * 0.5F), area.Min.y),
                ImGui::GetColorU32(ImGuiCol_Text), name, second);
  ImGui::LogRenderedText(&tile, name);
  if (*second == '\0') {
    return;
  }
  const ImVec2 size = ImGui::CalcTextSize(second);
  const float left = area.Min.x + std::max(0.0F, (room - size.x) * 0.5F);
  ImGui::RenderTextEllipsis(
      list, ImVec2(left, area.Min.y + ImGui::GetTextLineHeight()), area.Max,
      area.Max.x, second, second + std::strlen(second), &size);
  if (hovered && (size.x > room)) {
    show_tooltip("%s", name);
  }
}

/// Fills a tile's rounded rectangle, `radius` its corners at the default
/// scale.
void fill_tile(ImRect rect, ThemeColor fill, float radius) noexcept {
  ImGui::GetWindowDrawList()->AddRectFilled(
      rect.Min, rect.Max, theme_color_u32(fill), editor_px(radius));
}

/// Draws a grid tile: a rounded square holding the symbol or thumbnail,
/// filled with the accent's soft colour when selected and the hover colour
/// under the mouse, and the name under it on up to two lines. Returns true
/// when it was clicked; the tile is the last item. Wraps to the next line
/// when the panel has no room for the tile beside the one before.
bool grid_tile(const char *name, bool selected, const ItemLook &look,
               bool first, bool *toggled) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float width = tile_width();
  if (!first && ((ImGui::GetItemRectMax().x + style.ItemSpacing.x + width) <=
                 (ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x))) {
    ImGui::SameLine();
  }
  // One inset on every side of the tile, so the highlight frames the
  // square and its name evenly rather than hugging their top and bottom.
  const float pad = editor_px(6.0F);
  const float gap = editor_px(4.0F);
  const float square = width - (pad * 2.0F);
  const float height =
      pad + square + gap + (ImGui::GetTextLineHeight() * 2.0F) + pad;
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const ImRect tile(min, ImVec2(min.x + width, min.y + height));
  // At the square's right edge, as Unity's model tiles carry theirs.
  const float across = editor_px(18.0F);
  const float tall = editor_px(26.0F);
  const ImVec2 expanderAt(min.x + pad + square - across,
                          min.y + pad + ((square - tall) * 0.5F));
  const ImRect expander(expanderAt,
                        ImVec2(expanderAt.x + across, expanderAt.y + tall));
  bool expanderHovered = false;
  if (look.expandable && expander_hit(expander, &expanderHovered) &&
      (toggled != nullptr)) {
    *toggled = true;
  }
  const bool clicked = ImGui::InvisibleButton("##tile", ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const ThemeTokens &tokens = current_theme_tokens();
  if (look.part) {
    // The band that groups an open source's parts after it.
    fill_tile(tile, tokens.control, 8.0F);
  }
  if (selected || hovered) {
    fill_tile(tile, selected ? current_accent_colors().soft : tokens.hover,
              8.0F);
  }
  const ImVec2 squareMin(min.x + pad, min.y + pad);
  const ImRect face(squareMin,
                    ImVec2(squareMin.x + square, squareMin.y + square));
  fill_tile(face, tokens.raised, 8.0F);
  ImRect picture = face;
  if (look.thumbnail == 0U) {
    picture.Expand((tile_symbol() - square) * 0.5F);
  }
  draw_item_look(look, picture, theme_color_u32(tokens.icon));
  // Nearly to the tile's own edges, since a name needs the room more.
  const float edge = editor_px(2.0F);
  draw_tile_name(name, min,
                 ImRect(tile.Min.x + edge, face.Max.y + gap, tile.Max.x - edge,
                        tile.Max.y - pad),
                 hovered);
  if (look.expandable) {
    // On a backing of its own, so it reads over a pale thumbnail.
    fill_tile(expander, expanderHovered ? tokens.hover : tokens.raised, 4.0F);
    draw_expander(expander, look.expanded, theme_color_u32(tokens.icon));
  }
  return clicked;
}

/// Draws a folder or asset as a list row or, in the grid view, a tile;
/// true when clicked. A double-click is the caller's to read.
bool browser_item(const char *name, bool selected, const ItemLook &look,
                  bool grid, bool first, bool *toggled = nullptr) noexcept;

/// The square a row's symbol or thumbnail fills, inset at the row's left
/// past its expander room, `depth` levels in, so it sits inside the row's
/// pill.
ImRect row_symbol_rect(int depth) noexcept {
  const ImVec2 min = ImGui::GetItemRectMin();
  const float height = ImGui::GetItemRectSize().y;
  const float side = ImGui::GetFontSize();
  // A Selectable's rectangle starts half an item spacing before its text.
  const float left = min.x + std::trunc(ImGui::GetStyle().ItemSpacing.x * 0.5F);
  const ImVec2 at(left + row_inset() +
                      (row_expander() * static_cast<float>(depth + 1)),
                  min.y + ((height - side) * 0.5F));
  return ImRect(at, ImVec2(at.x + side, at.y + side));
}

bool browser_item(const char *name, bool selected, const ItemLook &look,
                  bool grid, bool first, bool *toggled) noexcept {
  if (grid) {
    return grid_tile(name, selected, look, first, toggled);
  }
  const int depth = look.part ? 1 : 0;
  // A row is a line high and reaches half a spacing past it above and
  // below: its expander fills the room list_row leaves at its left.
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float reach = std::trunc(ImGui::GetStyle().ItemSpacing.y * 0.5F);
  const ImRect expander(
      ImVec2(at.x + row_inset() - editor_px(3.0F), at.y - reach),
      ImVec2(at.x + row_inset() + row_expander() - editor_px(3.0F),
             at.y - reach + ImGui::GetTextLineHeightWithSpacing()));
  bool expanderHovered = false;
  if (look.expandable && expander_hit(expander, &expanderHovered) &&
      (toggled != nullptr)) {
    *toggled = true;
  }
  const bool clicked = list_row(name, selected, depth);
  const ImU32 ink =
      (look.thumbnail != 0U) ? IM_COL32_WHITE
                             : row_ink(selected, current_theme_tokens().icon);
  draw_item_look(look, row_symbol_rect(depth), ink);
  if (look.expandable) {
    const ThemeTokens &tokens = current_theme_tokens();
    draw_expander(
        expander, look.expanded,
        row_ink(selected, expanderHovered ? tokens.text : tokens.icon));
  }
  return clicked;
}

/// Whether the item just drawn was double-clicked.
bool item_double_clicked() noexcept {
  return ImGui::IsItemHovered() &&
         ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
}

/// Draws one folder row in the folder-scoped view; a click selects it, so
/// its import settings show below, double-click navigates into it
/// (recorded in the back/forward history), and its menu opens it, moves it
/// or creates inside it.
void draw_folder_row(const char *folderOsPath, bool grid, bool first) noexcept {
  const std::filesystem::path path(folderOsPath);
  const std::string name = path.filename().string();

  ImGui::PushID(folderOsPath);
  const bool selected =
      std::strcmp(editor_session().selectedAssetPath, folderOsPath) == 0;
  ItemLook look{};
  look.symbol = Symbol::Folder;
  const bool clicked = browser_item(name.c_str(), selected, look, grid, first);
  if (item_double_clicked()) {
    content_browser_navigate(folderOsPath);
  } else if (clicked) {
    // Selected, as an asset is, so the Inspector shows its import
    // settings.
    select_asset(folderOsPath);
  }
  if (begin_item_menu(folderOsPath)) {
    if (menu_item(Symbol::FolderOpen, "Open")) {
      content_browser_navigate(folderOsPath);
    }
    show_in_file_manager_item(folderOsPath);
    draw_create_menu(folderOsPath);
    ImGui::Separator();
    draw_relocate_items(folderOsPath);
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

/// A search result's folder after its row's name, quieter, or on a
/// tile's hover; logged either way, so ImGui's log and its copy capture
/// carry where it lives.
void draw_result_folder(const AssetIndexEntry &entry, bool selected,
                        bool grid) noexcept {
  const char *slash = std::strrchr(entry.virtualPath, '/');
  if (slash == nullptr) {
    return;
  }
  char where[300] = {};
  std::snprintf(where, sizeof(where), "in %.*s",
                static_cast<int>(slash - entry.virtualPath),
                entry.virtualPath);
  ImGui::LogText("  %s", where);
  if (grid) {
    show_item_tooltip("%s\n%s", entry.name, where);
    return;
  }
  const ImRect icon = row_symbol_rect(0);
  const ImVec2 min = ImGui::GetItemRectMin();
  const float nameEnd = icon.Max.x + row_inset() +
                        ImGui::CalcTextSize(entry.name).x +
                        ImGui::CalcTextSize("  ").x;
  ImGui::GetWindowDrawList()->AddText(
      ImVec2(nameEnd,
             min.y + ((ImGui::GetItemRectSize().y - ImGui::GetFontSize()) *
                      0.5F)),
      row_ink(selected, current_theme_tokens().textTertiary), where);
}

/// True when the panel lists matches flat, parts among them: a search, or
/// a type filter, which may keep a clip and drop the model it came from.
bool lists_flat(const ContentBrowserState &browser) noexcept {
  return (browser.filter.query[0] != '\0') ||
         (browser.filter.typeMask != kAssetKindMaskAll);
}

/// Draws one asset row: its type's symbol, or its thumbnail when cooked,
/// then its name, a drag source for meshes (preserving the pinned
/// ASSET_VIRTUAL_PATH viewport-drop contract), single-click select,
/// double-click typed Open, and the context menu. A search result also
/// names the folder it lives in, quieter, since results come from every
/// folder at once.
void draw_asset_row(const AssetIndexEntry &entry, bool showFolder, bool grid,
                    bool first, bool part = false) noexcept {
  ImGui::PushID(entry.osPath);
  const bool isSelected =
      std::strcmp(editor_session().selectedAssetPath, entry.osPath) == 0;
  ContentBrowserState &browser = editor_session().contentBrowser;
  ItemLook look{};
  look.symbol = asset_type_symbol(entry.kind);
  look.thumbnail = asset_picture(entry);
  // Parts open under their source in a folder; a search lists them flat.
  look.expandable = !lists_flat(browser) && (entry.partCount > 0U);
  look.expanded =
      look.expandable && content_browser_expanded(browser, entry.osPath);
  look.part = part;
  bool toggled = false;
  // Display only: an overlong name truncates; the item keeps its identity
  // through entry.osPath.
  const bool clicked =
      browser_item(entry.name, isSelected, look, grid, first, &toggled);
  if (toggled) {
    content_browser_toggle_expanded(browser, entry.osPath);
  } else if (item_double_clicked()) {
    static_cast<void>(execute_asset_open(entry));
  } else if (clicked) {
    select_asset(entry.osPath);
  }
  if (showFolder) {
    draw_result_folder(entry, isSelected, grid);
  }

  // A prefab, mesh or model drags into the Scene view or the Entities
  // panel to place it.
  asset_place_drag_source(entry);

  draw_context_menu(entry, browser.filter.query[0] != '\0');
  ImGui::PopID();
}

/// The type filter's popup: a check row per asset type, and All. Toggling
/// one mutates and persists the session's browser filter mask (an
/// infrequent user action, not a per-frame write).
void draw_type_filters(ContentBrowserState &browser) noexcept {
  bool all = browser.filter.typeMask == kAssetKindMaskAll;
  if (check_item("All types", &all) && all) {
    browser.filter.typeMask = kAssetKindMaskAll;
    content_browser_state_persist();
  }
  ImGui::Separator();
  for (std::size_t i = 0U; i < std::size(kFilterKinds); ++i) {
    const content::AssetTypeTag kind = kFilterKinds[i];
    bool enabled = (browser.filter.typeMask & asset_kind_bit(kind)) != 0U;
    if (check_item(asset_type_symbol(kind), content::asset_type_label(kind),
                   &enabled)) {
      if (enabled) {
        browser.filter.typeMask |= asset_kind_bit(kind);
      } else {
        browser.filter.typeMask &= ~asset_kind_bit(kind);
      }
      content_browser_state_persist();
    }
  }
}

/// The folder being listed as a path of buttons from the asset root, each
/// navigating to its folder, as Unity's Project window and Finder show
/// where you are.
void draw_breadcrumb(const ContentBrowserState &browser) noexcept {
  const std::filesystem::path root(asset_index_root_folder());
  const std::filesystem::path folder(browser.filter.folder);
  const std::filesystem::path relative =
      (browser.filter.folder[0] != '\0') ? folder.lexically_relative(root)
                                          : std::filesystem::path();
  ImGui::PushStyleColor(ImGuiCol_Button, theme_color_vec4(0x00000000U));
  if (ImGui::SmallButton("Assets")) {
    content_browser_navigate("");
  }
  std::filesystem::path walked = root;
  int index = 0;
  for (const std::filesystem::path &part : relative) {
    if (part.empty() || (part == ".")) {
      continue;
    }
    walked /= part;
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::TextDisabled("/");
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::PushID(index++);
    if (ImGui::SmallButton(part.string().c_str())) {
      content_browser_navigate(walked.generic_string().c_str());
    }
    ImGui::PopID();
  }
  ImGui::PopStyleColor();
}

/// Back and Forward, each disabled where the history has no step.
void draw_history_buttons() noexcept {
  SymbolButton back{};
  back.id = "##back";
  back.symbol = Symbol::Back;
  back.tooltip = "Back";
  back.enabled = content_browser_can_go_back();
  if (symbol_button(back)) {
    content_browser_go_back();
  }
  SymbolButton forward{};
  forward.id = "##forward";
  forward.symbol = Symbol::ChevronRight;
  forward.tooltip = "Forward";
  forward.enabled = content_browser_can_go_forward();
  ImGui::SameLine(0.0F, editor_px(2.0F));
  if (symbol_button(forward)) {
    content_browser_go_forward();
  }
}

/// The one creation button, at the row's end as the Entities panel's is,
/// over the menu that the empty space's Create opens.
void draw_create_button(const ContentBrowserState &browser) noexcept {
  SymbolButton create{};
  create.id = "##create";
  create.symbol = Symbol::Plus;
  create.tooltip = "Create a folder or an asset here (also on right-click in "
                   "the panel's empty space)";
  if (symbol_button(create)) {
    ImGui::OpenPopup("assets_create_menu");
  }
  if (ImGui::BeginPopup("assets_create_menu")) {
    draw_create_items(browser.filter.folder);
    ImGui::EndPopup();
  }
}

/// How many buttons stand after the search, and the room between two.
constexpr float kToolbarButtons = 4.0F;
constexpr float kToolbarButtonGap = 2.0F;

/// The type filter button over the asset type list, on while a type is
/// hidden, then the view, Refresh and Create. The editor looks for files
/// changed outside it when its window gets the focus; Refresh is for one that
/// changes while it has it.
void draw_toolbar_buttons(ContentBrowserState &browser) noexcept {
  SymbolButton filter{};
  filter.id = "##type_filter";
  filter.symbol = Symbol::Filter;
  filter.tooltip = "Asset types";
  filter.on = browser.filter.typeMask != kAssetKindMaskAll;
  ImGui::SameLine();
  if (symbol_button(filter)) {
    ImGui::OpenPopup("asset_type_filter");
  }
  if (ImGui::BeginPopup("asset_type_filter")) {
    draw_type_filters(browser);
    ImGui::EndPopup();
  }
  SymbolButton view{};
  view.id = "##grid_view";
  view.symbol = Symbol::Grid;
  view.on = browser.gridView;
  view.tooltip = "Show folders and assets as tiles; off, as a list";
  ImGui::SameLine(0.0F, editor_px(kToolbarButtonGap));
  if (symbol_button(view)) {
    browser.gridView = !browser.gridView;
  }
  SymbolButton refresh{};
  refresh.id = "##refresh";
  refresh.symbol = Symbol::Loop;
  refresh.tooltip = "Refresh: import files copied, moved or changed outside "
                    "the editor. It also does so when you come back to it.";
  ImGui::SameLine(0.0F, editor_px(kToolbarButtonGap));
  if (symbol_button(refresh)) {
    request_asset_refresh();
  }
  ImGui::SameLine(0.0F, editor_px(kToolbarButtonGap));
  draw_create_button(browser);
}

/// The panel's toolbar row: back and forward, where you are, the search
/// field filling what the row leaves, then the panel's buttons. On a row
/// too narrow for the search after the path, the search and the rest take
/// the next line.
void draw_toolbar(ContentBrowserState &browser) noexcept {
  draw_history_buttons();
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  draw_breadcrumb(browser);
  const float tail = ImGui::GetStyle().ItemSpacing.x +
                     (ImGui::GetFrameHeight() * kToolbarButtons) +
                     (editor_px(kToolbarButtonGap) * (kToolbarButtons - 1.0F));
  ImGui::SameLine();
  if (ImGui::GetContentRegionAvail().x < (editor_px(140.0F) + tail)) {
    ImGui::NewLine();
  }
  char query[sizeof(browser.filter.query)] = {};
  std::snprintf(query, sizeof(query), "%s", browser.filter.query);
  if (search_field("##content_browser_search", "Search the project", query,
                   sizeof(query), ImGui::GetContentRegionAvail().x - tail,
                   "Finds assets by name in every folder. Type l: and a "
                   "label for the assets that carry it.")) {
    std::snprintf(browser.filter.query, sizeof(browser.filter.query), "%s",
                  query);
  }
  draw_toolbar_buttons(browser);
}

/// The parts of the open source at `source`, after it.
void draw_asset_parts(std::size_t source, bool grid) noexcept {
  for (std::size_t i = 0U;; ++i) {
    const AssetIndexEntry *part =
        asset_index_entry(asset_index_part(source, i));
    if (part == nullptr) {
      return;
    }
    draw_asset_row(*part, false, grid, false, true);
  }
}

/// What the panel says when it lists nothing: that the search or the type
/// filter matches nothing, that what the folder holds is listed elsewhere, or
/// that it is empty.
void draw_nothing_listed(const ContentBrowserState &browser) noexcept {
  if (browser.filter.query[0] != '\0') {
    char title[sizeof(browser.filter.query) + 32U] = {};
    std::snprintf(title, sizeof(title), "No assets match \"%s\"",
                  browser.filter.query);
    empty_state(Symbol::Search, title, nullptr);
  } else if (browser.filter.typeMask != kAssetKindMaskAll) {
    empty_state(Symbol::Filter, "No assets of the types shown",
                "The filter button chooses which types are listed.");
  } else if (!browser.filterCache.matches.empty()) {
    // Made from a source in another folder, whose row they open under.
    empty_state(Symbol::FolderOpen, "Nothing of its own in this folder",
                "Its files are listed under the source they were made from.");
  } else {
    empty_state(Symbol::FolderOpen, "This folder is empty",
                "The + button creates an asset here, as a right-click does.");
  }
}

/// The folder's subfolders, then its assets, or a search's matches from
/// every folder. Both caches recompute only when the filter, the folder
/// or the index generation changed since their last apply.
void draw_asset_rows(ContentBrowserState &browser) noexcept {
  refresh_asset_filter_cache(browser.filter, &browser.filterCache);
  const bool searching = browser.filter.query[0] != '\0';
  const bool flat = lists_flat(browser);
  const bool grid = browser.gridView;
  if (!grid) {
    begin_rows();
  }
  bool first = true;
  if (!searching) {
    refresh_child_folder_cache(browser.filter.folder,
                               &browser.childFolderCache);
    for (const std::string &child : browser.childFolderCache.children) {
      draw_folder_row(child.c_str(), grid, first);
      first = false;
    }
    if (!grid && !browser.childFolderCache.children.empty()) {
      ImGui::Separator();
    }
  }
  for (const std::size_t matchIndex : browser.filterCache.matches) {
    const AssetIndexEntry *entry = asset_index_entry(matchIndex);
    // A part is drawn after its source, when that is open, not on its own.
    if ((entry == nullptr) || (!flat && (entry->parent != kNoAssetEntry))) {
      continue;
    }
    draw_asset_row(*entry, searching, grid, first);
    first = false;
    if (!flat && content_browser_expanded(browser, entry->osPath)) {
      draw_asset_parts(matchIndex, grid);
    }
  }
  if (!grid) {
    end_rows();
  }
  if (first) {
    draw_nothing_listed(browser);
  }
}

/// The menu a right-click on the panel's empty space opens, as in Unity's
/// Project window: Create, then Refresh.
void draw_assets_space_menu(const ContentBrowserState &browser) noexcept {
  if (ImGui::BeginPopupContextWindow("assets_space_menu",
                                     ImGuiPopupFlags_MouseButtonRight |
                                         ImGuiPopupFlags_NoOpenOverItems)) {
    draw_create_menu(browser.filter.folder);
    ImGui::Separator();
    if (menu_item(Symbol::Loop, "Refresh")) {
      request_asset_refresh();
    }
    ImGui::EndPopup();
  }
}

} // namespace

void draw_asset_browser_panel() noexcept {
  // The window itself never scrolls: the toolbar stays put and what is
  // under it scrolls in the region that fills the rest.
  if (!begin_panel(EditorPanel::Assets,
                   ImGuiWindowFlags_NoScrollbar |
                       ImGuiWindowFlags_NoScrollWithMouse)) {
    return;
  }
  // Once at most: a project's first frame lists it before this one draws
  // (update_project_assets).
  if (!asset_index_built()) {
    static_cast<void>(rebuild_asset_index());
  }
  content_browser_state_load_once();
  ContentBrowserState &browser = editor_session().contentBrowser;
  draw_toolbar(browser);
  ImGui::Separator();
  // The right-click menu on empty space opens over this region, so it is
  // asked for inside it.
  ImGui::BeginChild("##AssetsScroll", ImVec2(0.0F, 0.0F), false);
  draw_asset_rows(browser);
  draw_assets_space_menu(browser);
  ImGui::EndChild();
  draw_new_asset_prompt();
  draw_asset_move_prompt(&editor_session().contentBrowser.movePrompt,
                         editor_session().reimport);
  draw_find_usages_popup();
  ImGui::End();
}

} // namespace engine::editor
