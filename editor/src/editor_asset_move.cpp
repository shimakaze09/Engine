// Implements the editor's Move and Rename and their console command,
// declared in editor_asset_move.h.

#include "editor_asset_move.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>

#include "editor_asset_index.h"
#include "editor_asset_move_follow.h"
#include "editor_asset_move_references.h"
#include "editor_asset_packer.h"
#include "editor_dialog.h"
#include "editor_facet_controls.h"
#include "editor_reimport.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/content/asset_sidecar.h"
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
constexpr int kPackerCookFailed = 33;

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
/// the end of what it printed in `message`, or, for a surface it had to
/// cook with no shader compiler to do it, what the author can do about it.
std::expected<int, AssetMoveRefusal> run_packer(const PackerTools &tools,
                                                const char *from,
                                                const char *to, char *message,
                                                std::size_t size) noexcept {
  const PackerCommand command(
      tools, {"--move", from, to, "--root", active_config().editorAssetRoot});
  core::ChildProcess child{};
  core::ProcessRunLimits limits{};
  limits.timeoutMs = kAssetMoveTimeoutMs;
  const std::expected<int, core::ProcessError> exit =
      core::run_process(command.process(), child, limits);
  keep_output_tail(child.output(), child.output_size(), message, size);
  if (!exit.has_value()) {
    std::snprintf(message, size, "%s",
                  (exit.error() == core::ProcessError::NotStarted)
                      ? "the asset packer could not start"
                      : "the asset packer ran too long and was ended");
    return std::unexpected(AssetMoveRefusal::PackerFailed);
  }
  if ((*exit == kPackerCookFailed) && cook_compiles_shaders(from) &&
      !tools.can_compile_shaders()) {
    std::snprintf(message, size, "%s", kNoShaderCompilerText);
  }
  if ((*exit == 0) || (*exit == kPackerCleanupIncomplete)) {
    log_packer_warnings(child.output(), child.output_size(), kLogChannel);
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
void move_back(const PackerTools &tools, const char *from,
               const char *to) noexcept {
  char message[1024] = {};
  const std::expected<int, AssetMoveRefusal> exit =
      run_packer(tools, to, from, message, sizeof(message));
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
  if (exit == kPackerCookFailed) {
    return AssetMoveRefusal::CookFailed;
  }
  return (exit == kPackerCopyFailed) ? AssetMoveRefusal::CopyFailed
                                     : AssetMoveRefusal::PackerFailed;
}

/// Logs a move that happened, and, when the packer left originals behind,
/// its `message`, which names them.
void log_move(const char *from, const char *to, const AssetMoveResult &result,
              const char *message) noexcept {
  const bool renamed =
      std::strcmp(from + name_offset(from), to + name_offset(to)) != 0;
  char line[kAssetMovePathBytes * 2U + 128U] = {};
  std::snprintf(line, sizeof(line),
                "%s %s -> %s; %zu catalogued assets kept their ids, %zu "
                "documents now name their new paths",
                renamed ? "renamed" : "moved", from, to, result.relocated,
                result.rewritten);
  core::log_message(core::LogLevel::Info, kLogChannel, line);
  if (result.originsLeft) {
    core::log_message(core::LogLevel::Warning, kLogChannel, message);
  }
}

} // namespace

std::expected<AssetMoveResult, AssetMoveFailure>
move_project_asset(ReimportQueue &queue, const char *from,
                   const char *to) noexcept {
  PlannedMove planned{};
  if (!plan_move(from, to, &planned)) {
    return fail(AssetMoveRefusal::NoSuchAsset,
                "nothing to move there, or a path lies outside the project's "
                "assets");
  }
  PackerTools tools{};
  if (!find_packer_tools(&tools)) {
    return fail(AssetMoveRefusal::NoPacker, kNoPackerText);
  }
  // Before the references are planned: what the running cook makes is
  // catalogued when it finishes, and moves with its source.
  queue.settle(kReimportTimeoutNs);
  AssetMoveFailure failure{};
  ReferenceRewritePlan rewrites{};
  if (!plan_reference_rewrites(planned.move, &rewrites, failure.message,
                               sizeof(failure.message))) {
    failure.refusal = AssetMoveRefusal::ReferencesBlocked;
    return std::unexpected(failure);
  }
  // Read while its scenes are where it lists them: reading it drops the
  // ones that are gone.
  recent_scenes_load_once();
  const std::expected<int, AssetMoveRefusal> exit =
      run_packer(tools, from, to, failure.message, sizeof(failure.message));
  if (!exit.has_value() ||
      ((*exit != 0) && (*exit != kPackerCleanupIncomplete))) {
    failure.refusal = exit.has_value() ? refusal_for_exit(*exit) : exit.error();
    return std::unexpected(failure);
  }
  if (!commit_reference_rewrites(rewrites, failure.message,
                                 sizeof(failure.message))) {
    move_back(tools, from, to);
    failure.refusal = AssetMoveRefusal::DocumentWriteFailed;
    return std::unexpected(failure);
  }
  queue.follow_move(planned.move);
  follow_asset_move(planned.move, rewrites);
  const runtime::AssetRelocationReport report =
      runtime::editor_relocate_moved_assets(planned.move);
  static_cast<void>(rebuild_asset_index());
  reopen_rewritten_scene(rewrites);
  AssetMoveResult result{};
  result.relocated = report.relocated;
  result.refused = report.refused;
  result.rewritten = rewrites.count;
  result.originsLeft = (*exit == kPackerCleanupIncomplete);
  log_move(from, to, result, failure.message);
  return result;
}

void open_asset_move_prompt(AssetMovePrompt *prompt,
                            const char *from) noexcept {
  if ((prompt == nullptr) || (from == nullptr)) {
    return;
  }
  *prompt = AssetMovePrompt{};
  prompt->openRequested = true;
  prompt->isFolder = core::os_directory_exists(from);
  std::snprintf(prompt->from, sizeof(prompt->from), "%s", from);
  // The folder it is in: everything before its name's separator.
  const std::size_t name = name_offset(from);
  char folder[kAssetMovePathBytes] = {};
  std::snprintf(folder, sizeof(folder), "%.*s",
                static_cast<int>((name > 0U) ? (name - 1U) : 0U), from);
  static_cast<void>(
      asset_virtual_path(folder, prompt->folder, sizeof(prompt->folder)));
}

void open_asset_rename_prompt(AssetMovePrompt *prompt,
                              const char *from) noexcept {
  if ((prompt == nullptr) || (from == nullptr)) {
    return;
  }
  open_asset_move_prompt(prompt, from);
  prompt->rename = true;
  std::snprintf(prompt->name, sizeof(prompt->name), "%s",
                from + name_offset(from));
}

bool asset_rename_destination(const char *from, const char *name, char *out,
                              std::size_t size) noexcept {
  if ((from == nullptr) || (name == nullptr) || (out == nullptr) ||
      (name[0] == '\0') || (std::strcmp(name, ".") == 0) ||
      (std::strcmp(name, "..") == 0) ||
      (std::strpbrk(name, "/\\") != nullptr)) {
    return false;
  }
  const int folder = static_cast<int>(name_offset(from));
  const int written = std::snprintf(nullptr, 0U, "%.*s%s", folder, from, name);
  if ((written <= 0) || (static_cast<std::size_t>(written) >= size)) {
    return false;
  }
  return std::snprintf(out, size, "%.*s%s", folder, from, name) == written;
}

namespace {

constexpr const char *kMovePopup = "Move Asset";
constexpr const char *kRenamePopup = "Rename Asset";

/// Writes where the prompt sends its entry: into the folder typed with
/// its name, or renamed in its folder to the name typed. False with the
/// reason in the prompt when that is no path.
bool prompt_destination(AssetMovePrompt *prompt,
                        char (&to)[kAssetMovePathBytes]) noexcept {
  if (prompt->rename) {
    if (asset_rename_destination(prompt->from, prompt->name, to, sizeof(to))) {
      return true;
    }
    std::snprintf(prompt->error, sizeof(prompt->error),
                  "a name holds no folder separator and fits a path");
    return false;
  }
  char folder[kAssetMovePathBytes] = {};
  if (!asset_listed_path(prompt->folder, folder, sizeof(folder))) {
    std::snprintf(prompt->error, sizeof(prompt->error),
                  "that is no folder of this project's, such as %s/props",
                  active_config().assetMount);
    return false;
  }
  const int written = std::snprintf(to, sizeof(to), "%s/%s", folder,
                                    prompt->from + name_offset(prompt->from));
  if ((written <= 0) || (static_cast<std::size_t>(written) >= sizeof(to))) {
    std::snprintf(prompt->error, sizeof(prompt->error),
                  "that folder's path is too long");
    return false;
  }
  return true;
}

/// Moves or renames the prompt's entry. False, with the reason in the
/// prompt and its field to type in again, when it did not happen.
bool move_from_prompt(AssetMovePrompt *prompt, ReimportQueue &queue) noexcept {
  prompt->focusField = true;
  char to[kAssetMovePathBytes] = {};
  if (!prompt_destination(prompt, to)) {
    return false;
  }
  const std::expected<AssetMoveResult, AssetMoveFailure> moved =
      move_project_asset(queue, prompt->from, to);
  if (!moved.has_value()) {
    packer_failure_text(moved.error().message, prompt->from, prompt->error,
                        sizeof(prompt->error));
    return false;
  }
  return true;
}

/// How many bytes of the prompt's name come before a file's extension,
/// which a rename keeps; 0, for all of them, for a folder's name or one
/// that is nothing but an extension.
std::size_t name_before_extension(const AssetMovePrompt &prompt) noexcept {
  const char *dot = std::strrchr(prompt.name, '.');
  return (prompt.isFolder || (dot == nullptr))
             ? 0U
             : static_cast<std::size_t>(dot - prompt.name);
}

/// The folder rows a move's list shows before it scrolls.
constexpr std::size_t kFolderRowsShown = 8U;

/// The project's folders in a list under the field: the one the field
/// names is marked, and a click puts another in it.
void draw_folder_choices(AssetMovePrompt *prompt) noexcept {
  const std::span<const std::string> folders = asset_index_folders();
  const float rows =
      static_cast<float>(std::min(folders.size(), kFolderRowsShown));
  ImGui::BeginChild("##folders",
                    ImVec2(0.0F, rows * ImGui::GetFrameHeightWithSpacing()));
  const bool appearing = ImGui::IsWindowAppearing();
  begin_rows();
  for (std::size_t i = 0U; i < folders.size(); ++i) {
    const char *folder = folders[i].c_str();
    const bool chosen = std::strcmp(prompt->folder, folder) == 0;
    ImGui::PushID(static_cast<int>(i));
    if (nav_row(Symbol::Folder, folder, chosen, nullptr)) {
      std::snprintf(prompt->folder, sizeof(prompt->folder), "%s", folder);
      prompt->error[0] = '\0';
    }
    if (chosen && appearing) {
      ImGui::SetScrollHereY();
    }
    ImGui::PopID();
  }
  end_rows();
  ImGui::EndChild();
}

} // namespace

void draw_asset_move_prompt(AssetMovePrompt *prompt,
                            ReimportQueue &queue) noexcept {
  if (prompt == nullptr) {
    return;
  }
  if (prompt->openRequested) {
    prompt->openRequested = false;
    prompt->focusField = true;
    ImGui::OpenPopup(prompt->rename ? kRenamePopup : kMovePopup);
  }
  char title[kAssetMovePathBytes + 16U] = {};
  std::snprintf(title, sizeof(title), prompt->rename ? "Rename %s" : "Move %s",
                prompt->from + name_offset(prompt->from));
  Dialog dialog{};
  dialog.id = prompt->rename ? kRenamePopup : kMovePopup;
  dialog.title = title;
  dialog.symbol = prompt->rename ? Symbol::File : Symbol::Folder;
  dialog.width = 500.0F;
  if (!begin_dialog(dialog)) {
    return;
  }
  DialogField field{};
  field.label = prompt->rename ? "New name" : "To the folder";
  field.id = "##move_target";
  field.text = prompt->rename ? prompt->name : prompt->folder;
  field.capacity = kAssetMovePathBytes;
  field.focus = prompt->focusField;
  field.selected = prompt->rename ? name_before_extension(*prompt) : 0U;
  prompt->focusField = false;
  if (dialog_field(field)) {
    prompt->error[0] = '\0';
  }
  if (!prompt->rename) {
    draw_folder_choices(prompt);
  }
  dialog_error(prompt->error);
  const DialogButton buttons[] = {
      {"Cancel", DialogButtonRole::Cancel, nullptr},
      {prompt->rename ? "Rename" : "Move", DialogButtonRole::Main, nullptr},
  };
  const int pressed = dialog_buttons(buttons);
  if ((pressed == 0) || ((pressed == 1) && move_from_prompt(prompt, queue))) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

namespace {

constexpr core::ConsoleArg kMoveArgs[] = {
    {"from", core::ConsoleValueType::String, true,
     "The file or folder's path in the project, such as "
     "assets/props/crate.gltf",
     false, 0.0, 0.0},
    {"to", core::ConsoleValueType::String, true,
     "Where it goes: the same name in another folder, such as "
     "assets/art/crate.gltf, or a new name in the same folder, such as "
     "assets/props/barrel.gltf",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kMoveSpec{
    "asset_move",
    "Move a source or folder of assets, with its cooked outputs, to another "
    "folder, or rename it in its folder; every reference keeps resolving, a "
    "move recooks nothing and a renamed source is cooked under its new name",
    kMoveArgs,
    2U,
    core::ConsoleValueType::Integer,
    "How many catalogued assets moved, each keeping its id",
    false};

/// Fails the command with `message`. A failure the console cannot hold
/// whole, as a surface's compile error is, is printed whole first, and
/// the command fails with its end, where the packer says what it did.
void report_failure(const char *message) noexcept {
  constexpr char kPrefix[] = "asset_move: ";
  char reason[sizeof(core::ConsoleResult::error)] = {};
  constexpr std::size_t kPrefixBytes = sizeof(kPrefix) - 1U;
  const std::size_t length = std::strlen(message);
  if (length >= (sizeof(reason) - kPrefixBytes)) {
    core::console_print(message);
  }
  std::memcpy(reason, kPrefix, kPrefixBytes);
  keep_output_tail(message, length, reason + kPrefixBytes,
                   sizeof(reason) - kPrefixBytes);
  core::console_fail(reason);
}

void move_command(const char *const *args, int, void *userData) noexcept {
  char from[kAssetMovePathBytes] = {};
  char to[kAssetMovePathBytes] = {};
  if (!agent_asset_os_path(args[1], from, sizeof(from)) ||
      !agent_asset_os_path(args[2], to, sizeof(to))) {
    core::console_fail("asset_move: the paths must stay inside the project");
    return;
  }
  const std::expected<AssetMoveResult, AssetMoveFailure> moved =
      move_project_asset(*static_cast<ReimportQueue *>(userData), from, to);
  if (!moved.has_value()) {
    report_failure(moved.error().message);
    return;
  }
  core::console_return_integer(static_cast<std::int64_t>(moved->relocated));
}

} // namespace

bool register_asset_move_command(ReimportQueue *queue) noexcept {
  return (queue != nullptr) &&
         core::console_register(kMoveSpec, &move_command, queue);
}

} // namespace engine::editor
