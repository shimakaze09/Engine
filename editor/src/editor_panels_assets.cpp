// Implements the editor content browser panel: cached-index folder/search
// views, type filters, typed Open dispatch, drag-spawn, the right-click
// menus with their Create name prompt, and the mesh/gltf import settings
// inspector. Split out of editor.cpp (REVIEW_FINDINGS A3);
// rebuilt on the index/filter-cache backend.

#include "editor_panels_assets.h"
#include "editor_panels_main.h"

#include "editor_asset_create.h"
#include "editor_asset_index.h"
#include "editor_asset_labels.h"
#include "editor_asset_place.h"
#include "editor_asset_usages.h"
#include "editor_commands.h"
#include "editor_entity_symbol.h"
#include "editor_import_contents.h"
#include "editor_session.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <vector>

#include "editor_facet_controls.h"
#include "editor_symbols.h"
#include "editor_import_settings.h"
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

/// Draws a texture source's import settings and saves an edit at once:
/// the texture loader reads them, and a saved sidecar reloads the texture.
void draw_texture_import_settings(
    const char *assetPath, const content::TextureImportSettings &current) {
  content::TextureImportSettings edited = current;
  int colorSpace = static_cast<int>(edited.colorSpace);
  int filter = static_cast<int>(edited.filter);
  int wrap = static_cast<int>(edited.wrap);
  const char *colorSpaceLabels[] = {"Auto (by material slot)", "sRGB (colour)",
                                    "Linear (data)"};
  const char *filterLabels[] = {"Linear", "Nearest (pixel art)"};
  const char *wrapLabels[] = {"Repeat", "Clamp"};
  bool changed = false;
  changed |= combo("Color Space", &colorSpace, colorSpaceLabels, 3);
  changed |= ImGui::Checkbox("Generate Mip Maps", &edited.generateMips);
  changed |= combo("Filter", &filter, filterLabels, 2);
  changed |= combo("Wrap", &wrap, wrapLabels, 2);
  if (!changed) {
    return;
  }
  edited.colorSpace =
      static_cast<content::TextureColorSpaceSetting>(colorSpace);
  edited.filter = static_cast<content::TextureFilterSetting>(filter);
  edited.wrap = static_cast<content::TextureWrapSetting>(wrap);
  if (!save_import_settings(assetPath, edited)) {
    core::log_message(core::LogLevel::Error, "editor",
                      "import settings save failed — the .meta on disk is "
                      "unchanged");
  }
}

/// Draws a sound source's settings, as Unity's AudioImporter: the rate it
/// is resampled to and Force To Mono. They apply to a sound load_sound
/// decodes; play_music streams the file as it is.
void draw_audio_import_settings(const char *assetPath,
                                const content::AudioImportSettings &current) {
  content::AudioImportSettings edited = current;
  // Unity's Sample Rate Setting offers these, with "Preserve" for 0.
  constexpr std::uint32_t kRates[] = {0U,     8000U,  11025U, 16000U, 22050U,
                                      32000U, 44100U, 48000U, 96000U};
  char preview[48] = {};
  if (edited.sampleRate == 0U) {
    std::snprintf(preview, sizeof(preview), "Preserve (file's own)");
  } else {
    std::snprintf(preview, sizeof(preview), "%u Hz",
                  static_cast<unsigned>(edited.sampleRate));
  }
  bool changed = false;
  if (begin_combo("Sample Rate", preview)) {
    for (const std::uint32_t rate : kRates) {
      char label[48] = {};
      if (rate == 0U) {
        std::snprintf(label, sizeof(label), "Preserve (file's own)");
      } else {
        std::snprintf(label, sizeof(label), "%u Hz",
                      static_cast<unsigned>(rate));
      }
      if (ImGui::Selectable(label, rate == edited.sampleRate) &&
          (rate != edited.sampleRate)) {
        edited.sampleRate = rate;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  changed |= ImGui::Checkbox("Force To Mono", &edited.forceMono);
  ImGui::TextDisabled("Applies the next time the sound loads; music streams "
                      "the file as it is.");
  if (!changed) {
    return;
  }
  if (!save_import_settings(assetPath, edited)) {
    core::log_message(core::LogLevel::Error, "editor",
                      "import settings save failed — the .meta on disk is "
                      "unchanged");
  }
}

/// Draws a mesh source's settings, which its cook reads, and saves an edit
/// at once.
void draw_mesh_import_settings(const char *path,
                               const content::MeshImportSettings &current) {
  content::MeshImportSettings edited = current;
  int meshIndex = static_cast<int>(edited.meshIndex);
  int primitiveIndex = static_cast<int>(edited.primitiveIndex);
  int upAxis = static_cast<int>(edited.upAxis);

  bool changed = false;
  changed |= ImGui::InputInt("Mesh Index", &meshIndex);
  changed |= ImGui::InputInt("Primitive Index", &primitiveIndex);
  changed |= ImGui::DragFloat("Scale Factor", &edited.scaleFactor, 0.01F,
                              0.001F, 1000.0F, "%.6g");
  const char *axisLabels[] = {"X (0)", "Y (1)", "Z (2)"};
  if ((upAxis >= 0) && (upAxis <= 2)) {
    changed |= combo("Up Axis", &upAxis, axisLabels, 3);
  }
  changed |= ImGui::Checkbox("Generate Normals", &edited.generateNormals);
  changed |= ImGui::Checkbox("Import All Primitives",
                             &edited.importAllPrimitives);
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Cook every other mesh and primitive of the file too, "
                      "each as a .mesh sub-asset beside the selected one, "
                      "and a .prefab of its node hierarchy to place the "
                      "whole model.");
  }

  if (!changed) {
    return;
  }

  edited.meshIndex = static_cast<std::int32_t>((meshIndex < 0) ? 0 : meshIndex);
  edited.primitiveIndex =
      static_cast<std::int32_t>((primitiveIndex < 0) ? 0 : primitiveIndex);
  edited.upAxis = static_cast<std::int32_t>(upAxis);
  if (edited.scaleFactor < 0.001F) {
    edited.scaleFactor = 0.001F;
  }

  if (!save_import_settings(path, edited)) {
    core::log_message(core::LogLevel::Error, "editor",
                      "import settings save failed — the .meta on disk is "
                      "unchanged");
  }
}

/// Reports a failed sidecar edit; the file on disk is as it was.
void report_settings_save(bool saved) noexcept {
  if (!saved) {
    core::log_message(core::LogLevel::Error, "editor",
                      "import settings save failed — the .meta on disk is "
                      "unchanged");
  }
}

/// Draws a folder's import settings: for each type, whether the folder
/// sets it for the assets below it, and if so the block it sets. A folder
/// with no sidecar is offered one.
void draw_folder_import_settings(const char *folderPath) noexcept {
  const ImportSettingsDocument *doc = import_settings_for_asset(folderPath);
  if (doc == nullptr) {
    return;
  }
  ImGui::Separator();
  if (!section_header("Folder Import Settings", Symbol::Folder)) {
    return;
  }
  switch (doc->state) {
  case ImportSettingsDocument::State::Missing:
    ImGui::TextDisabled("This folder has no .meta yet.");
    if (ImGui::Button("Add Folder Import Settings")) {
      report_settings_save(give_folder_import_settings(folderPath));
    }
    return;
  case ImportSettingsDocument::State::Unreadable:
    ImGui::TextDisabled("The .meta beside this folder could not be read");
    return;
  case ImportSettingsDocument::State::Malformed:
    ImGui::TextDisabled("The .meta beside this folder is malformed");
    return;
  case ImportSettingsDocument::State::Valid:
    break;
  }
  if (!doc->folder) {
    ImGui::TextDisabled("The .meta beside this folder is not a folder's");
    return;
  }
  ImGui::TextWrapped("Applies to every asset below this folder that has no "
                     "settings of its own; a nearer folder's win.");
  // Copies: a save below invalidates the document this frame.
  const ImportSettingsDocument settings = *doc;

  ImGui::PushID("mesh");
  bool setMesh = settings.hasSettings;
  if (ImGui::Checkbox("Set Mesh Settings", &setMesh)) {
    report_settings_save(
        setMesh
            ? save_import_settings(folderPath, content::MeshImportSettings{})
            : clear_import_settings(folderPath,
                                    content::ImportSettingsKind::Mesh));
  } else if (settings.hasSettings) {
    ImGui::Indent();
    draw_mesh_import_settings(folderPath, settings.settings);
    ImGui::Unindent();
  }
  ImGui::PopID();

  ImGui::PushID("texture");
  bool setTexture = settings.hasTextureSettings;
  if (ImGui::Checkbox("Set Texture Settings", &setTexture)) {
    report_settings_save(
        setTexture
            ? save_import_settings(folderPath, content::TextureImportSettings{})
            : clear_import_settings(folderPath,
                                    content::ImportSettingsKind::Texture));
  } else if (settings.hasTextureSettings) {
    ImGui::Indent();
    draw_texture_import_settings(folderPath, settings.textureSettings);
    ImGui::Unindent();
  }
  ImGui::PopID();

  ImGui::PushID("audio");
  bool setAudio = settings.hasAudioSettings;
  if (ImGui::Checkbox("Set Audio Settings", &setAudio)) {
    report_settings_save(
        setAudio
            ? save_import_settings(folderPath, content::AudioImportSettings{})
            : clear_import_settings(folderPath,
                                    content::ImportSettingsKind::Audio));
  } else if (settings.hasAudioSettings) {
    ImGui::Indent();
    draw_audio_import_settings(folderPath, settings.audioSettings);
    ImGui::Unindent();
  }
  ImGui::PopID();
}

/// Draws the Import Settings inspector for a source whose type has import
/// settings (asset_import_settings.h): a mesh's, which its cook reads, a
/// texture's, which its load applies, or a sound's, which its decode
/// applies. It shows what applies, the asset's own block or the one it
/// inherits from a folder; an edit gives the asset its own block, and
/// Revert to Inherited drops it again. A folder shows the blocks it sets.
///
/// Only for a source, because the authored sidecar lives beside the
/// source. A cooked ".mesh" is derived: it has no settings of its own to
/// edit, and the editor will offer them on it again once cooked outputs
/// record which source produced them, rather than by guessing from the
/// filename.
void draw_import_settings_inspector(const char *assetPath) noexcept {
  if ((assetPath == nullptr) || (assetPath[0] == '\0')) {
    return;
  }
  if (core::os_directory_exists(assetPath)) {
    draw_folder_import_settings(assetPath);
    return;
  }
  const content::AssetClassification classification =
      content::classify_asset_path(assetPath);
  const content::ImportSettingsKind kind =
      content::import_settings_kind(classification.tag);
  if ((kind == content::ImportSettingsKind::None) || !classification.source) {
    return;
  }

  // The sidecar is read once per selection, not per frame.
  const ImportSettingsDocument *doc = import_settings_for_asset(assetPath);
  if (doc == nullptr) {
    return;
  }
  switch (doc->state) {
  case ImportSettingsDocument::State::Missing:
    ImGui::TextDisabled("Not imported: no .meta beside this asset");
    return;
  case ImportSettingsDocument::State::Unreadable:
    ImGui::TextDisabled("The .meta beside this asset could not be read");
    return;
  case ImportSettingsDocument::State::Malformed:
    ImGui::TextDisabled("The .meta beside this asset is malformed");
    return;
  case ImportSettingsDocument::State::Valid:
    break;
  }

  ImGui::Separator();
  if (!section_header("Import Settings", Symbol::Gear)) {
    return;
  }
  // Copied: a save below invalidates the document this frame.
  const content::ResolvedImportSettings resolved = doc->resolved;
  if (!doc->resolvedReadable) {
    ImGui::TextWrapped("The .meta of %s will not read, so this asset's "
                       "settings are unknown; repair it.",
                       resolved.unreadable);
    return;
  }
  switch (resolved.origin) {
  case content::ImportSettingsOrigin::Asset:
    ImGui::TextDisabled("This asset's own settings");
    ImGui::SameLine();
    if (ImGui::SmallButton("Revert to Inherited")) {
      report_settings_save(clear_import_settings(assetPath, kind));
      return;
    }
    break;
  case content::ImportSettingsOrigin::Folder:
    ImGui::TextWrapped("Inherited from folder %s; an edit gives this asset "
                       "its own.",
                       resolved.folder);
    break;
  case content::ImportSettingsOrigin::Defaults:
    ImGui::TextDisabled("Defaults; an edit gives this asset its own.");
    break;
  }
  switch (kind) {
  case content::ImportSettingsKind::Mesh:
    draw_mesh_import_settings(assetPath, resolved.mesh);
    break;
  case content::ImportSettingsKind::Texture:
    draw_texture_import_settings(assetPath, resolved.texture);
    break;
  case content::ImportSettingsKind::Audio:
    draw_audio_import_settings(assetPath, resolved.audio);
    break;
  case content::ImportSettingsKind::None:
    break;
  }
}

/// Draws what the Assets panel shows under a selected asset: its labels,
/// its Import Settings, and for a model source its recorded Contents.
void draw_selected_asset_details(const char *assetPath) noexcept {
  draw_asset_labels_row(assetPath);
  draw_import_settings_inspector(assetPath);
  const content::AssetClassification classification =
      content::classify_asset_path(assetPath);
  if (classification.source &&
      (classification.tag == content::AssetTypeTag::Mesh)) {
    draw_source_contents(assetPath);
  }
}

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
                  content::make_asset_id_from_path(target.virtualPath)));
}

/// The name prompt a Create menu item opens, as Godot's FileSystem dock
/// asks for a new folder's, scene's or script's name before writing it.
struct NewAssetPrompt final {
  bool openRequested = false;
  NewAssetKind kind = NewAssetKind::Folder;
  char folder[kMaxAssetIndexPath] = {};
  char name[kMaxNewAssetName + 1U] = {};
  /// Why the last Create was refused, shown until the name changes.
  char error[320] = {};
  /// Gives the name field the keyboard: when the prompt opens, and after a
  /// refusal, since Enter ends the field's editing.
  bool focusName = false;
};

NewAssetPrompt g_newAsset{};

constexpr const char *kNewAssetPopup = "Create Asset";

/// Draws the Create submenu's items; the one chosen asks for a name for a
/// new asset of its kind in `folder` ("" is the asset root).
void draw_create_menu(const char *folder) noexcept {
  if (!begin_menu(Symbol::Plus, "Create")) {
    return;
  }
  constexpr struct {
    NewAssetKind kind;
    Symbol symbol;
  } kKinds[] = {
      {NewAssetKind::Folder, Symbol::Folder},
      {NewAssetKind::Material, Symbol::Material},
      {NewAssetKind::Scene, Symbol::Scene},
      {NewAssetKind::LuaScript, Symbol::Script},
  };
  for (const auto &entry : kKinds) {
    const NewAssetKind kind = entry.kind;
    char label[64] = {};
    std::snprintf(label, sizeof(label), "%s...", new_asset_label(kind));
    if (menu_item(entry.symbol, label)) {
      g_newAsset.openRequested = true;
      g_newAsset.kind = kind;
      std::snprintf(g_newAsset.folder, sizeof(g_newAsset.folder), "%s",
                    (folder != nullptr) ? folder : "");
      std::snprintf(g_newAsset.name, sizeof(g_newAsset.name), "%s",
                    new_asset_default_name(kind));
      g_newAsset.error[0] = '\0';
    }
  }
  ImGui::EndMenu();
}

/// Draws the name prompt while it is open. Create (or Enter) makes the
/// asset and selects it; a refusal keeps the prompt open with the reason.
void draw_new_asset_prompt() noexcept {
  if (g_newAsset.openRequested) {
    g_newAsset.openRequested = false;
    g_newAsset.focusName = true;
    ImGui::OpenPopup(kNewAssetPopup);
  }
  if (!ImGui::BeginPopupModal(kNewAssetPopup, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  ImGui::Text("Name of the new %s:", new_asset_label(g_newAsset.kind));
  if (g_newAsset.focusName) {
    g_newAsset.focusName = false;
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(editor_px(280.0F));
  bool create = ImGui::InputText(
      "##new_asset_name", g_newAsset.name, sizeof(g_newAsset.name),
      ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  if (ImGui::IsItemEdited()) {
    g_newAsset.error[0] = '\0';
  }
  if (g_newAsset.error[0] != '\0') {
    ImGui::TextWrapped("%s", g_newAsset.error);
  }
  create = ImGui::Button("Create") || create;
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    ImGui::CloseCurrentPopup();
  } else if (create) {
    const NewAssetResult result =
        create_new_asset(g_newAsset.kind, g_newAsset.folder, g_newAsset.name);
    if (result.failure == NewAssetFailure::None) {
      if (g_newAsset.kind != NewAssetKind::Folder) {
        std::snprintf(editor_session().selectedAssetPath,
                      sizeof(editor_session().selectedAssetPath), "%s",
                      result.osPath);
      }
      ImGui::CloseCurrentPopup();
    } else {
      std::snprintf(g_newAsset.error, sizeof(g_newAsset.error), "%s",
                    new_asset_failure_text(result.failure));
      g_newAsset.focusName = true;
    }
  }
  ImGui::EndPopup();
}

/// Context menu for one browsed entry: Open, Show in Folder, Copy
/// Reference and Find Usages. Rename, Move, Duplicate and Delete wait for
/// asset moves that keep every reference whole.
void draw_context_menu(const AssetIndexEntry &entry) noexcept {
  if (!ImGui::BeginPopupContextItem()) {
    return;
  }
  if (ImGui::MenuItem("Open")) {
    static_cast<void>(execute_asset_open(entry));
  }
  if (ImGui::MenuItem("Show in Folder")) {
    content_browser_navigate(entry.folder);
  }
  if (ImGui::MenuItem("Copy Reference")) {
    const char *reference =
        (entry.virtualPath[0] != '\0') ? entry.virtualPath : entry.osPath;
    ImGui::SetClipboardText(reference);
  }
  if (ImGui::MenuItem("Find Usages")) {
    run_find_usages(entry);
  }
  ImGui::EndPopup();
}

/// The room on each side of a row's symbol.
float row_inset() noexcept { return editor_px(6.0F); }

/// Lays out a list row: a selectable as wide as the panel whose label
/// leaves room for a symbol at its left, in the row's ink. Returns what
/// the Selectable returns; the row is the last item.
bool list_row(const char *text, bool selected) noexcept {
  const float symbol = ImGui::GetFontSize();
  const int pad = label_pad_spaces(row_inset() + symbol + row_inset());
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
/// when it has one (0 for none).
struct ItemLook final {
  Symbol symbol = Symbol::File;
  std::uint64_t thumbnail = 0U;
};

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

/// Draws a grid tile: a rounded square holding the symbol or thumbnail,
/// filled with the accent's soft colour when selected and the hover colour
/// under the mouse, and the name under it cut to fit. Returns true when
/// it was clicked; the tile is the last item. Wraps to the next line when
/// the panel has no room for the tile beside the one before.
bool grid_tile(const char *name, bool selected, const ItemLook &look,
               bool first) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float width = tile_width();
  if (!first && ((ImGui::GetItemRectMax().x + style.ItemSpacing.x + width) <=
                 (ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x))) {
    ImGui::SameLine();
  }
  const float square = width - editor_px(16.0F);
  const float height = square + editor_px(6.0F) + ImGui::GetFontSize();
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton("##tile", ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const ThemeTokens &tokens = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  if (selected || hovered) {
    list->AddRectFilled(
        min, ImVec2(min.x + width, min.y + height),
        theme_color_u32(selected ? current_accent_colors().soft : tokens.hover),
        editor_px(8.0F));
  }
  const ImVec2 squareMin(min.x + ((width - square) * 0.5F), min.y + editor_px(2.0F));
  list->AddRectFilled(squareMin, ImVec2(squareMin.x + square, squareMin.y + square),
                      theme_color_u32(tokens.raised), editor_px(8.0F));
  const float side = (look.thumbnail != 0U) ? square : tile_symbol();
  const ImVec2 lookMin(squareMin.x + ((square - side) * 0.5F),
                       squareMin.y + ((square - side) * 0.5F));
  draw_item_look(look, ImRect(lookMin, ImVec2(lookMin.x + side, lookMin.y + side)),
                 theme_color_u32(tokens.icon));
  const ImVec2 size = ImGui::CalcTextSize(name);
  const float textY = squareMin.y + square + editor_px(4.0F);
  const float left = min.x + editor_px(4.0F);
  const float right = min.x + width - editor_px(4.0F);
  const float textX = std::max(left, min.x + ((width - size.x) * 0.5F));
  ImGui::RenderTextEllipsis(list, ImVec2(textX, textY),
                            ImVec2(right, textY + size.y), right, name, nullptr,
                            &size);
  ImGui::LogRenderedText(&min, name);
  if (hovered && (size.x > (right - left))) {
    ImGui::SetTooltip("%s", name);
  }
  return clicked;
}

/// Draws a folder or asset as a list row or, in the grid view, a tile;
/// true when clicked. A double-click is the caller's to read.
bool browser_item(const char *name, bool selected, const ItemLook &look,
                  bool grid, bool first) noexcept;

/// The square a row's symbol or thumbnail fills, inset at the row's left
/// so it sits inside the row's pill.
ImRect row_symbol_rect() noexcept {
  const ImVec2 min = ImGui::GetItemRectMin();
  const float height = ImGui::GetItemRectSize().y;
  const float side = ImGui::GetFontSize();
  const ImVec2 at(min.x + row_inset(), min.y + ((height - side) * 0.5F));
  return ImRect(at, ImVec2(at.x + side, at.y + side));
}

bool browser_item(const char *name, bool selected, const ItemLook &look,
                  bool grid, bool first) noexcept {
  if (grid) {
    return grid_tile(name, selected, look, first);
  }
  const bool clicked = list_row(name, selected);
  const ImU32 ink =
      (look.thumbnail != 0U) ? IM_COL32_WHITE
                             : row_ink(selected, current_theme_tokens().icon);
  draw_item_look(look, row_symbol_rect(), ink);
  return clicked;
}

/// Whether the item just drawn was double-clicked.
bool item_double_clicked() noexcept {
  return ImGui::IsItemHovered() &&
         ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
}

/// Draws one folder row in the folder-scoped view; a click selects it, so
/// its import settings show below, double-click navigates into it
/// (recorded in the back/forward history), and its menu opens it or
/// creates inside it.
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
    // Selected, as an asset is, so the panel shows its import settings.
    std::snprintf(editor_session().selectedAssetPath,
                  sizeof(editor_session().selectedAssetPath), "%s",
                  folderOsPath);
  }
  if (ImGui::BeginPopupContextItem()) {
    if (ImGui::MenuItem("Open")) {
      content_browser_navigate(folderOsPath);
    }
    draw_create_menu(folderOsPath);
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

/// Draws one asset row: its type's symbol, or its thumbnail when cooked,
/// then its name, a drag source for meshes (preserving the pinned
/// ASSET_VIRTUAL_PATH viewport-drop contract), single-click select,
/// double-click typed Open, and the context menu. A search result also
/// names the folder it lives in, quieter, since results come from every
/// folder at once.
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
    ImGui::SetItemTooltip("%s\n%s", entry.name, where);
    return;
  }
  const ImRect icon = row_symbol_rect();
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

void draw_asset_row(const AssetIndexEntry &entry, bool showFolder, bool grid,
                    bool first) noexcept {
  ImGui::PushID(entry.osPath);
  const bool isSelected =
      std::strcmp(editor_session().selectedAssetPath, entry.osPath) == 0;
  ItemLook look{};
  look.symbol = asset_type_symbol(entry.kind);
  look.thumbnail = entry.hasThumbnail
                       ? imgui_texture_id(load_thumbnail_texture(entry.osPath))
                       : 0U;
  // Display only: an overlong name truncates; the item keeps its identity
  // through entry.osPath.
  const bool clicked = browser_item(entry.name, isSelected, look, grid, first);
  if (item_double_clicked()) {
    static_cast<void>(execute_asset_open(entry));
  } else if (clicked) {
    std::snprintf(editor_session().selectedAssetPath,
                  sizeof(editor_session().selectedAssetPath), "%s",
                  entry.osPath);
  }
  if (showFolder) {
    draw_result_folder(entry, isSelected, grid);
  }

  // A prefab, mesh or model drags into the Scene view or the Entities
  // panel to place it.
  asset_place_drag_source(entry);

  draw_context_menu(entry);
  ImGui::PopID();
}

/// The type filter's popup: a checkbox per asset type, and All. Toggling
/// one mutates and persists the session's browser filter mask (an
/// infrequent user action, not a per-frame write).
void draw_type_filters(ContentBrowserState &browser) noexcept {
  bool all = browser.filter.typeMask == kAssetKindMaskAll;
  if (ImGui::Checkbox("All types", &all) && all) {
    browser.filter.typeMask = kAssetKindMaskAll;
    content_browser_state_persist();
  }
  ImGui::Separator();
  for (std::size_t i = 0U; i < std::size(kFilterKinds); ++i) {
    const content::AssetTypeTag kind = kFilterKinds[i];
    bool enabled = (browser.filter.typeMask & asset_kind_bit(kind)) != 0U;
    ImGui::PushID(static_cast<int>(i));
    symbol_item(asset_type_symbol(kind), ImGui::GetFontSize(),
                theme_color_u32(current_theme_tokens().icon));
    ImGui::SameLine();
    if (ImGui::Checkbox(content::asset_type_label(kind), &enabled)) {
      if (enabled) {
        browser.filter.typeMask |= asset_kind_bit(kind);
      } else {
        browser.filter.typeMask &= ~asset_kind_bit(kind);
      }
      content_browser_state_persist();
    }
    ImGui::PopID();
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

/// The type filter button over the asset type list, on while a type is
/// hidden, then Refresh. The index notices no change made outside the
/// editor, so Refresh stays a visible button as well as a menu item.
void draw_filter_and_refresh(ContentBrowserState &browser) noexcept {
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
  ImGui::SameLine(0.0F, editor_px(2.0F));
  if (symbol_button(view)) {
    browser.gridView = !browser.gridView;
  }
  SymbolButton refresh{};
  refresh.id = "##refresh";
  refresh.symbol = Symbol::Loop;
  refresh.tooltip = "Refresh: index the project's files again";
  ImGui::SameLine(0.0F, editor_px(2.0F));
  if (symbol_button(refresh)) {
    static_cast<void>(rebuild_asset_index());
  }
}

/// The panel's toolbar row: back and forward, where you are, the search
/// field filling what the row leaves, the type filter and Refresh. On a
/// row too narrow for the search after the path, the search and the rest
/// take the next line.
void draw_toolbar(ContentBrowserState &browser) noexcept {
  draw_history_buttons();
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  draw_breadcrumb(browser);
  const float tail = ImGui::GetStyle().ItemSpacing.x +
                     (ImGui::GetFrameHeight() * 3.0F) + editor_px(4.0F);
  ImGui::SameLine();
  if (ImGui::GetContentRegionAvail().x < (editor_px(140.0F) + tail)) {
    ImGui::NewLine();
  }
  char query[sizeof(browser.filter.query)] = {};
  std::snprintf(query, sizeof(query), "%s", browser.filter.query);
  if (search_field("##content_browser_search",
                   "Search the project (l:label)", query, sizeof(query),
                   ImGui::GetContentRegionAvail().x - tail)) {
    std::snprintf(browser.filter.query, sizeof(browser.filter.query), "%s",
                  query);
  }
  draw_filter_and_refresh(browser);
}

/// The folder's subfolders, then its assets, or a search's matches from
/// every folder. Both caches recompute only when the filter, the folder
/// or the index generation changed since their last apply.
void draw_asset_rows(ContentBrowserState &browser) noexcept {
  refresh_asset_filter_cache(browser.filter, &browser.filterCache);
  const bool searching = browser.filter.query[0] != '\0';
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
    if (entry != nullptr) {
      draw_asset_row(*entry, searching, grid, first);
      first = false;
    }
  }
  if (!grid) {
    end_rows();
  }
  if (searching && browser.filterCache.matches.empty()) {
    ImGui::TextDisabled("No assets match \"%s\"", browser.filter.query);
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
    if (ImGui::MenuItem("Refresh")) {
      static_cast<void>(rebuild_asset_index());
    }
    ImGui::EndPopup();
  }
}

/// The selected asset's path, thumbnail and details under the list.
void draw_selected_asset_footer() noexcept {
  const char *selected = editor_session().selectedAssetPath;
  if (selected[0] == '\0') {
    return;
  }
  ImGui::Separator();
  ImGui::TextWrapped("Selected: %s", selected);
  const std::uint64_t thumbTex =
      imgui_texture_id(load_thumbnail_texture(selected));
  if (thumbTex != 0U) {
    ImGui::Image(static_cast<ImTextureID>(thumbTex),
                 ImVec2(editor_px(64.0F), editor_px(64.0F)));
  }
  draw_selected_asset_details(selected);
}

} // namespace

void draw_asset_browser_panel() noexcept {
  // The window itself never scrolls: the toolbar stays put and what is
  // under it scrolls in the region that fills the rest.
  if (!ImGui::Begin(kAssetsWindow, nullptr,
                    ImGuiWindowFlags_NoScrollbar |
                        ImGuiWindowFlags_NoScrollWithMouse)) {
    ImGui::End();
    return;
  }
  // Cold: only runs once per process (or on the explicit Refresh button),
  // never per frame.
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
  draw_selected_asset_footer();
  ImGui::EndChild();
  draw_new_asset_prompt();
  draw_find_usages_popup();
  ImGui::End();
}

} // namespace engine::editor
