// Implements what the Inspector shows for a selected asset or folder: a
// header with its icon, name, type and project path, its labels, the
// Import Settings over its .meta (or a folder's), which saves an edit at
// once, the Reimport of a source the asset packer cooks, and a model's
// recorded Contents.

#include "editor_panels_asset_details.h"

#include "editor_asset_index.h"
#include "editor_asset_labels.h"
#include "editor_entity_symbol.h"
#include "editor_import_contents.h"
#include "editor_import_settings.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <cstdint>
#include <cstdio>
#include <expected>

#include "editor_facet_controls.h"
#include "editor_facet_combos.h"
#include "editor_facet_properties.h"
#include "editor_inspector_widgets.h"
#include "editor_session.h"
#include "editor_symbols.h"
#include "editor_theme.h"
#include "engine/content/asset_import_settings.h"
#include "engine/content/asset_metadata.h"
#include "engine/content/asset_type_table.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::editor {

namespace {

/// A yes-or-no property row: `label`, then a switch at the row's end.
bool switch_row(const char *label, bool *on) noexcept {
  begin_property(label);
  const bool changed = toggle_switch(kPropertyValueId, on);
  end_property();
  return changed;
}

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
  begin_card();
  changed |= inspector_combo("Color Space", &colorSpace, colorSpaceLabels, 3);
  changed |= switch_row("Generate Mip Maps", &edited.generateMips);
  changed |= inspector_combo("Filter", &filter, filterLabels, 2);
  changed |= inspector_combo("Wrap", &wrap, wrapLabels, 2);
  end_card();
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
  begin_card();
  begin_property("Sample Rate");
  if (begin_combo(kPropertyValueId, preview)) {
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
  end_property();
  changed |= switch_row("Force To Mono", &edited.forceMono);
  end_card();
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
  std::int32_t meshIndex = edited.meshIndex;
  std::int32_t primitiveIndex = edited.primitiveIndex;
  int upAxis = static_cast<int>(edited.upAxis);

  bool changed = false;
  begin_card();
  changed |= inspector_input_int("Mesh Index", &meshIndex);
  changed |= inspector_input_int("Primitive Index", &primitiveIndex);
  changed |= inspector_drag_float("Scale Factor", &edited.scaleFactor, 0.01F,
                                  0.001F, 1000.0F, "%.6g");
  const char *axisLabels[] = {"X", "Y", "Z"};
  if ((upAxis >= 0) && (upAxis <= 2)) {
    changed |= inspector_combo("Up Axis", &upAxis, axisLabels, 3);
  }
  changed |= switch_row("Generate Normals", &edited.generateNormals);
  changed |= switch_row("Import All Primitives", &edited.importAllPrimitives);
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Cook every other mesh and primitive of the file too, "
                      "each as a .mesh sub-asset beside the selected one, "
                      "and a .prefab of its node hierarchy to place the "
                      "whole model.");
  }
  changed |= switch_row("Primitives As Sections", &edited.primitivesAsSections);
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Cook all of a mesh's primitives into one .mesh, a "
                      "section each with its own material slot, and each "
                      "of its materials into a .mat, instead of one "
                      "primitive per .mesh.");
  }
  end_card();

  if (!changed) {
    return;
  }

  edited.meshIndex = (meshIndex < 0) ? 0 : meshIndex;
  edited.primitiveIndex = (primitiveIndex < 0) ? 0 : primitiveIndex;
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

/// Whether a folder sets one type's settings, as a switch on its own card.
bool folder_switch(const char *label, bool *on) noexcept {
  begin_card();
  const bool changed = switch_row(label, on);
  end_card();
  return changed;
}

/// Draws a folder's import settings: for each type, whether the folder
/// sets it for the assets below it, and if so the block it sets. A folder
/// with no sidecar is offered one.
void draw_folder_import_settings(const char *folderPath) noexcept {
  const ImportSettingsDocument *doc = import_settings_for_asset(folderPath);
  if (doc == nullptr) {
    return;
  }
  if (!section_header("Folder Import Settings", Symbol::Folder)) {
    return;
  }
  switch (doc->state) {
  case ImportSettingsDocument::State::Missing:
    ImGui::TextDisabled("This folder has no .meta yet.");
    if (dashed_button("Add Folder Import Settings")) {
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
  if (folder_switch("Mesh Settings", &setMesh)) {
    report_settings_save(
        setMesh
            ? save_import_settings(folderPath, content::MeshImportSettings{})
            : clear_import_settings(folderPath,
                                    content::ImportSettingsKind::Mesh));
  } else if (settings.hasSettings) {
    draw_mesh_import_settings(folderPath, settings.settings);
  }
  ImGui::PopID();

  ImGui::PushID("texture");
  bool setTexture = settings.hasTextureSettings;
  if (folder_switch("Texture Settings", &setTexture)) {
    report_settings_save(
        setTexture
            ? save_import_settings(folderPath, content::TextureImportSettings{})
            : clear_import_settings(folderPath,
                                    content::ImportSettingsKind::Texture));
  } else if (settings.hasTextureSettings) {
    draw_texture_import_settings(folderPath, settings.textureSettings);
  }
  ImGui::PopID();

  ImGui::PushID("audio");
  bool setAudio = settings.hasAudioSettings;
  if (folder_switch("Audio Settings", &setAudio)) {
    report_settings_save(
        setAudio
            ? save_import_settings(folderPath, content::AudioImportSettings{})
            : clear_import_settings(folderPath,
                                    content::ImportSettingsKind::Audio));
  } else if (settings.hasAudioSettings) {
    draw_audio_import_settings(folderPath, settings.audioSettings);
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
    ImGui::TextDisabled("This asset's own settings.");
    if (ImGui::Button("Revert to Inherited",
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0F))) {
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

/// The header's badge: the asset's thumbnail, or its type's symbol on a
/// raised rounded square, `side` pixels, at the cursor.
void draw_asset_badge(const char *assetPath, Symbol symbol,
                      float side) noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(side, side));
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ThemeTokens &t = current_theme_tokens();
  const float rounding = ImGui::GetStyle().FrameRounding;
  const ImVec2 max(min.x + side, min.y + side);
  list->AddRectFilled(min, max, theme_color_u32(t.raised), rounding);
  const std::uint64_t thumbnail =
      imgui_texture_id(load_thumbnail_texture(assetPath));
  if (thumbnail != 0U) {
    list->AddImageRounded(static_cast<ImTextureID>(thumbnail), min, max,
                          ImVec2(0.0F, 0.0F), ImVec2(1.0F, 1.0F),
                          IM_COL32_WHITE, rounding);
  } else {
    const float glyph = side * 0.5F;
    draw_symbol(list, symbol,
                ImVec2(min.x + ((side - glyph) * 0.5F),
                       min.y + ((side - glyph) * 0.5F)),
                glyph, theme_color_u32(t.icon));
  }
  list->AddRect(min, max, theme_color_u32(t.hairline), rounding);
}

/// The Inspector's header for an asset, laid out as an entity's: a badge,
/// then the file name in the title face over its type and its path in
/// the project ("assets/props/crate.mesh"), never the disk path.
void draw_asset_header(const char *assetPath, bool folder) noexcept {
  const content::AssetTypeTag tag = content::classify_asset_path(assetPath).tag;
  const float frame = ImGui::GetFrameHeight();
  draw_asset_badge(assetPath, folder ? Symbol::Folder : asset_type_symbol(tag),
                   (frame * 2.0F) - editor_px(4.0F));
  ImGui::SameLine();
  ImGui::BeginGroup();
  const char *name = assetPath;
  for (const char *at = assetPath; *at != '\0'; ++at) {
    if ((*at == '/') || (*at == '\\')) {
      name = at + 1;
    }
  }
  push_title_font(1.15F);
  ImGui::TextUnformatted(name);
  pop_title_font();
  char project[512] = {};
  if (!asset_virtual_path(assetPath, project, sizeof(project))) {
    project[0] = '\0';
  }
  ImGui::TextDisabled("%s", folder ? "Folder" : content::asset_type_label(tag));
  ImGui::TextDisabled("%s", project);
  ImGui::EndGroup();
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
}

/// Draws a cooked source's Reimport button, which cooks it again with its
/// settings as saved, and why its last reimport failed when it did. The
/// queue runs the cook, and what is loaded from it reloads
/// (editor_reimport.h).
void draw_reimport_row(const char *assetPath) noexcept {
  ReimportQueue &queue = editor_session().reimport;
  const ReimportJob *job = queue.latest_for(assetPath);
  const bool busy = (job != nullptr) && ((job->state == ReimportState::Queued) ||
                                         (job->state == ReimportState::Running));
  ImGui::BeginDisabled(busy);
  if (ImGui::Button(busy ? "Reimporting..." : "Reimport",
                    ImVec2(ImGui::GetContentRegionAvail().x, 0.0F))) {
    const std::expected<std::uint32_t, ReimportRefusal> id =
        queue.request(assetPath);
    if (!id.has_value()) {
      char message[256] = {};
      std::snprintf(message, sizeof(message), "reimport refused: %s",
                    reimport_refusal_text(id.error()));
      core::log_message(core::LogLevel::Error, "editor.reimport", message);
    }
  }
  ImGui::EndDisabled();
  if ((job != nullptr) && (job->state == ReimportState::Failed)) {
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Last reimport failed: %s", job->message);
    ImGui::PopTextWrapPos();
  }
}

} // namespace

void draw_asset_inspector(const char *assetPath) noexcept {
  if ((assetPath == nullptr) || (assetPath[0] == '\0')) {
    return;
  }
  const bool folder = core::os_directory_exists(assetPath);
  draw_asset_header(assetPath, folder);
  draw_import_settings_inspector(assetPath);
  const content::AssetClassification classification =
      content::classify_asset_path(assetPath);
  if (is_reimportable(assetPath)) {
    draw_reimport_row(assetPath);
  }
  if (classification.source &&
      (classification.tag == content::AssetTypeTag::Mesh)) {
    draw_source_contents(assetPath);
  }
  // Last, as Unity's Asset Labels sit at the Inspector's foot.
  draw_asset_labels_row(assetPath);
}

} // namespace engine::editor
