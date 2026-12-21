// Implements the editor's Move and its console command, declared in
// editor_asset_move.h.

#include "editor_asset_move.h"

#include <cfloat>
#include <cstdio>
#include <cstring>

#include "editor_asset_index.h"
#include "editor_asset_move_references.h"
#include "editor_reimport.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/cook_contract.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/process.h"
#include "engine/core/vfs.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "imgui.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.move";

// The packer's --move exit statuses (tools/asset_packer/asset_move.h).
constexpr int kPackerUsage = 2;
constexpr int kPackerRefused = 30;
constexpr int kPackerCopyFailed = 31;
constexpr int kPackerCleanupIncomplete = 32;

std::unexpected<AssetMoveFailure> fail(AssetMoveRefusal refusal,
                                       const char *message) noexcept {
  AssetMoveFailure failure{};
  failure.refusal = refusal;
  std::snprintf(failure.message, sizeof(failure.message), "%s", message);
  return std::unexpected(failure);
}

/// The move as the session's catalog sees it: virtual paths, whether it
/// is of a folder, and a file's identity, which its cooked outputs carry.
struct PlannedMove final {
  char fromVirtual[kAssetMovePathBytes] = {};
  char toVirtual[kAssetMovePathBytes] = {};
  runtime::AssetMove move{};
};

bool plan_move(const char *from, const char *to, PlannedMove *out) noexcept {
  if ((from == nullptr) || (to == nullptr) || (from[0] == '\0') ||
      (to[0] == '\0') || (std::strlen(from) >= kAssetMovePathBytes) ||
      (std::strlen(to) >= kAssetMovePathBytes)) {
    return false;
  }
  out->move.folder = core::os_directory_exists(from);
  if ((!out->move.folder && !core::os_file_exists(from)) ||
      !asset_virtual_path(from, out->fromVirtual, sizeof(out->fromVirtual)) ||
      !asset_virtual_path(to, out->toVirtual, sizeof(out->toVirtual))) {
    return false;
  }
  out->move.fromVirtualPath = out->fromVirtual;
  out->move.toVirtualPath = out->toVirtual;
  content::AssetSidecar sidecar{};
  if (!out->move.folder && (content::read_asset_sidecar(from, &sidecar) ==
                            content::SidecarReadResult::Ok)) {
    out->move.sourceGuid = sidecar.guid;
  }
  return true;
}

/// Runs `asset_packer --move from to --root <asset root>` to exit, keeping
/// the tail of what it printed in `message`.
std::expected<int, AssetMoveRefusal> run_packer(const char *from,
                                                const char *to, char *message,
                                                std::size_t size) noexcept {
  char packer[kAssetMovePathBytes] = {};
  if (!locate_asset_packer(packer, sizeof(packer))) {
    return std::unexpected(AssetMoveRefusal::NoPacker);
  }
  const char *const argv[] = {packer, "--move", from,
                              to,     "--root", active_config().editorAssetRoot,
                              nullptr};
  core::ProcessSpec spec{};
  spec.argv = argv;
  spec.standardOutput = core::ProcessStream::Capture;
  spec.standardError = core::ProcessStream::Capture;
  core::ChildProcess child{};
  core::ProcessRunLimits limits{};
  limits.timeoutMs = kAssetMoveTimeoutMs;
  const std::expected<int, core::ProcessError> exit =
      core::run_process(spec, child, limits);
  keep_output_tail(child.output(), child.output_size(), message, size);
  if (!exit.has_value()) {
    std::snprintf(message, size, "%s",
                  (exit.error() == core::ProcessError::NotStarted)
                      ? "the asset packer could not start"
                      : "the asset packer ran too long and was ended");
    return std::unexpected(AssetMoveRefusal::PackerFailed);
  }
  return *exit;
}

/// Where `path`'s last component starts, after its final separator.
std::size_t name_offset(const char *path) noexcept {
  std::size_t offset = 0U;
  for (std::size_t i = 0U; path[i] != '\0'; ++i) {
    if ((path[i] == '/') || (path[i] == '\\')) {
      offset = i + 1U;
    }
  }
  return offset;
}

/// Moves the files back after the documents could not follow, so the
/// project is as it was; logged when even that fails.
void move_back(const char *from, const char *to) noexcept {
  char message[1024] = {};
  const std::expected<int, AssetMoveRefusal> exit =
      run_packer(to, from, message, sizeof(message));
  if (!exit.has_value() || (*exit != 0)) {
    core::log_path_diagnostic(core::LogLevel::Error, kLogChannel, to,
                              "asset move: the files could not be moved back "
                              "after a document write failed; they are here");
    core::log_message(core::LogLevel::Error, kLogChannel, message);
  }
}

/// What a packer exit status other than success says about the move.
AssetMoveRefusal refusal_for_exit(int exit) noexcept {
  if ((exit == kPackerRefused) || (exit == kPackerUsage)) {
    return AssetMoveRefusal::Refused;
  }
  return (exit == kPackerCopyFailed) ? AssetMoveRefusal::CopyFailed
                                     : AssetMoveRefusal::PackerFailed;
}

} // namespace

std::expected<AssetMoveResult, AssetMoveFailure>
move_project_asset(const char *from, const char *to) noexcept {
  PlannedMove planned{};
  if (!plan_move(from, to, &planned)) {
    return fail(AssetMoveRefusal::NoSuchAsset,
                "nothing to move there, or a path lies outside the project's "
                "assets");
  }
  AssetMoveFailure failure{};
  ReferenceRewritePlan rewrites{};
  if (!plan_reference_rewrites(planned.move, &rewrites, failure.message,
                               sizeof(failure.message))) {
    failure.refusal = AssetMoveRefusal::ReferencesBlocked;
    return std::unexpected(failure);
  }
  const std::expected<int, AssetMoveRefusal> exit =
      run_packer(from, to, failure.message, sizeof(failure.message));
  if (!exit.has_value() ||
      ((*exit != 0) && (*exit != kPackerCleanupIncomplete))) {
    failure.refusal = exit.has_value() ? refusal_for_exit(*exit) : exit.error();
    return std::unexpected(failure);
  }
  if (!commit_reference_rewrites(rewrites, failure.message,
                                 sizeof(failure.message))) {
    move_back(from, to);
    failure.refusal = AssetMoveRefusal::DocumentWriteFailed;
    return std::unexpected(failure);
  }
  const runtime::AssetRelocationReport report =
      runtime::editor_relocate_moved_assets(planned.move);
  static_cast<void>(rebuild_asset_index());
  reopen_rewritten_scene(rewrites);
  AssetMoveResult result{};
  result.relocated = report.relocated;
  result.refused = report.refused;
  result.rewritten = rewrites.count;
  result.originsLeft = (*exit == kPackerCleanupIncomplete);
  char line[kAssetMovePathBytes * 2U + 128U] = {};
  std::snprintf(line, sizeof(line),
                "moved %s -> %s; %zu catalogued assets kept their ids, %zu "
                "documents now name their new paths",
                from, to, result.relocated, result.rewritten);
  core::log_message(core::LogLevel::Info, kLogChannel, line);
  if (result.originsLeft) {
    core::log_message(core::LogLevel::Warning, kLogChannel, failure.message);
  }
  return result;
}

void open_asset_move_prompt(AssetMovePrompt *prompt,
                            const char *from) noexcept {
  if ((prompt == nullptr) || (from == nullptr)) {
    return;
  }
  *prompt = AssetMovePrompt{};
  prompt->openRequested = true;
  std::snprintf(prompt->from, sizeof(prompt->from), "%s", from);
  // The folder it is in: everything before its name's separator.
  const std::size_t name = name_offset(from);
  std::snprintf(prompt->folder, sizeof(prompt->folder), "%.*s",
                static_cast<int>((name > 0U) ? (name - 1U) : 0U), from);
}

namespace {

constexpr const char *kMovePopup = "Move Asset";

/// Moves the prompt's entry into the folder typed, keeping its name.
/// False with the reason in the prompt when the move did not happen.
bool move_from_prompt(AssetMovePrompt *prompt) noexcept {
  char to[kAssetMovePathBytes] = {};
  const int written = std::snprintf(to, sizeof(to), "%s/%s", prompt->folder,
                                    prompt->from + name_offset(prompt->from));
  if ((written <= 0) || (static_cast<std::size_t>(written) >= sizeof(to))) {
    std::snprintf(prompt->error, sizeof(prompt->error),
                  "that folder's path is too long");
    return false;
  }
  const std::expected<AssetMoveResult, AssetMoveFailure> moved =
      move_project_asset(prompt->from, to);
  if (!moved.has_value()) {
    std::snprintf(prompt->error, sizeof(prompt->error), "%s",
                  moved.error().message);
    return false;
  }
  return true;
}

} // namespace

void draw_asset_move_prompt(AssetMovePrompt *prompt) noexcept {
  if (prompt == nullptr) {
    return;
  }
  if (prompt->openRequested) {
    prompt->openRequested = false;
    ImGui::OpenPopup(kMovePopup);
  }
  if (!ImGui::BeginPopupModal(kMovePopup, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  ImGui::Text("Move %s into the folder:", prompt->from);
  ImGui::SetNextItemWidth(-FLT_MIN); // as wide as the line above
  bool move =
      ImGui::InputText("##move_folder", prompt->folder, sizeof(prompt->folder),
                       ImGuiInputTextFlags_EnterReturnsTrue);
  if (ImGui::IsItemEdited()) {
    prompt->error[0] = '\0';
  }
  if (prompt->error[0] != '\0') {
    ImGui::TextWrapped("%s", prompt->error);
  }
  move = ImGui::Button("Move") || move;
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    ImGui::CloseCurrentPopup();
  } else if (move && move_from_prompt(prompt)) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

namespace {

constexpr core::ConsoleArg kMoveArgs[] = {
    {"from", core::ConsoleValueType::String, true,
     "The file or folder's path in the project, such as "
     "assets/props/crate.gltf",
     false, 0.0, 0.0},
    {"to", core::ConsoleValueType::String, true,
     "Where it goes: a file keeps its name, such as assets/art/crate.gltf",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kMoveSpec{
    "asset_move",
    "Move a source or folder of assets, with its cooked outputs, to another "
    "folder; every reference keeps resolving and nothing recooks",
    kMoveArgs,
    2U,
    core::ConsoleValueType::Integer,
    "How many catalogued assets moved, each keeping its id",
    false};

void move_command(const char *const *args, int, void *) noexcept {
  // An agent's paths stay inside the project: relative, with no "." or
  // ".." segment, as a cook stamp's paths are.
  if (!content::cook_stamp_path_is_contained(args[1]) ||
      !content::cook_stamp_path_is_contained(args[2])) {
    core::console_fail("asset_move: the paths must stay inside the project");
    return;
  }
  const std::expected<AssetMoveResult, AssetMoveFailure> moved =
      move_project_asset(args[1], args[2]);
  if (!moved.has_value()) {
    char reason[sizeof(AssetMoveFailure::message) + 16U] = {};
    std::snprintf(reason, sizeof(reason), "asset_move: %s",
                  moved.error().message);
    core::console_fail(reason);
    return;
  }
  core::console_return_integer(static_cast<std::int64_t>(moved->relocated));
}

} // namespace

bool register_asset_move_command() noexcept {
  return core::console_register(kMoveSpec, &move_command, nullptr);
}

} // namespace engine::editor
