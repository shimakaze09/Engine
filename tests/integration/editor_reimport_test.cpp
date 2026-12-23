// Verifies the editor's Reimport end to end (#150): with an editor bridge
// published and the production pipeline running headless, the
// asset_reimport console command queues a cook of a glTF source, the
// editor's queue runs the real asset packer as a child process, the cook
// lands in the output the catalog records for the source, and the loaded
// mesh changes to match the source's new scale factor without a restart.
// A source that no longer cooks fails with the packer's diagnostic, its
// previous output kept byte for byte and its mesh still serving. Requests
// that cannot run are refused by name, a second request for a waiting source
// joins it, and one for a source that is as its cook left it makes nothing and
// says so. The Contents lookup, which shares the output lookup,
// finds the same real cook (#1599). A source cooked for the first time is
// in the catalog as soon as its cook succeeds, by the identity its stamp
// records, rather than at the next project open (#1600). A cook that keeps a
// file its author made says so in the editor's log, which takes over each
// warning the packer prints (#1644). Each wait is a bounded harness timeout;
// no elapsed time is asserted.

#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <vector>

#include "editor_asset_packer.h"
#include "editor_reimport.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"

#include "../asset_root.h"
#include "../environment.h"
#include "../test_harness.h"
#include "../tool_run.h"
#include "cooked_mesh_project.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif
#ifndef ENGINE_TEST_SOURCE_GLTF
#error "ENGINE_TEST_SOURCE_GLTF names the glTF the test cooks"
#endif

namespace {

namespace fs = std::filesystem;
using engine::editor::ReimportJob;
using engine::editor::ReimportQueue;
using engine::editor::ReimportRefusal;
using engine::editor::ReimportState;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "editor_reimport_project";
constexpr const char *kMeshPath = "assets/props/prop.mesh";
/// The source as an agent names it: relative to the working directory,
/// inside the project.
constexpr const char *kSource = "editor_reimport_project/props/prop.gltf";
/// A second source with an identity and no cooked output: what an author
/// has just dropped into the project.
constexpr const char *kFreshSource = "editor_reimport_project/props/fresh.gltf";

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

std::string read_bytes(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

void write_bytes(const fs::path &path, const std::string &bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << bytes;
}

/// The lines of one level logged while one of these is alive.
class LoggedLines final {
public:
  explicit LoggedLines(engine::core::LogLevel level) noexcept : m_level(level) {
    g_tests.check(engine::core::log_register_sink(&keep, this),
                  "watch the log");
  }
  ~LoggedLines() noexcept { engine::core::log_unregister_sink(&keep, this); }
  LoggedLines(const LoggedLines &) = delete;
  LoggedLines &operator=(const LoggedLines &) = delete;

  const std::vector<std::string> &lines() const noexcept { return m_lines; }

private:
  static void keep(engine::core::LogLevel level, const char * /*channel*/,
                   const char *message, void *userData) noexcept {
    LoggedLines &self = *static_cast<LoggedLines *>(userData);
    if (level == self.m_level) {
      self.m_lines.emplace_back(message);
    }
  }

  const engine::core::LogLevel m_level;
  std::vector<std::string> m_lines{};
};

/// The loaded mesh's half extents; false when it is not loaded.
bool half_extents(engine::math::Vec3 *out) {
  engine::math::Vec3 center{};
  return engine::runtime::editor_mesh_local_bounds(
      engine::content::make_asset_id_from_path(kMeshPath), &center, out);
}

/// Runs `line` on the console and returns its result.
engine::core::ConsoleResult run(const char *line) {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line, &result));
  return result;
}

/// Runs frames, the editor's queue advancing before each as the editor's
/// frame does, until job `id` has finished.
bool run_job(engine::EnginePipeline &pipeline, ReimportQueue &queue,
             std::uint32_t id) {
  return engine::tests::run_frames_until(
      pipeline,
      [&queue]() {
        static_cast<void>(queue.update(engine::core::platform_ticks_ns()));
      },
      [&queue, id]() {
        const ReimportJob *job = queue.find(id);
        return (job != nullptr) && ((job->state == ReimportState::Succeeded) ||
                                    (job->state == ReimportState::Failed));
      });
}

void check_refusals(ReimportQueue &queue) {
  g_tests.check(!queue.request("editor_reimport_project/props/none.gltf")
                     .has_value(),
                "a source that is not there is refused");
  const auto notCooked = queue.request("editor_reimport_project/props/prop.bin");
  g_tests.check(!notCooked.has_value() &&
                    (notCooked.error() == ReimportRefusal::NotCookable),
                "a file the packer does not cook is refused");
  g_tests.check(!run("asset_reimport ../editor_reimport_project/props/prop.gltf")
                     .ok,
                "an agent's path leaving the project is refused");
  static_cast<void>(engine::tests::set_environment(
      "ENGINE_ASSET_PACKER", "editor_reimport_project/no_packer_here"));
  const auto noPacker = queue.request(kSource);
  g_tests.check(!noPacker.has_value() &&
                    (noPacker.error() == ReimportRefusal::NoPacker),
                "with no packer to run, the request is refused");
  static_cast<void>(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                                   ENGINE_TEST_ASSET_PACKER));
}

/// Reimports at scale 2 through the console and returns the job's id.
std::uint32_t reimport_scaled(engine::EnginePipeline &pipeline,
                              ReimportQueue &queue) {
  g_tests.check(engine::tests::author_prop_scale(kProject, 2.0F),
                "author scale 2");
  const std::string line = std::string("asset_reimport ") + kSource;
  const engine::core::ConsoleResult first = run(line.c_str());
  const engine::core::ConsoleResult second = run(line.c_str());
  const engine::core::ConsoleResult byProjectPath =
      run("asset_reimport assets/props/prop.gltf");
  g_tests.check(first.ok && (first.type == engine::core::ConsoleValueType::Integer) &&
                    (first.integer > 0),
                "asset_reimport returns a job id");
  g_tests.check(second.ok && (second.integer == first.integer),
                "a second request for a waiting source joins it");
  g_tests.check(byProjectPath.ok && (byProjectPath.integer == first.integer),
                "so does one naming it by its path in the project, whatever "
                "folder the editor runs in (#1615)");
  const auto id = static_cast<std::uint32_t>(first.integer);
  g_tests.check(run_job(pipeline, queue, id), "the reimport finishes");
  return id;
}

/// The identity the cook of the fresh source gives its mesh.
engine::core::AssetRef fresh_mesh_ref() {
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(kFreshSource, &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return engine::core::AssetRef{};
  }
  return engine::core::AssetRef{sidecar.guid,
                                engine::content::asset_local_id("mesh")};
}

/// A source's first cook from the editor is catalogued when it succeeds
/// (#1600), and cooking it again keeps that record.
void check_first_cook(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  const engine::core::AssetRef ref = fresh_mesh_ref();
  g_tests.check(engine::content::asset_guid_is_valid(ref.guid) &&
                    (engine::runtime::editor_asset_id(ref) == 0U),
                "a source never cooked has no mesh in the catalog");
  const auto first = queue.request(kFreshSource);
  g_tests.check(first.has_value() && run_job(pipeline, queue, *first) &&
                    (queue.find(*first)->state == ReimportState::Succeeded),
                "the first cook succeeds");
  const std::uint64_t id = engine::runtime::editor_asset_id(ref);
  char path[260] = {};
  g_tests.check((id != 0U) &&
                    engine::runtime::editor_asset_display_path(id, path,
                                                               sizeof(path)) &&
                    (std::strcmp(path, "assets/props/fresh.mesh") == 0),
                "the first cook's mesh is catalogued under its identity");
  char output[engine::editor::kReimportPathBytes] = {};
  g_tests.check(engine::runtime::editor_primary_output_os_path(
                    kFreshSource, output, sizeof(output)),
                "the source's output is now found");
  const auto again = queue.request(kFreshSource);
  g_tests.check(again.has_value() && run_job(pipeline, queue, *again) &&
                    (queue.find(*again)->state == ReimportState::Succeeded) &&
                    (std::strcmp(queue.find(*again)->output, output) == 0) &&
                    (engine::runtime::editor_asset_id(ref) == id),
                "cooking it again keeps the record");
}

/// The warnings the log takes from a run that printed `output`.
std::vector<std::string> logged_warnings(const std::string &output) {
  LoggedLines log(engine::core::LogLevel::Warning);
  engine::editor::log_packer_warnings(output.data(), output.size(),
                                      "editor.test");
  return log.lines();
}

/// What an author reads of a run that printed `output` for a.gltf.
std::string failure_text(const char *output, std::size_t size = 256U) {
  char text[256] = {};
  engine::editor::packer_failure_text(output, "C:/p/a.gltf", text, size);
  return text;
}

/// A failed run's text leads with the reason, and says neither "error" nor
/// the path of the source that the line around it names.
void check_failure_text() {
  g_tests.check(failure_text("error: failed to parse: C:/p/a.gltf\r") ==
                    "failed to parse",
                "the reason alone, without the mark and the source's path");
  g_tests.check(failure_text("error: cannot write C:/p/a.gltf") ==
                    "cannot write C:/p/a.gltf",
                "a path that ends the reason's own sentence stays");
  g_tests.check(failure_text("warning: one\r\na.sh(3): error: two\r\n"
                             "error: three") ==
                    "three\nwarning: one\r\na.sh(3): error: two",
                "the packer's line first, and what it printed before below");
  g_tests.check(failure_text("cooked materror: one\nerial: a.mat") ==
                    "one\ncooked mat\nerial: a.mat",
                "one the packer printed in the middle of a buffered line");
  g_tests.check((failure_text("it was ended") == "it was ended") &&
                    failure_text("").empty(),
                "what is not marked stays as it is");
  g_tests.check(failure_text("one\nerror: 0123456789", 8U) == "0123456",
                "what does not fit is cut from the end");
}

/// Each line the packer marks as a warning is logged without the mark, up
/// to a limit, past which the log says how many more there are. One about
/// a file its author wrote, which no later run repeats, never falls under
/// it (#1644).
void check_warning_lines() {
  using Lines = std::vector<std::string>;
  g_tests.check(logged_warnings("").empty() &&
                    logged_warnings("cooked material: a.mat\n").empty(),
                "a run with no warning logs none");
  g_tests.check(logged_warnings("cooked a\nwarning: one\r\nwarning: two") ==
                    Lines{"one", "two"},
                "each warning, whatever ends its line");
  g_tests.check(logged_warnings("cooked matwarning: one\nerial: a.mat\n") ==
                    Lines{"one"},
                "one the packer printed in the middle of a buffered line");
  std::string output{};
  for (std::size_t i = 0U; i < engine::editor::kLoggedPackerWarnings; ++i) {
    output += "warning: " + std::to_string(i) + "\n";
  }
  const Lines full = logged_warnings(output);
  g_tests.check((full.size() == engine::editor::kLoggedPackerWarnings) &&
                    (full.back() == "15"),
                "as many as the limit are each logged");
  const Lines past = logged_warnings(output + "warning: 16\n");
  g_tests.check((past.size() == engine::editor::kLoggedPackerWarnings + 1U) &&
                    (past.back() == "1 more warning from the asset packer"),
                "one past it is counted");
  g_tests.check(logged_warnings(output + "warning: 16\nwarning: 17\n").back() ==
                    "2 more warnings from the asset packer",
                "and so are two");
  const std::string kept = "kept a.mat as its author has it";
  const std::string back = "b.mat is the source's again: it is gone";
  const Lines once =
      logged_warnings(output + "warning: 16\nwarning: " + kept +
                      "\nwarning: " + back + "\nwarning: " + kept + "\n");
  g_tests.check((once.size() == engine::editor::kLoggedPackerWarnings + 4U) &&
                    (once[once.size() - 4U] == kept) &&
                    (once[once.size() - 3U] == back) &&
                    (once[once.size() - 2U] == kept) &&
                    (once.back() == "1 more warning from the asset packer"),
                "past it, each about an author's file is logged still");
}

/// A reimport that keeps the model prefab its author changed, where the
/// source now makes another, is a success, and the log says what was kept.
void check_kept_document_is_logged(engine::EnginePipeline &pipeline,
                                   ReimportQueue &queue) {
  constexpr const char *kText = "an author's prefab";
  const fs::path prefab = engine::tests::prop_file(kProject, "fresh.prefab");
  // The prefab names its entity for the glTF node, which is renamed.
  const std::string node = "\"name\": \"coin\"";
  std::string source = read_bytes(kFreshSource);
  const std::size_t at = source.rfind(node);
  g_tests.check((read_bytes(prefab).find(node) != std::string::npos) &&
                    (at != std::string::npos),
                "the cooks before made a prefab of the source's node");
  if (at == std::string::npos) {
    return;
  }
  source.replace(at, node.size(), "\"name\": \"medal\"");
  write_bytes(kFreshSource, source);
  write_bytes(prefab, kText);
  LoggedLines log(engine::core::LogLevel::Warning);
  const auto id = queue.request(kFreshSource);
  g_tests.check(id.has_value() && run_job(pipeline, queue, *id) &&
                    (queue.find(*id)->state == ReimportState::Succeeded),
                "the reimport succeeds");
  std::size_t naming = 0U;
  for (const std::string &line : log.lines()) {
    naming += (line.find("fresh.prefab") != std::string::npos) ? 1U : 0U;
  }
  g_tests.check((naming == 1U) && (read_bytes(prefab) == kText),
                "the author's prefab stays, and one warning says so");
}

/// A reimport of a source that is as its last cook left it makes nothing.
void check_up_to_date(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  const fs::path stamp =
      engine::tests::prop_file(kProject, "prop.mesh.cookstamp");
  std::error_code ec{};
  const fs::file_time_type written = fs::last_write_time(stamp, ec);
  LoggedLines log(engine::core::LogLevel::Info);
  const auto id = queue.request(kSource);
  g_tests.check(!ec && id.has_value() && run_job(pipeline, queue, *id) &&
                    (queue.find(*id)->state == ReimportState::Succeeded) &&
                    !queue.find(*id)->madeFiles &&
                    (fs::last_write_time(stamp, ec) == written),
                "a source that is as its cook left it is not cooked again");
  std::size_t saying = 0U;
  for (const std::string &line : log.lines()) {
    saying += line.starts_with("already up to date: ") ? 1U : 0U;
  }
  g_tests.check(saying == 1U, "and the log says that it is up to date");
}

void run_checks(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  check_refusals(queue);
  check_first_cook(pipeline, queue);
  check_kept_document_is_logged(pipeline, queue);
  g_tests.check(engine::runtime::editor_request_mesh_asset(kMeshPath) != 0U,
                "the cooked mesh is requested");
  engine::math::Vec3 first{};
  g_tests.check(engine::tests::run_frames_until(
                    pipeline, [&first]() { return half_extents(&first); }),
                "the cooked mesh loads");
  g_tests.check(engine::tests::run_poll_sweeps(pipeline),
                "the poll sweeps the loaded mesh");

  // Acceptance: Reimport cooks the source again and the mesh follows.
  const std::uint32_t id = reimport_scaled(pipeline, queue);
  const ReimportJob *job = queue.find(id);
  char expected[engine::editor::kReimportPathBytes] = {};
  g_tests.check(engine::runtime::editor_primary_output_os_path(
                    kSource, expected, sizeof(expected)) &&
                    (job != nullptr) && job->madeFiles &&
                    (std::strcmp(job->output, expected) == 0),
                "the cook writes the output the catalog records");
  // The import inspector's Contents reads the same record (#1599): a
  // source of one primitive has none to list, which is not Missing.
  std::unique_ptr<engine::content::SourceContents> contents(
      new (std::nothrow) engine::content::SourceContents());
  g_tests.check((contents != nullptr) &&
                    !engine::runtime::editor_source_contents(kSource,
                                                             contents.get()) &&
                    (contents->state ==
                     engine::content::SourceContents::State::NotRecorded),
                "the Contents lookup finds the real cook's record");
  const engine::core::ConsoleResult status =
      run(("asset_reimport_status " + std::to_string(id)).c_str());
  g_tests.check(status.ok && (std::strcmp(status.text, "succeeded") == 0),
                "asset_reimport_status reports success");
  engine::math::Vec3 scaled{};
  g_tests.check(engine::tests::run_frames_until(
                    pipeline,
                    [&]() {
                      return half_extents(&scaled) &&
                             (scaled.x == 2.0F * first.x);
                    }),
                "the reimported mesh replaces the loaded one");
  g_tests.check((scaled.y == 2.0F * first.y) && (scaled.z == 2.0F * first.z),
                "every extent doubles, exactly");
  check_up_to_date(pipeline, queue);

  // A source that no longer cooks keeps the previous output and mesh.
  const fs::path mesh = engine::tests::prop_file(kProject, "prop.mesh");
  const std::string before = read_bytes(mesh);
  write_bytes(engine::tests::prop_file(kProject, "prop.gltf"), "{ not a glTF");
  const auto failing = queue.request(kSource);
  g_tests.check(failing.has_value() && run_job(pipeline, queue, *failing),
                "the failing reimport finishes");
  const ReimportJob *failed =
      failing.has_value() ? queue.find(*failing) : nullptr;
  g_tests.check(
      (failed != nullptr) && (failed->state == ReimportState::Failed) &&
          (failed->exitCode != 0) &&
          (std::strcmp(failed->message, "failed to parse glTF file") == 0),
      "it fails with the packer's diagnostic");
  g_tests.check(read_bytes(mesh) == before,
                "the previous output is kept byte for byte");
  g_tests.check(engine::tests::run_poll_sweeps(pipeline),
                "the poll sweeps after the failed reimport");
  engine::math::Vec3 kept{};
  g_tests.check(half_extents(&kept) && (kept.x == scaled.x) &&
                    (kept.y == scaled.y) && (kept.z == scaled.z),
                "the previous mesh keeps serving");
}

/// Bootstraps the engine on the project and runs the checks.
void run_engine() {
  engine::runtime::EditorBridge bridge{};
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  engine::runtime::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = kProject;
  const std::string engineRoot = engine::tests::engine_root_path();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = kProject;
  config.editorScenePath = "editor_reimport_missing.scene";
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    std::unique_ptr<ReimportQueue> queue(new (std::nothrow) ReimportQueue());
    engine::EnginePipeline pipeline;
    if ((queue == nullptr) ||
        !engine::editor::register_reimport_commands(queue.get())) {
      g_tests.fail("register the reimport commands");
    } else if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      run_checks(pipeline, *queue);
    }
    if (queue != nullptr) {
      queue->finish(engine::editor::kReimportShutdownWaitNs);
      static_cast<void>(engine::core::console_unregister("asset_reimport",
                                                         queue.get()));
      static_cast<void>(engine::core::console_unregister(
          "asset_reimport_status", queue.get()));
    }
    pipeline.teardown();
    engine::shutdown();
  }
  engine::runtime::set_editor_bridge(nullptr);
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  check_warning_lines();
  check_failure_text();
  static_cast<void>(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                                   ENGINE_TEST_ASSET_PACKER));
  std::error_code copyEc{};
  if (!engine::tests::write_prop_project(kProject, ENGINE_TEST_SOURCE_GLTF) ||
      !fs::copy_file(engine::tests::prop_file(kProject, "prop.gltf"),
                     engine::tests::prop_file(kProject, "fresh.gltf"),
                     copyEc) ||
      (engine::tests::run_tool({ENGINE_TEST_ASSET_PACKER, "--init-meta",
                                kProject}) != 0) ||
      (engine::tests::run_tool(
           {ENGINE_TEST_ASSET_PACKER,
            engine::tests::prop_file(kProject, "prop.gltf").string(),
            engine::tests::prop_file(kProject, "prop.mesh").string()}) != 0)) {
    g_tests.fail("write and cook the project");
    return g_tests.finish("editor reimport tests");
  }
  run_engine();
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  return g_tests.finish("editor reimport tests");
}
