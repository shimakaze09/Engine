// Verifies that the editor cooks an authored surface, on a reimport and on
// a rename, with the shader compiler shipped beside its asset packer
// (#1612): with an editor bridge published and the production pipeline
// running headless, the asset_reimport and asset_move commands run the
// real asset packer from a folder laid out as the build lays it out, a
// fake compiler in its shader_tools/ (tests/unit/fake_shaderc_main.cpp).
//
// - With no shader_tools/ beside the packer, as in an engine built without
//   the compiler, a cooked surface's reimport and rename are refused with
//   what to do about it and nothing changed; a surface never cooked needs
//   no compiler and is renamed.
// - A reimport writes the surface's binaries and its index where the
//   shader system finds them; a rename cooks it under its new name and
//   keeps its id.
// - A surface that does not compile keeps its previous cook, and the end
//   of the compiler's output, which is longer than the editor captures, is
//   what the reimport's job and the rename's failure say.
// - A move waits for the reimport that is running, whose files it moves,
//   and the ones still waiting cook their sources where they went.
// - A surface copied in under the name of a deleted one, whose cook is still
//   there, is imported by the editor itself, and the cook is then its own; so
//   is one renamed outside the editor with its cook, whose index has the names
//   its binaries had.
// - One edited outside the editor is cooked again by the editor itself, and so
//   is each of them when a header changed that their cooks read, and one when
//   a file it was cooked to is gone (#150).
//
// With --shipped-tools the suite runs one rename through the packer, the
// compiler and the bgfx headers as this build shipped them, so the layout
// the build makes is the one the editor looks for. Each wait is a bounded
// harness timeout; no elapsed time is asserted.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <vector>

#include "editor_asset_index.h"
#include "editor_asset_move.h"
#include "editor_asset_packer.h"
#include "editor_asset_refresh.h"
#include "editor_reimport.h"
#include "editor_session.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/asset_identity.h"
#include "engine/core/console.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"

#include "../asset_root.h"
#include "../environment.h"
#include "../model_files.h"
#include "../test_harness.h"
#include "../tool_run.h"
#include "cooked_mesh_project.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif
#ifndef ENGINE_TEST_FAKE_SHADERC
#error "ENGINE_TEST_FAKE_SHADERC names the fake shader compiler"
#endif
#ifndef ENGINE_TEST_SURFACE
#error "ENGINE_TEST_SURFACE names a surface that compiles"
#endif

namespace {

namespace fs = std::filesystem;
using engine::core::ConsoleResult;
using engine::editor::ReimportJob;
using engine::editor::ReimportQueue;
using engine::editor::ReimportRefusal;
using engine::editor::ReimportState;

#if defined(_WIN32)
constexpr const char *kExe = ".exe";
#else
constexpr const char *kExe = "";
#endif

engine::tests::TestContext g_tests{};

/// The scratch folder holding the packer's copy, and the project; each run
/// mode has its own, since ctest may run the two at once.
fs::path g_tools{};
fs::path g_project{};

/// `relative` in the project, as a path from the working directory.
std::string in_project(const char *relative) {
  return (g_project / relative).generic_string();
}

/// `relative` in the project, as an agent names it: by its path in the
/// project, which is not the folder the editor runs in (#1615).
std::string asset_path(const char *relative) {
  return std::string("assets/") + relative;
}

/// The cooked file of the surface `relative` ending in `suffix`.
std::string cooked(const char *relative, const char *suffix) {
  const fs::path source(relative);
  return in_project((source.parent_path() / "bgfx/cooked" /
                     (source.filename().string() + suffix))
                        .generic_string()
                        .c_str());
}

/// The one binary every host's cook makes, whatever profiles it has.
constexpr const char *kBinary = ".default.spirv.bin";

/// A surface whose text says `what`, for a cook to carry.
void write_surface(const char *relative, const std::string &what) {
  std::ofstream out(in_project(relative), std::ios::binary | std::ios::trunc);
  out << "// " << what << "\nENGINE_PARAM_FLOAT(u_glow, 0.5);\n";
}

std::string read_bytes(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

bool file_holds(const std::string &path, const char *text) {
  return read_bytes(path).find(text) != std::string::npos;
}

/// Every file under the project with its size, so a refusal can show it
/// changed nothing.
std::string project_tree() {
  std::string listing;
  std::error_code ec{};
  for (fs::recursive_directory_iterator it(g_project, ec), end;
       !ec && (it != end); it.increment(ec)) {
    std::error_code sizeEc{};
    listing += it->path().generic_string() + " " +
               (it->is_regular_file()
                    ? std::to_string(fs::file_size(it->path(), sizeEc))
                    : std::string("folder")) +
               "\n";
  }
  return listing;
}

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

/// Runs `line` on the console and returns its result.
ConsoleResult run(const std::string &line) {
  ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line.c_str(), &result));
  return result;
}

ConsoleResult move_asset(const char *from, const char *to) {
  return run("asset_move " + asset_path(from) + " " + asset_path(to));
}

/// Whether `text` tells the author how to get a shader compiler.
bool names_the_remedy(const char *text) {
  return std::strstr(text, "ENGINE_BGFX_SHADERC=ON") != nullptr;
}

/// The identity of the surface `relative`; nil when it has none.
engine::core::AssetGuid surface_guid(const char *relative) {
  engine::content::AssetSidecar sidecar{};
  return (engine::content::read_asset_sidecar(in_project(relative).c_str(),
                                              &sidecar) ==
          engine::content::SidecarReadResult::Ok)
             ? sidecar.guid
             : engine::core::AssetGuid{};
}

/// The id the catalog gives the surface `relative`'s identity, 0 when it
/// has none.
std::uint64_t surface_id(const char *relative) {
  const engine::core::AssetGuid guid = surface_guid(relative);
  return engine::core::asset_guid_is_valid(guid)
             ? engine::runtime::editor_asset_id(
                   engine::core::AssetRef{guid, 0U})
             : 0U;
}

/// The catalogued path of asset `id`, or "".
std::string display_path(std::uint64_t id) {
  char path[260] = {};
  return engine::runtime::editor_asset_display_path(id, path, sizeof(path))
             ? std::string(path)
             : std::string();
}

/// Runs frames, the queue advancing before each as the editor's frame
/// does, until job `id` has finished, and returns it; nullptr on the
/// harness timeout.
const ReimportJob *run_job(engine::EnginePipeline &pipeline,
                           ReimportQueue &queue, std::uint32_t id) {
  const bool finished = engine::tests::run_frames_until(
      pipeline,
      [&queue]() {
        static_cast<void>(queue.update(engine::core::platform_ticks_ns()));
      },
      [&queue, id]() {
        const ReimportJob *job = queue.find(id);
        return (job != nullptr) && ((job->state == ReimportState::Succeeded) ||
                                    (job->state == ReimportState::Failed));
      });
  return finished ? queue.find(id) : nullptr;
}

/// Queues a cook of the surface `relative` and runs it to its end.
const ReimportJob *reimport(engine::EnginePipeline &pipeline,
                            ReimportQueue &queue, const char *relative) {
  const auto id = queue.request(in_project(relative).c_str());
  return id.has_value() ? run_job(pipeline, queue, *id) : nullptr;
}

void check_without_compiler(ReimportQueue &queue) {
  const auto refused = queue.request(in_project("fx/glow.surface").c_str());
  g_tests.check(!refused.has_value() &&
                    (refused.error() == ReimportRefusal::NoShaderCompiler),
                "without a shader compiler a surface's reimport is refused");
  const std::string before = project_tree();
  const ConsoleResult asked =
      run("asset_reimport " + asset_path("fx/glow.surface"));
  const ConsoleResult rename = move_asset("fx/glow.surface", "fx/lamp.surface");
  g_tests.check(!asked.ok && names_the_remedy(asked.error) && !rename.ok &&
                    names_the_remedy(rename.error),
                "a reimport and a rename both say how to get one");
  g_tests.check(project_tree() == before, "neither changed a file");
  g_tests.check(move_asset("fx/plain.surface", "fx/spark.surface").ok &&
                    fs::exists(in_project("fx/spark.surface")),
                "a surface never cooked is renamed without one");
}

void check_reimport(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  write_surface("fx/glow.surface", "second generation");
  const ReimportJob *job = reimport(pipeline, queue, "fx/glow.surface");
  g_tests.check((job != nullptr) && (job->state == ReimportState::Succeeded) &&
                    (job->output == cooked("fx/glow.surface", ".index")),
                "a surface's reimport writes its cooked index");
  g_tests.check(
      file_holds(cooked("fx/glow.surface", kBinary), "second generation"),
      "its binaries are compiled from the surface as saved");
  const std::string absolute =
      fs::absolute(in_project("fx/glow.surface")).string();
  g_tests.check(queue.latest_for(absolute.c_str()) == job,
                "the job is the source's however its path is spelled");
}

void check_broken_surface(engine::EnginePipeline &pipeline,
                          ReimportQueue &queue) {
  constexpr const char *kReason = "the reason comes last";
  write_surface("fx/glow.surface", "FAKE_SHADERC_FAIL_LOUDLY");
  const std::string before = project_tree();
  const ReimportJob *job = reimport(pipeline, queue, "fx/glow.surface");
  g_tests.check((job != nullptr) && (job->state == ReimportState::Failed) &&
                    (std::strstr(job->message, kReason) != nullptr) &&
                    (std::strstr(job->message, "did not compile") != nullptr),
                "a surface that does not compile fails with the end of what "
                "the compiler said");
  const ConsoleResult rename = move_asset("fx/glow.surface", "fx/lamp.surface");
  g_tests.check(!rename.ok &&
                    (std::strstr(rename.error, "did not cook") != nullptr),
                "its rename fails and says the packer undid it");
  g_tests.check(
      (project_tree() == before) &&
          file_holds(cooked("fx/glow.surface", kBinary), "second generation"),
      "its previous cook is kept, and nothing was renamed");
}

void check_rename() {
  write_surface("fx/glow.surface", "third generation");
  const std::uint64_t id = surface_id("fx/glow.surface");
  g_tests.check((id != 0U) && (display_path(id) == "assets/fx/glow.surface"),
                "the surface is catalogued where it is");
  const ConsoleResult renamed =
      move_asset("fx/glow.surface", "fx/lamp.surface");
  g_tests.check(renamed.ok && (renamed.integer == 1),
                "a cooked surface is renamed in the editor");
  g_tests.check(
      file_holds(cooked("fx/lamp.surface", kBinary), "third generation") &&
          fs::exists(cooked("fx/lamp.surface", ".index")) &&
          !fs::exists(in_project("fx/glow.surface")) &&
          !fs::exists(cooked("fx/glow.surface", ".index")) &&
          !fs::exists(cooked("fx/glow.surface", kBinary)),
      "it is cooked again under its new name, and nothing is left under the "
      "old one");
  g_tests.check((surface_id("fx/lamp.surface") == id) &&
                    (display_path(id) == "assets/fx/lamp.surface"),
                "it keeps its id at its new path");
}

/// One surface cooks while another waits, and the folder holding both is
/// renamed.
void check_moves_and_jobs(engine::EnginePipeline &pipeline,
                          ReimportQueue &queue) {
  write_surface("fx/lamp.surface", "fourth generation");
  const auto running = queue.request(in_project("fx/lamp.surface").c_str());
  static_cast<void>(queue.update(engine::core::platform_ticks_ns()));
  const auto waiting = queue.request(in_project("fx/spark.surface").c_str());
  if (!running.has_value() || !waiting.has_value()) {
    g_tests.fail("queue two reimports");
    return;
  }
  const ConsoleResult moved = move_asset("fx", "looks");
  const ReimportJob *first = queue.find(*running);
  const ReimportJob *second = queue.find(*waiting);
  std::error_code ec{};
  g_tests.check(moved.ok && (first != nullptr) &&
                    (first->state == ReimportState::Succeeded) &&
                    !fs::exists(in_project("fx")) &&
                    file_holds(cooked("looks/lamp.surface", kBinary),
                               "fourth generation"),
                "a move waits for the reimport that is running, and what it "
                "cooked moves too");
  g_tests.check(
      (second != nullptr) && (second->state == ReimportState::Queued) &&
          fs::equivalent(second->source, in_project("looks/spark.surface"), ec),
      "a reimport still waiting follows its source");
  g_tests.check(queue.update(engine::core::platform_ticks_ns()),
                "the next update reports the reimport the move waited for");
  second = run_job(pipeline, queue, *waiting);
  g_tests.check((second != nullptr) &&
                    (second->state == ReimportState::Succeeded) &&
                    fs::exists(cooked("looks/spark.surface", ".index")) &&
                    !fs::exists(in_project("fx")),
                "and cooks it where it is now");
  g_tests.check(queue.latest_for(in_project("looks/spark.surface").c_str()) ==
                    second,
                "its job is the source's at its new path");
}

/// Has the editor look at the project, and runs frames with its own work of
/// one, on the queue of its session, until that is done. False on the harness
/// timeout.
bool let_editor_work(engine::EnginePipeline &pipeline) {
  using engine::editor::editor_session;
  static std::uint64_t nowNs = 1U;
  engine::editor::look_for_asset_changes();
  return engine::tests::run_frames_until(
      pipeline,
      []() {
        nowNs += 250ULL * 1000000ULL;
        engine::editor::update_project_assets(nowNs);
      },
      []() {
        return editor_session().imports.idle() &&
               editor_session().reimport.idle() &&
               (editor_session().assetRefresh.lookAtNs == 0U);
      });
}

/// Another surface under the name of one that was deleted with its .meta but
/// not its cook: its text is even the same, so nothing but its identity tells
/// that the cook is not its own.
void check_name_taken_over(engine::EnginePipeline &pipeline) {
  using engine::editor::editor_session;
  constexpr const char *kSurface = "looks/lamp.surface";
  const std::string stamp = cooked(kSurface, ".index.cookstamp");
  const engine::core::AssetGuid deleted = surface_guid(kSurface);
  std::error_code ec{};
  g_tests.check(
      fs::remove(in_project("looks/lamp.surface.meta"), ec) &&
          (engine::content::cook_stamp_source(stamp.c_str()) == deleted),
      "a deleted surface's cook is left under the name of another");
  const bool done = let_editor_work(pipeline);
  const engine::core::AssetGuid own = surface_guid(kSurface);
  g_tests.check(done && engine::core::asset_guid_is_valid(own) &&
                    !(own == deleted) &&
                    (engine::content::cook_stamp_source(stamp.c_str()) == own),
                "the editor gives that one an identity and cooks it");
  g_tests.check((editor_session().imports.status().imported == 1U) &&
                    (editor_session().imports.status().failed == 0U),
                "it alone, and once");
}

/// That surface renamed with all its cook made, by which its index names them.
void check_renamed_with_its_cook(engine::EnginePipeline &pipeline) {
  using engine::editor::editor_session;
  const fs::path folder = g_project / "looks";
  const std::string index = cooked("looks/torch.surface", ".index");
  const engine::core::AssetGuid guid = surface_guid("looks/lamp.surface");
  g_tests.check(
      engine::tests::rename_files_named_after(folder, "lamp", "torch") &&
          engine::tests::rename_files_named_after(folder / "bgfx" / "cooked",
                                                  "lamp", "torch") &&
          file_holds(index, "lamp.surface."),
      "a surface and its cook are renamed outside the editor");
  g_tests.check(let_editor_work(pipeline) &&
                    (surface_guid("looks/torch.surface") == guid) &&
                    file_holds(index, "torch.surface.") &&
                    !file_holds(index, "lamp.surface.") &&
                    fs::exists(cooked("looks/torch.surface", kBinary)),
                "the editor cooks it by the name it has");
  g_tests.check((editor_session().imports.status().imported == 2U) &&
                    (editor_session().imports.status().failed == 0U),
                "once too");
}

/// That surface written by another program, and then a header that every
/// surface's cook reads, which lies outside the project, where only a refresh
/// looks.
void check_changed_outside(engine::EnginePipeline &pipeline) {
  using engine::editor::editor_session;
  constexpr const char *kSurface = "looks/torch.surface";
  write_surface(kSurface, "fifth generation");
  g_tests.check(let_editor_work(pipeline) &&
                    file_holds(cooked(kSurface, kBinary), "fifth generation") &&
                    (editor_session().imports.status().imported == 3U),
                "a surface edited outside the editor is cooked again, alone");
  const std::string stamp = cooked(kSurface, ".index.cookstamp");
  const std::string other = cooked("looks/spark.surface", ".index.cookstamp");
  const std::string before = read_bytes(stamp);
  const std::string otherBefore = read_bytes(other);
  std::ofstream(g_tools / "shader_tools" / "bgfx_shader.sh")
      << "// another stub\n";
  engine::editor::request_asset_refresh();
  g_tests.check(let_editor_work(pipeline) && (read_bytes(stamp) != before) &&
                    (read_bytes(other) != otherBefore) &&
                    (editor_session().imports.status().imported == 5U) &&
                    (editor_session().imports.status().failed == 0U),
                "so is each when a header changed that their cooks read");
  std::error_code ec{};
  g_tests.check(fs::remove(cooked(kSurface, kBinary), ec) &&
                    let_editor_work(pipeline) &&
                    file_holds(cooked(kSurface, kBinary), "fifth generation") &&
                    (editor_session().imports.status().imported == 6U),
                "and one when a file it was cooked to was deleted");
}

/// Ends the editor's own work, as closing the project does.
void stop_editor_work() {
  using engine::editor::editor_session;
  editor_session().reimport.finish(engine::editor::kReimportShutdownWaitNs);
  editor_session().imports.reset();
  editor_session().assetRefresh = engine::editor::AssetRefreshState{};
  engine::editor::asset_index_reset();
}

void check_sources() {
  using engine::editor::is_reimportable;
  g_tests.check(is_reimportable("fx/glow.surface") &&
                    is_reimportable("props/prop.gltf") &&
                    is_reimportable("props/prop.GLB"),
                "a surface and a model are cooked from the editor");
  g_tests.check(!is_reimportable("props/prop.mesh") &&
                    !is_reimportable("fx/pass.fs.sc") &&
                    !is_reimportable("fx/glow.png") &&
                    !is_reimportable("fx/glow") && !is_reimportable(nullptr),
                "a cooked output, an engine shader, an image and no file are "
                "not");
}

/// Puts the compiler and the headers prepared in the packer's folder
/// under the name the editor looks for.
bool ship_compiler() {
  std::error_code ec{};
  fs::rename(g_tools / "not_shipped", g_tools / "shader_tools", ec);
  return !ec;
}

void run_fake_checks(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  check_sources();
  check_without_compiler(queue);
  g_tests.check(ship_compiler(), "put the compiler beside the packer");
  check_reimport(pipeline, queue);
  check_broken_surface(pipeline, queue);
  check_rename();
  check_moves_and_jobs(pipeline, queue);
  check_name_taken_over(pipeline);
  check_renamed_with_its_cook(pipeline);
  check_changed_outside(pipeline);
  stop_editor_work();
}

/// A rename through the tools this build shipped: the surface, cooked for
/// one profile first, is cooked for every one of the host's under its new
/// name.
void run_shipped_checks(engine::EnginePipeline &, ReimportQueue &) {
  engine::editor::PackerTools tools{};
  g_tests.check(engine::editor::find_packer_tools(&tools) &&
                    tools.can_compile_shaders(),
                "the shader compiler, the headers and the engine's shader "
                "sources are where the editor looks");
  g_tests.check(engine::tests::run_tool(
                    {tools.packer, in_project("fx/glow.surface"),
                     cooked("fx/glow.surface", ".index"), "--shaderc",
                     tools.shaderCompiler, "--shader-include",
                     tools.shaderIncludes, "--engine-shaders",
                     tools.engineShaders, "--profiles", "spirv"}) == 0,
                "the surface cooks");
  const std::uint64_t id = surface_id("fx/glow.surface");
  const ConsoleResult renamed =
      move_asset("fx/glow.surface", "fx/lamp.surface");
  g_tests.check(renamed.ok && (id != 0U) &&
                    (surface_id("fx/lamp.surface") == id) &&
                    (display_path(id) == "assets/fx/lamp.surface"),
                "the editor renames it, keeping its id");
  g_tests.check(
      fs::exists(cooked("fx/lamp.surface", ".index")) &&
          fs::exists(cooked("fx/lamp.surface", kBinary)) &&
          fs::exists(cooked("fx/lamp.surface", ".default.glsl.bin")) &&
          !fs::exists(cooked("fx/glow.surface", ".index")) &&
          !fs::exists(cooked("fx/glow.surface", kBinary)),
      "it is cooked under its new name for the host's profiles");
}

using Checks = void (*)(engine::EnginePipeline &, ReimportQueue &);

/// Bootstraps the engine on the project and runs `checks`.
void run_engine(Checks checks) {
  engine::runtime::EditorBridge bridge{};
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  engine::runtime::set_editor_bridge(&bridge);
  const std::string project = g_project.generic_string();
  const std::string engineRoot = engine::tests::engine_root_path();
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = project.c_str();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = project.c_str();
  config.editorScenePath = "editor_surface_cook_missing.scene";
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    std::unique_ptr<ReimportQueue> queue(new (std::nothrow) ReimportQueue());
    engine::EnginePipeline pipeline;
    if ((queue == nullptr) ||
        !engine::editor::register_reimport_commands(queue.get()) ||
        !engine::editor::register_asset_move_command(queue.get())) {
      g_tests.fail("register the commands");
    } else if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      checks(pipeline, *queue);
    }
    if (queue != nullptr) {
      queue->finish(engine::editor::kReimportShutdownWaitNs);
      for (const char *name :
           {"asset_reimport", "asset_reimport_status", "asset_move"}) {
        static_cast<void>(engine::core::console_unregister(name, queue.get()));
      }
    }
    pipeline.teardown();
    engine::shutdown();
  }
  engine::runtime::set_editor_bridge(nullptr);
}

/// Copies the packer into its scratch folder, with the fake compiler and
/// a bgfx header in a folder the editor does not look in.
bool prepare_tools() {
  std::error_code ec{};
  fs::remove_all(g_tools, ec);
  const fs::path compiler = g_tools / "not_shipped";
  fs::create_directories(compiler, ec);
  const fs::path packer = g_tools / (std::string("asset_packer") + kExe);
  const bool copied =
      fs::copy_file(ENGINE_TEST_ASSET_PACKER, packer, ec) &&
      fs::copy_file(ENGINE_TEST_FAKE_SHADERC,
                    compiler / (std::string("shaderc") + kExe), ec);
  std::ofstream(compiler / "bgfx_shader.sh") << "// stub\n";
  static_cast<void>(engine::tests::set_environment(
      "ENGINE_ASSET_PACKER", fs::absolute(packer).string().c_str()));
  return copied && fs::exists(compiler / "bgfx_shader.sh");
}

/// Writes the project afresh, with an identity for each of its surfaces.
bool prepare_project(const std::vector<const char *> &surfaces) {
  std::error_code ec{};
  fs::remove_all(g_project, ec);
  fs::create_directories(g_project / "fx", ec);
  for (const char *surface : surfaces) {
    write_surface(surface, "first generation");
  }
  return !ec;
}

bool give_identities() {
  return engine::tests::run_tool({ENGINE_TEST_ASSET_PACKER, "--init-meta",
                                  g_project.generic_string()}) == 0;
}

/// The fake-compiler project: one surface cooked, one never.
bool prepare_fake_run() {
  g_tools = "editor_surface_cook_tools";
  g_project = "editor_surface_cook_project";
  const std::string compiler =
      (g_tools / "not_shipped" / (std::string("shaderc") + kExe)).string();
  return prepare_tools() &&
         prepare_project({"fx/glow.surface", "fx/plain.surface"}) &&
         give_identities() &&
         (engine::tests::run_tool(
              {ENGINE_TEST_ASSET_PACKER, in_project("fx/glow.surface"),
               cooked("fx/glow.surface", ".index"), "--shaderc", compiler,
               "--shader-include", (g_tools / "not_shipped").string(),
               "--engine-shaders",
               engine::tests::engine_root_path() + "/shaders/bgfx"}) == 0);
}

/// The shipped-tools project: a surface that compiles, never cooked.
bool prepare_shipped_run() {
  g_project = "editor_surface_shipped_project";
  static_cast<void>(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                                   ENGINE_TEST_ASSET_PACKER));
  std::error_code ec{};
  return prepare_project({}) &&
         fs::copy_file(ENGINE_TEST_SURFACE, g_project / "fx/glow.surface",
                       ec) &&
         give_identities();
}

} // namespace

int main(int argc, char **argv) {
  const bool shipped =
      (argc > 1) && (std::strcmp(argv[1], "--shipped-tools") == 0);
  if (shipped ? !prepare_shipped_run() : !prepare_fake_run()) {
    g_tests.fail("write the tools and the project");
    return g_tests.finish("editor surface cook tests");
  }
  run_engine(shipped ? &run_shipped_checks : &run_fake_checks);
  std::error_code ec{};
  fs::remove_all(g_project, ec);
  if (!shipped) {
    fs::remove_all(g_tools, ec);
  }
  return g_tests.finish("editor surface cook tests");
}
