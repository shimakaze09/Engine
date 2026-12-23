// Implements Find Usages: the match of an asset's path or AssetRef against
// the references content::scan_document_references reads out of a JSON
// document, the search over the asset index, and the window that lists the
// result.

#include "editor_asset_usages.h"

#include "editor_commands.h"
#include "editor_dialog.h"
#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui.h"

#include "engine/content/asset_identity.h"
#include "engine/content/asset_references.h"
#include "engine/core/file_read.h"
#include "engine/core/logging.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace engine::editor {

namespace {

/// The most of one document a search reads; a larger file is skipped.
constexpr std::size_t kMaxDocumentBytes = content::kMaxReferencingDocumentBytes;

/// What a scan is looking for, and whether it found it.
struct UsageMatch final {
  const char *virtualPath = nullptr;
  core::AssetRef ref{};
  bool hasRef = false;
  bool found = false;
};

void match_reference(const content::DocumentReference &reference,
                     void *userData) noexcept {
  auto &match = *static_cast<UsageMatch *>(userData);
  if (match.found) {
    return;
  }
  if (reference.isRef) {
    // A primary reference names the whole file, so any of its sub-assets
    // is a usage too; a sub-asset reference is exact.
    match.found = match.hasRef && (reference.ref.guid == match.ref.guid) &&
                  ((match.ref.localId == 0U) ||
                   (reference.ref.localId == match.ref.localId));
    return;
  }
  match.found = (match.virtualPath != nullptr) &&
                (std::strcmp(reference.text, match.virtualPath) == 0);
}

/// The last search, shown in the Find Usages window. Written only by an
/// explicit request, never per frame.
struct FindUsagesState final {
  bool openRequested = false;
  bool searched = false;
  char targetName[kMaxAssetIndexName] = {};
  AssetUsages usages{};
};
FindUsagesState g_findUsages{};

constexpr const char *kFindUsagesWindow = "Find Usages";

/// The indexed entry at `osPath`, or null when the index no longer has it.
const AssetIndexEntry *find_index_entry(const char *osPath) noexcept {
  const std::size_t count = asset_index_count();
  for (std::size_t i = 0U; i < count; ++i) {
    const AssetIndexEntry *entry = asset_index_entry(i);
    if ((entry != nullptr) && (std::strcmp(entry->osPath, osPath) == 0)) {
      return entry;
    }
  }
  return nullptr;
}

void log_skipped(const char *path, const char *reason) noexcept {
  char message[kMaxAssetIndexPath + 96U] = {};
  std::snprintf(message, sizeof(message), "Find Usages skipped %s: %s", path,
                reason);
  core::log_message(core::LogLevel::Warning, "editor", message);
}

} // namespace

bool document_references_asset(const char *text, const char *virtualPath,
                               const core::AssetRef &ref) noexcept {
  if (text == nullptr) {
    return false;
  }
  UsageMatch match{};
  match.ref = ref;
  match.hasRef = core::asset_ref_is_valid(ref);
  match.virtualPath = ((virtualPath != nullptr) && (virtualPath[0] != '\0'))
                          ? virtualPath
                          : nullptr;
  if (!match.hasRef && (match.virtualPath == nullptr)) {
    return false;
  }
  // The scanner the catalog's reference index uses, so the two agree on
  // what a reference is: a whole JSON string value, never a key.
  return content::scan_document_references(text, std::strlen(text),
                                           &match_reference, &match) &&
         match.found;
}

bool find_asset_usages(const AssetIndexEntry &target,
                       const core::AssetRef &ref, AssetUsages *out) noexcept {
  if (out == nullptr) {
    return false;
  }
  *out = AssetUsages{};
  // The null test is on the raw pointer, and the owner is not const: for a
  // const unique_ptr initialized by a nothrow new past its constexpr array
  // limit, Clang 19 folds `owner == nullptr` to true from its constant
  // evaluator even though the allocation succeeded at run time.
  char *raw = new (std::nothrow) char[kMaxDocumentBytes + 1U];
  if (raw == nullptr) {
    core::log_message(core::LogLevel::Error, "editor",
                      "Find Usages: out of memory for the search buffer");
    return false;
  }
  std::unique_ptr<char[]> buffer(raw);
  const std::size_t count = asset_index_count();
  for (std::size_t i = 0U; i < count; ++i) {
    const AssetIndexEntry *entry = asset_index_entry(i);
    if ((entry == nullptr) ||
        !content::asset_kind_references_assets(entry->kind) ||
        (std::strcmp(entry->osPath, target.osPath) == 0)) {
      continue;
    }
    std::size_t size = 0U;
    const core::FileReadResult read = core::read_whole_file(
        entry->osPath, buffer.get(), kMaxDocumentBytes + 1U, &size);
    if (read != core::FileReadResult::Ok) {
      ++out->skipped;
      log_skipped(entry->osPath, (read == core::FileReadResult::TooLarge)
                                     ? "larger than a search reads (4 MB)"
                                     : "could not be read");
      continue;
    }
    if (!document_references_asset(buffer.get(), target.virtualPath, ref)) {
      continue;
    }
    if (out->count == AssetUsages::kMaxAssetUsages) {
      out->truncated = true;
      continue;
    }
    std::snprintf(out->paths[out->count], kMaxAssetIndexPath, "%s",
                  entry->osPath);
    ++out->count;
  }
  return true;
}

void request_find_usages(const AssetIndexEntry &target,
                         const core::AssetRef &ref) noexcept {
  std::snprintf(g_findUsages.targetName, sizeof(g_findUsages.targetName), "%s",
                target.name);
  g_findUsages.searched = find_asset_usages(target, ref, &g_findUsages.usages);
  g_findUsages.openRequested = true;
}

namespace {

/// One document that uses the asset: its type's symbol and its path, which
/// a double-click opens.
void draw_usage_row(const char *osPath) noexcept {
  const AssetIndexEntry *entry = find_index_entry(osPath);
  const char *path = osPath;
  if ((entry != nullptr) && (entry->virtualPath[0] != '\0')) {
    path = entry->virtualPath;
  }
  const float glyph = ImGui::GetFontSize();
  char label[kMaxAssetIndexPath + 96U] = {};
  std::snprintf(label, sizeof(label), "%*s%s",
                label_pad_spaces(glyph + editor_px(8.0F)), "", path);
  const bool clicked =
      ImGui::Selectable(label, false, ImGuiSelectableFlags_AllowDoubleClick);
  row_pill(false);
  const ImVec2 min = ImGui::GetItemRectMin();
  const float height = ImGui::GetItemRectSize().y;
  draw_symbol(ImGui::GetWindowDrawList(),
              (entry != nullptr) ? asset_type_symbol(entry->kind)
                                 : Symbol::File,
              ImVec2(min.x + ImGui::GetStyle().FramePadding.x,
                     min.y + ((height - glyph) * 0.5F)),
              glyph, theme_color_u32(current_theme_tokens().icon));
  if (clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
      (entry != nullptr)) {
    static_cast<void>(execute_asset_open(*entry));
  }
}

/// The documents found, in a list that scrolls once it is longer than the
/// dialog should be.
void draw_usage_list(const AssetUsages &usages) noexcept {
  const float rows =
      static_cast<float>(usages.count) * ImGui::GetTextLineHeightWithSpacing();
  ImGui::BeginChild("##usages",
                    ImVec2(0.0F, std::min(rows, editor_px(260.0F))));
  begin_rows();
  for (std::size_t i = 0U; i < usages.count; ++i) {
    ImGui::PushID(static_cast<int>(i));
    draw_usage_row(usages.paths[i]);
    ImGui::PopID();
  }
  end_rows();
  ImGui::EndChild();
}

} // namespace

void draw_find_usages_popup() noexcept {
  if (g_findUsages.openRequested) {
    g_findUsages.openRequested = false;
    ImGui::OpenPopup(kFindUsagesWindow);
  }
  char title[kMaxAssetIndexName + 32U] = {};
  std::snprintf(title, sizeof(title), "What uses %s", g_findUsages.targetName);
  Dialog dialog{};
  dialog.id = kFindUsagesWindow;
  dialog.title = title;
  dialog.symbol = Symbol::Link;
  dialog.width = 560.0F;
  if (!begin_dialog(dialog)) {
    return;
  }
  const AssetUsages &usages = g_findUsages.usages;
  if (!g_findUsages.searched) {
    ImGui::TextUnformatted("The search could not run; the Log says why.");
  } else if (usages.count == 0U) {
    ImGui::TextUnformatted("No scene, prefab, material or controller uses it.");
  } else {
    draw_usage_list(usages);
  }
  if (usages.truncated) {
    ImGui::TextDisabled("More documents use it than are listed (%zu shown).",
                        usages.count);
  }
  if (usages.skipped > 0U) {
    ImGui::TextDisabled("%zu document(s) could not be searched; the Log "
                        "names them.",
                        usages.skipped);
  }
  constexpr DialogButton kButtons[] = {
      {"Close", DialogButtonRole::Close, nullptr}};
  if (dialog_buttons(kButtons) != kNoDialogButton) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

const AssetUsages &last_find_usages() noexcept { return g_findUsages.usages; }

} // namespace engine::editor
