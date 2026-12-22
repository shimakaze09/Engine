// Implements asset labels in the editor: the sidecar read-modify-write, the
// follow-up to the index and the catalog, and the label row.

#include "editor_asset_labels.h"

#include "editor_asset_index.h"
#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"
#include "editor_symbols.h"
#include "editor_theme.h"

#include "imgui.h"

#include "engine/content/asset_sidecar.h"
#include "engine/core/logging.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"

#include <cfloat>
#include <cstdio>
#include <cstring>

namespace engine::editor {

namespace {

/// The label being typed, and why the last add was refused; both belong
/// to the asset they were typed for and are cleared when it changes.
struct LabelEditState final {
  char assetOsPath[kMaxAssetIndexPath] = {};
  char typed[content::AssetMetadata::kMaxTagLength + 8U] = {};
  const char *problem = nullptr;
};
LabelEditState g_edit{};

void log_label_problem(const char *assetOsPath, const char *what) noexcept {
  char message[kMaxAssetIndexPath + 128U] = {};
  std::snprintf(message, sizeof(message), "labels for %s: %s", assetOsPath,
                what);
  core::log_message(core::LogLevel::Error, "editor", message);
}

/// The asset's labels as chips; a click removes that label.
void draw_label_chips(const char *assetOsPath,
                      const content::AssetLabels &labels) noexcept {
  for (std::size_t i = 0U; i < labels.count; ++i) {
    if (chip(labels.names[i].data(), i == 0U, true)) {
      content::AssetLabels edited = labels;
      static_cast<void>(
          content::asset_labels_remove(&edited, labels.names[i].data()));
      static_cast<void>(save_asset_labels(assetOsPath, edited));
    }
    show_item_tooltip("Remove the label; search for it with l:%s",
                      labels.names[i].data());
  }
}

} // namespace

bool save_asset_labels(const char *assetOsPath,
                       const content::AssetLabels &labels) noexcept {
  if (assetOsPath == nullptr) {
    return false;
  }
  content::AssetSidecar sidecar{};
  if (content::read_asset_sidecar(assetOsPath, &sidecar) !=
      content::SidecarReadResult::Ok) {
    log_label_problem(assetOsPath, "the asset has no readable sidecar, so "
                                   "there is nowhere to keep them");
    return false;
  }
  const content::AssetLabels before = sidecar.labels;
  sidecar.labels = labels;
  if (!content::write_asset_sidecar(assetOsPath, sidecar)) {
    log_label_problem(assetOsPath, "the sidecar could not be written; the "
                                   "labels it had are kept");
    return false;
  }
  static_cast<void>(set_asset_index_labels(assetOsPath, labels));
  const AssetIndexEntry *entry = asset_index_listed(assetOsPath);
  if ((entry != nullptr) && (entry->virtualPath[0] != '\0')) {
    // The catalog may not know the asset (no runtime service in a tool,
    // or an asset outside the mount); the sidecar is the truth either way.
    static_cast<void>(
        runtime::editor_retag_asset(entry->virtualPath, before, labels));
  }
  return true;
}

void draw_asset_labels_row(const char *assetOsPath) noexcept {
  if ((assetOsPath == nullptr) || (assetOsPath[0] == '\0')) {
    return;
  }
  if (std::strcmp(g_edit.assetOsPath, assetOsPath) != 0) {
    g_edit = LabelEditState{};
    std::snprintf(g_edit.assetOsPath, sizeof(g_edit.assetOsPath), "%s",
                  assetOsPath);
  }
  const AssetIndexEntry *entry = asset_index_listed(assetOsPath);
  // A cooked output has no sidecar to keep labels in; its source's are
  // the ones a search finds, so it shows none.
  if ((entry == nullptr) || !entry->hasSidecar) {
    return;
  }
  ImGui::PushID("AssetLabels");
  if (!section_header("Labels", Symbol::Tag)) {
    ImGui::PopID();
    return;
  }

  // Copied first: removing one rewrites the entry being iterated.
  const content::AssetLabels labels = entry->labels;
  draw_label_chips(assetOsPath, labels);
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::InputTextWithHint("##AddLabel", "Add label", g_edit.typed,
                               sizeof(g_edit.typed),
                               ImGuiInputTextFlags_EnterReturnsTrue)) {
    content::AssetLabels edited = labels;
    if (!content::asset_label_is_valid(g_edit.typed)) {
      g_edit.problem = "A label takes letters, digits, '_', '-' and '.' but "
                       "no spaces, and at most 31 of them. A letter beyond A "
                       "to Z counts as 2 or more.";
    } else if (content::asset_labels_has(labels, g_edit.typed)) {
      g_edit.problem = nullptr;
      g_edit.typed[0] = '\0';
    } else if (!content::asset_labels_add(&edited, g_edit.typed)) {
      g_edit.problem = "An asset carries at most 16 labels.";
    } else if (save_asset_labels(assetOsPath, edited)) {
      g_edit.problem = nullptr;
      g_edit.typed[0] = '\0';
    } else {
      g_edit.problem = "The .meta file beside the asset could not be "
                       "written; the Log says why.";
    }
    ImGui::SetKeyboardFocusHere(-1);
  }
  if (g_edit.problem != nullptr) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s", g_edit.problem);
  }
  ImGui::PopID();
}

} // namespace engine::editor
