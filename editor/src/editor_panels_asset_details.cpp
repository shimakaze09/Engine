// Implements what the Inspector shows for a selected asset or folder: a
// header with its picture, name, type and project path, what can be done
// with it (open it, place it or hear it, and reimport a source the asset
// packer cooks), the Import Settings over its .meta (or a folder's), which
// saves an edit at once, a model's recorded Contents and its labels.

#include "editor_panels_asset_details.h"

#include "editor_asset_index.h"
#include "editor_asset_labels.h"
#include "editor_asset_place.h"
#include "editor_audio_preview.h"
#include "editor_commands.h"
#include "editor_entity_symbol.h"
#include "editor_import_contents.h"
#include "editor_import_settings.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>

#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_inspector_widgets.h"
#include "editor_reference_pickers.h"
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

/// Reports a failed sidecar edit; the file on disk is as it was.
void report_settings_save(bool saved) noexcept {
  if (!saved) {
    core::log_message(core::LogLevel::Error, "editor",
                      "import settings save failed — the .meta on disk is "
                      "unchanged");
  }
}

/// Draws the rows of a texture source's import settings and saves an edit
/// at once: the texture loader reads them, and a saved sidecar reloads the
/// texture.
void draw_texture_import_settings(
    const char *assetPath, const content::TextureImportSettings &current) {
  content::TextureImportSettings edited = current;
  int colorSpace = static_cast<int>(edited.colorSpace);
  int filter = static_cast<int>(edited.filter);
  int wrap = static_cast<int>(edited.wrap);
  const char *colorSpaceLabels[] = {"Auto (by material slot)", "sRGB (color)",
                                    "Linear (data)"};
  const char *filterLabels[] = {"Linear", "Nearest (pixel art)"};
  const char *wrapLabels[] = {"Repeat", "Clamp"};
  bool changed =
      inspector_combo("Color Space", &colorSpace, colorSpaceLabels, 3);
  explain_row("Whether the file holds colors or data. Auto lets the material "
              "decide: colors for Albedo and Emissive, data for the rest.");
  changed |= switch_row("Generate Mip Maps", &edited.generateMips);
  explain_row("Keeps smaller copies to draw it with far away, so that it does "
              "not shimmer.");
  changed |= inspector_combo("Filter", &filter, filterLabels, 2);
  explain_row("How it looks up close: Linear blends its pixels, Nearest keeps "
              "them square.");
  changed |= inspector_combo("Wrap", &wrap, wrapLabels, 2);
  explain_row("What is past its edges: Repeat tiles the picture, Clamp "
              "stretches its edge.");
  if (!changed) {
    return;
  }
  edited.colorSpace =
      static_cast<content::TextureColorSpaceSetting>(colorSpace);
  edited.filter = static_cast<content::TextureFilterSetting>(filter);
  edited.wrap = static_cast<content::TextureWrapSetting>(wrap);
  report_settings_save(save_import_settings(assetPath, edited));
}

/// Draws the rows of a sound source's settings, as Unity's AudioImporter:
/// the rate it is resampled to and Force To Mono. They apply to a sound
/// load_sound decodes; play_music streams the file as it is.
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
  begin_property("Sample Rate");
  cap_value_width(kChoiceWidth);
  if (begin_combo(kPropertyValueId, preview)) {
    for (const std::uint32_t rate : kRates) {
      char label[48] = {};
      if (rate == 0U) {
        std::snprintf(label, sizeof(label), "Preserve (file's own)");
      } else {
        std::snprintf(label, sizeof(label), "%u Hz",
                      static_cast<unsigned>(rate));
      }
      if (choice_item(label, rate == edited.sampleRate) &&
          (rate != edited.sampleRate)) {
        edited.sampleRate = rate;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  end_property();
  explain_row("How finely the sound is kept: a lower rate takes less memory "
              "and loses the high notes. Music plays the file as it is.");
  changed |= switch_row("Force To Mono", &edited.forceMono);
  explain_row("Mixes a stereo file into one channel: it takes half the "
              "memory, and in the world is heard from one point.");
  if (changed) {
    report_settings_save(save_import_settings(assetPath, edited));
  }
}

/// Draws the rows of a mesh source's settings, which its cook reads, and
/// saves an edit when it ends.
void draw_mesh_import_settings(const char *path,
                               const content::MeshImportSettings &current) {
  content::MeshImportSettings edited = current;
  std::int32_t meshIndex = edited.meshIndex;
  std::int32_t primitiveIndex = edited.primitiveIndex;
  int upAxis = static_cast<int>(edited.upAxis);

  bool changed = inspector_saved_index("Mesh Index", &meshIndex);
  explain_row("Which of the file's meshes to cook, counting from 0.");
  ImGui::BeginDisabled(edited.primitivesAsSections);
  changed |= inspector_saved_index("Primitive Index", &primitiveIndex);
  ImGui::EndDisabled();
  explain_row("Which of that mesh's primitives to cook, counting from 0.",
              edited.primitivesAsSections
                  ? "To use it, turn off Primitives As Sections."
                  : nullptr);
  changed |= inspector_saved_float("Scale Factor", &edited.scaleFactor,
                                   DragRange{0.01F, 0.001F, 1000.0F}, "%.6g");
  explain_row("How much the model is scaled as it is cooked: 0.01 turns "
              "centimeters into meters.");
  const char *axisLabels[] = {"X", "Y", "Z"};
  if ((upAxis >= 0) && (upAxis <= 2)) {
    changed |= inspector_combo("Up Axis", &upAxis, axisLabels, 3);
    explain_row("Which of the file's axes points up. A model with a skeleton "
                "has to be exported with Y up.");
  }
  changed |= switch_row("Generate Normals", &edited.generateNormals);
  explain_row("Works out which way each surface faces from its shape, in "
              "place of the file's own; a file without them needs it.");
  changed |= switch_row("Import All Primitives", &edited.importAllPrimitives);
  explain_row("Cooks every other mesh and primitive of the file too, each as "
              "a .mesh beside the selected one, and a .prefab of its node "
              "hierarchy to place the whole model.");
  changed |= switch_row("Primitives As Sections", &edited.primitivesAsSections);
  explain_row("Cooks all of a mesh's primitives into one .mesh, each a "
              "section with a material slot of its own, and each of its "
              "materials into a .mat.");
  if (!changed) {
    return;
  }

  edited.meshIndex = (meshIndex < 0) ? 0 : meshIndex;
  edited.primitiveIndex = (primitiveIndex < 0) ? 0 : primitiveIndex;
  edited.upAxis = static_cast<std::int32_t>(upAxis);
  if (edited.scaleFactor < 0.001F) {
    edited.scaleFactor = 0.001F;
  }

  report_settings_save(save_import_settings(path, edited));
}

/// Says why the sidecar beside this `owner`, an "asset" or a "folder",
/// gives no settings to show.
void draw_settings_problem(ImportSettingsDocument::State state,
                           const char *owner) noexcept {
  if (state == ImportSettingsDocument::State::Missing) {
    // A folder without one is offered it, so this is an asset's.
    quiet_note("Not imported yet: this file has no .meta beside it. Refresh "
               "in the Assets panel gives it one.");
    return;
  }
  const char *problem = (state == ImportSettingsDocument::State::Unreadable)
                            ? "could not be read"
                            : "is malformed";
  char note[128] = {};
  std::snprintf(note, sizeof(note),
                "The .meta file beside this %s %s, so its import settings "
                "are unknown.",
                owner, problem);
  quiet_note(note);
}

/// One type's settings on a folder, on a card: a switch for whether the
/// folder sets them for the assets below it, and under it their rows, which
/// `draw` draws, while it does.
template <typename Settings>
void draw_folder_block(const char *folderPath, const char *label,
                       content::ImportSettingsKind kind, bool has,
                       const Settings &current,
                       void (*draw)(const char *, const Settings &)) noexcept {
  ImGui::PushID(label);
  bool set = has;
  begin_card();
  const bool changed = switch_row(label, &set);
  if (has) {
    draw(folderPath, current);
  }
  end_card();
  if (changed) {
    report_settings_save(set ? save_import_settings(folderPath, Settings{})
                             : clear_import_settings(folderPath, kind));
  }
  ImGui::PopID();
}

/// Draws a folder's import settings: for each type, whether the folder
/// sets it for the assets below it, and if so the block it sets. A folder
/// with no sidecar is offered one.
void draw_folder_import_settings(const char *folderPath) noexcept {
  const ImportSettingsDocument *doc = import_settings_for_asset(folderPath);
  if ((doc == nullptr) ||
      !section_header("Folder Import Settings", Symbol::Folder)) {
    return;
  }
  if (doc->state == ImportSettingsDocument::State::Missing) {
    quiet_note("This folder sets nothing for the assets below it.");
    if (dashed_button("Add Folder Import Settings")) {
      report_settings_save(give_folder_import_settings(folderPath));
    }
    return;
  }
  if (doc->state != ImportSettingsDocument::State::Valid) {
    draw_settings_problem(doc->state, "folder");
    return;
  }
  if (!doc->folder) {
    quiet_note("The .meta file beside this folder is not a folder's.");
    return;
  }
  quiet_note("For the assets below this folder that have no settings of "
             "their own. A nearer folder's win.");
  // Copies: a save below invalidates the document this frame.
  const ImportSettingsDocument settings = *doc;
  draw_folder_block(folderPath, "Mesh Settings",
                    content::ImportSettingsKind::Mesh, settings.hasSettings,
                    settings.settings, &draw_mesh_import_settings);
  draw_folder_block(folderPath, "Texture Settings",
                    content::ImportSettingsKind::Texture,
                    settings.hasTextureSettings, settings.textureSettings,
                    &draw_texture_import_settings);
  draw_folder_block(folderPath, "Audio Settings",
                    content::ImportSettingsKind::Audio,
                    settings.hasAudioSettings, settings.audioSettings,
                    &draw_audio_import_settings);
}

/// Says where the settings below come from: the asset, a folder above it or
/// the defaults.
void draw_settings_origin(
    const content::ResolvedImportSettings &resolved) noexcept {
  if (resolved.origin == content::ImportSettingsOrigin::Asset) {
    quiet_note("This asset's own settings.");
    return;
  }
  if (resolved.origin == content::ImportSettingsOrigin::Defaults) {
    quiet_note("The defaults. An edit gives this asset its own.");
    return;
  }
  char folder[kMaxAssetIndexPath] = {};
  const bool inProject =
      asset_virtual_path(resolved.folder, folder, sizeof(folder));
  char note[content::ResolvedImportSettings::kMaxFolderPath + 96U] = {};
  std::snprintf(note, sizeof(note),
                "From the folder %s. An edit gives this asset its own.",
                inProject ? folder : resolved.folder);
  quiet_note(note);
}

/// Draws the settings of `kind` that apply to the asset, on a card.
void draw_settings_block(
    const char *assetPath, content::ImportSettingsKind kind,
    const content::ResolvedImportSettings &resolved) noexcept {
  begin_card();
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
  end_card();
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
void draw_import_settings_inspector(const char *assetPath,
                                    bool folder) noexcept {
  if (folder) {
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
  if ((doc == nullptr) || !section_header("Import Settings", Symbol::Gear)) {
    return;
  }
  if (doc->state != ImportSettingsDocument::State::Valid) {
    draw_settings_problem(doc->state, "asset");
    return;
  }
  // Copied: a save below invalidates the document this frame.
  const content::ResolvedImportSettings resolved = doc->resolved;
  if (!doc->resolvedReadable) {
    char note[content::ResolvedImportSettings::kMaxFolderPath + 96U] = {};
    std::snprintf(note, sizeof(note),
                  "The .meta file of %s will not read, so this asset's "
                  "settings are unknown; repair it.",
                  resolved.unreadable);
    quiet_note(note);
    return;
  }
  draw_settings_origin(resolved);
  draw_settings_block(assetPath, kind, resolved);
  if (kind == content::ImportSettingsKind::Audio) {
    quiet_note("Used the next time the sound loads.");
  }
  if ((resolved.origin == content::ImportSettingsOrigin::Asset) &&
      ImGui::Button("Revert to Inherited")) {
    report_settings_save(clear_import_settings(assetPath, kind));
  }
}

/// The asset's picture in a rounded square at `min`, `side` pixels wide:
/// its thumbnail, or its type's symbol.
void draw_asset_badge(ImVec2 min, float side, std::uint64_t picture,
                      Symbol symbol) noexcept {
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ThemeTokens &t = current_theme_tokens();
  const float rounding = ImGui::GetStyle().FrameRounding;
  const ImVec2 max(min.x + side, min.y + side);
  list->AddRectFilled(min, max, theme_color_u32(t.raised), rounding);
  if (picture != 0U) {
    list->AddImageRounded(static_cast<ImTextureID>(picture), min, max,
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

/// The Inspector's header for an asset, laid out as an entity's: its
/// picture, then the file name in the title face over its type and its path
/// in the project ("assets/props/crate.mesh"), never the disk path. A line
/// too long for the panel is cut, and the whole path shows on hover.
void draw_asset_header(const char *assetPath, const AssetIndexEntry *entry,
                       bool folder) noexcept {
  constexpr float kNameScale = 1.15F;
  const content::AssetTypeTag tag = content::classify_asset_path(assetPath).tag;
  char project[kMaxAssetIndexPath] = {};
  if (!asset_virtual_path(assetPath, project, sizeof(project))) {
    // Display only; an asset outside the project has no path in it.
    std::snprintf(project, sizeof(project), "%s", assetPath);
  }
  const float line = ImGui::GetFontSize();
  const float gap = editor_px(3.0F);
  const float side = (line * (kNameScale + 2.0F)) + (gap * 2.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  ImGui::Dummy(ImVec2(std::max(width, side), side));
  show_item_tooltip("%s", project);
  draw_asset_badge(at, side, (entry != nullptr) ? asset_picture(*entry) : 0U,
                   folder ? Symbol::Folder : asset_type_symbol(tag));
  const ThemeTokens &tokens = current_theme_tokens();
  const float x = at.x + side + editor_px(10.0F);
  const float right = at.x + width;
  float y = at.y;
  push_title_font(kNameScale);
  static_cast<void>(draw_cut_text(path_leaf(project), nullptr, ImVec2(x, y),
                                  right, theme_color_vec4(tokens.text)));
  pop_title_font();
  y += (line * kNameScale) + gap;
  static_cast<void>(draw_cut_text(
      folder ? "Folder" : content::asset_type_label(tag), nullptr, ImVec2(x, y),
      right, theme_color_vec4(tokens.textSecondary)));
  static_cast<void>(draw_cut_text(project, nullptr, ImVec2(x, y + line + gap),
                                  right,
                                  theme_color_vec4(tokens.textTertiary)));
}

/// Plays the sound at `assetPath` once, or stops it while it sounds.
void draw_sound_button(const char *assetPath) noexcept {
  char project[kMaxAssetIndexPath] = {};
  const bool inProject =
      asset_virtual_path(assetPath, project, sizeof(project));
  if (inProject && (std::strcmp(sound_preview_path(), project) == 0)) {
    if (ImGui::Button("Stop")) {
      stop_audio_preview();
    }
    return;
  }
  const bool ready = inProject && world_is_editable();
  ImGui::BeginDisabled(!ready);
  if (ImGui::Button("Preview")) {
    static_cast<void>(start_sound_preview(project));
  }
  ImGui::EndDisabled();
  show_item_tooltip(world_is_editable() ? "Plays the sound once"
                                        : "Stop Play to hear it here");
}

/// What the asset is for, as its menu in the Assets panel offers it: Open
/// for a scene or one with its own editor, Place in Scene for a prefab, a
/// mesh or a model; and Preview for a sound. Returns whether it drew a
/// button.
bool draw_use_button(const char *assetPath,
                     const AssetIndexEntry &entry) noexcept {
  if (entry.kind == content::AssetTypeTag::Audio) {
    draw_sound_button(assetPath);
    return true;
  }
  if (asset_opens(entry.kind, entry.isSource)) {
    if (ImGui::Button("Open")) {
      static_cast<void>(execute_asset_open(entry));
    }
    return true;
  }
  if (!asset_entry_is_placeable(entry)) {
    return false;
  }
  const bool editable = world_is_editable();
  ImGui::BeginDisabled(!editable);
  if (ImGui::Button("Place in Scene")) {
    static_cast<void>(execute_asset_place(entry));
  }
  ImGui::EndDisabled();
  show_item_tooltip(editable ? "Puts one on the ground where the Scene "
                               "camera looks"
                             : "Stop Play to edit the scene");
  return true;
}

/// Draws a cooked source's Reimport button, which cooks it again, with its
/// settings as saved where its kind has any. The queue runs the cook, and what
/// is loaded from it reloads (editor_reimport.h).
void draw_reimport_button(const char *assetPath,
                          const ReimportJob *job) noexcept {
  // What the editor runs by itself for a source that was imported before is
  // mostly over at once, with nothing to do.
  const bool busy = (job != nullptr) &&
                    (job->purpose != ReimportPurpose::Update) &&
                    ((job->state == ReimportState::Queued) ||
                     (job->state == ReimportState::Running));
  ImGui::BeginDisabled(busy);
  const bool importing = busy && (job->purpose == ReimportPurpose::Import);
  const bool pressed = ImGui::Button(importing ? "Importing..."
                                     : busy    ? "Reimporting..."
                                               : "Reimport");
  ImGui::EndDisabled();
  const bool configured = content::import_settings_kind(
                              content::classify_asset_path(assetPath).tag) !=
                          content::ImportSettingsKind::None;
  show_item_tooltip("%s", configured
                              ? "Cooks the file again with the settings below"
                              : "Cooks the file again");
  if (!pressed) {
    return;
  }
  const std::expected<std::uint32_t, ReimportRefusal> id =
      editor_session().reimport.request(assetPath);
  if (!id.has_value()) {
    char message[256] = {};
    std::snprintf(message, sizeof(message), "reimport refused: %s",
                  reimport_refusal_text(id.error()));
    core::log_message(core::LogLevel::Error, "editor.reimport", message);
  }
}

/// Says why the source's last cook failed, when it did: `job`, the newest one
/// the queue still holds, or else the import the editor started by itself.
void draw_cook_failure(const ReimportJob *job,
                       const AssetIndexEntry *entry) noexcept {
  const AssetImports &imports = editor_session().imports;
  const char *why = nullptr;
  bool again = false;
  if (job != nullptr) {
    why = (job->state == ReimportState::Failed) ? job->message : nullptr;
    again = job->purpose != ReimportPurpose::Import;
  } else if (entry != nullptr) {
    why = imports.failure(entry->virtualPath);
    again = imports.failed_again(entry->virtualPath);
  }
  if (why == nullptr) {
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Danger));
  ImGui::TextWrapped(
      again ? "The last reimport failed: %s" : "Not imported: %s", why);
  ImGui::PopStyleColor();
}

/// The row of what can be done with the asset, and under it why its last
/// cook failed when it did.
void draw_asset_actions(const char *assetPath,
                        const AssetIndexEntry *entry) noexcept {
  const bool cooked = is_reimportable(assetPath);
  const bool used = (entry != nullptr) && draw_use_button(assetPath, *entry);
  if (!cooked) {
    return;
  }
  if (used) {
    ImGui::SameLine();
  }
  const ReimportJob *job = editor_session().reimport.latest_for(assetPath);
  draw_reimport_button(assetPath, job);
  draw_cook_failure(job, entry);
}

} // namespace

void draw_asset_inspector(const char *assetPath) noexcept {
  if ((assetPath == nullptr) || (assetPath[0] == '\0')) {
    return;
  }
  const bool folder = core::os_directory_exists(assetPath);
  const AssetIndexEntry *entry = asset_index_listed(assetPath);
  draw_asset_header(assetPath, entry, folder);
  ImGui::Dummy(ImVec2(0.0F, editor_px(2.0F)));
  if (!folder) {
    draw_asset_actions(assetPath, entry);
  }
  draw_import_settings_inspector(assetPath, folder);
  const content::AssetClassification classification =
      content::classify_asset_path(assetPath);
  if (classification.source &&
      (classification.tag == content::AssetTypeTag::Mesh)) {
    draw_source_contents(assetPath);
  }
  // Last, as Unity's Asset Labels sit at the Inspector's foot.
  draw_asset_labels_row(assetPath);
}

} // namespace engine::editor
