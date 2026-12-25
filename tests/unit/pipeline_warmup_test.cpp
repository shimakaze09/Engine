// Pins when the pipeline warm-up draws and what (pipeline_warmup.h), frame
// by frame, with the World, the job graph and the scan the runtime uses and
// stand-ins for the renderer's flush and the device: one of each effect
// first, a mirrored decal among them, and nothing else before them, then one
// kind of draw a frame until the World holds no other, several a frame of a
// World looked at whole while it hurries, all of it again when the passes
// change, again a few times what the device dropped, and nothing on a frame
// that loses its off-screen work or has too few passes left, on a device that
// draws nothing or while the cvar is off.
// The same with no worker, one and three beside the main thread, which the
// scan then runs on.

#include "../fake_render_device.h"
#include "../test_harness.h"
#include "draw_kind_stage.h"
#include "engine/core/cvar.h"
#include "engine/core/job_system.h"
#include "engine/core/logging.h"
#include "engine/math/transform.h"
#include "engine/math/world_component_types.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/scene_capture.h"
#include "engine/renderer/view_post.h"
#include "pipeline_warmup.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace {

/// What one flush was given.
struct Flush final {
  engine::renderer::RenderViewId view = engine::renderer::RenderViewId::Game;
  bool effects = false;
  bool bothLightsShadowed = false;
  /// The palettes set while it ran.
  std::size_t palettes = 0U;
  /// The meshes of its draws, the scene passes' and the overlay pass's.
  std::vector<std::uint32_t> scene;
  std::vector<std::uint32_t> overlay;
};

std::vector<Flush> g_flushes;
/// What the stand-ins below answer.
std::uint64_t g_stamp = 1U;
const char *g_failure = nullptr;
std::size_t g_palettes = 0U;
bool g_appliesReset = false;
/// Whether the device drops something from each flush, and what it dropped.
bool g_dropping = false;
std::uint64_t g_dropped = 0U;
/// The passes the device says the frame may still open.
std::uint32_t g_passesFree = 0U;

std::vector<std::uint32_t>
meshes_of(const engine::renderer::CommandBufferView &view) {
  std::vector<std::uint32_t> meshes;
  meshes.reserve(view.count);
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    meshes.push_back(view.data[i].mesh.id);
  }
  return meshes;
}

/// Whether a view draws one of each effect: a particle of both blend modes, a
/// decal and a mirrored one.
bool draws_effects(const engine::renderer::RenderViewDesc &view) {
  return (view.particles != nullptr) && (view.particles->batchCount == 2U) &&
         (view.decals != nullptr) && (view.decals->count == 2U) &&
         !engine::math::mirrors(view.decals->decals[0].boxToWorld) &&
         engine::math::mirrors(view.decals->decals[1].boxToWorld);
}

} // namespace

namespace engine::renderer {

void flush_renderer_view(const RenderViewDesc &view, CommandBufferView commands,
                         const GpuMeshRegistry *, float,
                         const SceneLightData &lights,
                         CommandBufferView auxiliary) noexcept {
  Flush flush{};
  flush.view = view.id;
  flush.effects = draws_effects(view);
  flush.bothLightsShadowed =
      (lights.spotLightCount == 1U) && lights.spotLights[0].castShadow &&
      (lights.pointLightCount == 1U) && lights.pointLights[0].castShadow;
  flush.palettes = g_palettes;
  flush.scene = meshes_of(commands);
  flush.overlay = meshes_of(auxiliary);
  g_flushes.push_back(flush);
  g_dropped += g_dropping ? 3U : 0U;
}

const char *scene_rendering_failure() noexcept { return g_failure; }
std::uint64_t view_pipelines_stamp() noexcept { return g_stamp; }
void set_skin_palettes(const SkinPalette *, std::size_t count) noexcept {
  g_palettes = count;
}
std::size_t skin_palette_count() noexcept { return g_palettes; }
TextureHandle scene_capture_texture_handle(std::size_t) noexcept {
  return kInvalidTextureHandle;
}

} // namespace engine::renderer

namespace {

using engine::content::AssetId;
using engine::renderer::ViewPostSettings;
using engine::runtime::PipelineWarmup;
using engine::tests::DrawKindStage;
using engine::tests::TestContext;

/// Flushes that start over after a failed one, before the warm-up goes on.
constexpr std::size_t kTries = 4U;

engine::renderer::DeviceDebugStats debug_stats() noexcept {
  engine::renderer::DeviceDebugStats stats{};
  stats.droppedOperations = g_dropped;
  return stats;
}

bool applies_reset() noexcept { return g_appliesReset; }
std::uint32_t passes_free() noexcept { return g_passesFree; }

/// A device that draws, and no flush yet.
void reset_renderer() {
  engine::tests::reset_fake_device();
  engine::tests::fake_device().debug_stats = &debug_stats;
  engine::tests::fake_device().frame_applies_reset = &applies_reset;
  g_flushes.clear();
  g_stamp = 1U;
  g_failure = nullptr;
  g_palettes = 0U;
  g_appliesReset = false;
  g_dropping = false;
  g_dropped = 0U;
}

void begin_prep(void *world) noexcept {
  static_cast<engine::runtime::World *>(world)->begin_render_prep_phase();
}
void begin_render(void *world) noexcept {
  static_cast<engine::runtime::World *>(world)->begin_render_phase();
}

/// One frame: the scan between the jobs that begin the World's phases, then
/// the draw, whose Game view finishes its image as `post` says.
bool run_frame(const DrawKindStage &stage, PipelineWarmup &warmup,
               const ViewPostSettings *post = nullptr) noexcept {
  if (!engine::core::begin_frame_graph()) {
    return false;
  }
  const engine::core::JobHandle prep =
      engine::core::submit({&begin_prep, stage.world.get()});
  const engine::core::JobHandle render =
      engine::core::submit({&begin_render, stage.world.get()});
  const bool queued = engine::core::add_dependency(prep, render) &&
                      warmup.enqueue_scan(stage.sources(), prep, render);
  engine::core::wait_all();
  const bool ended = static_cast<bool>(engine::core::end_frame_graph());
  stage.world->end_frame_phase();
  warmup.draw(*stage.meshes, post);
  return queued && ended;
}

bool run_frames(const DrawKindStage &stage, PipelineWarmup &warmup,
                int count) noexcept {
  bool ran = true;
  for (int frame = 0; frame < count; ++frame) {
    ran = run_frame(stage, warmup) && ran;
  }
  return ran;
}

/// Three kinds on four entities, one of them an overlay.
std::vector<AssetId> add_scene(const DrawKindStage &stage) {
  std::vector<AssetId> meshes = stage.add_variants(3U);
  static_cast<void>(stage.add_object(meshes[0]));
  static_cast<void>(stage.add_object(meshes[1]));
  static_cast<void>(
      stage.add_object(meshes[2], engine::tests::kStageOverlayLayer));
  static_cast<void>(stage.add_object(meshes[0]));
  return meshes;
}

void check_order(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the order");
    return;
  }
  reset_renderer();
  static_cast<void>(add_scene(stage));
  PipelineWarmup warmup{};
  test.check(run_frame(stage, warmup) && (g_flushes.size() == 1U),
             "the first frame draws into the hidden view");
  test.check((g_flushes[0].view == engine::renderer::RenderViewId::Warmup) &&
                 g_flushes[0].effects && g_flushes[0].scene.empty() &&
                 g_flushes[0].overlay.empty(),
             "both blend modes of particles and two decals, before any kind");
  test.check(!warmup.settled() && (warmup.kinds_ready() == 0U),
             "nothing is ready before the World was looked at");
  test.check(run_frame(stage, warmup) && (g_flushes.size() == 2U) &&
                 (warmup.kinds_ready() == 1U) &&
                 (warmup.kinds_waiting() == 2U) && !warmup.settled(),
             "then one kind a frame, the others waiting");
  test.check(run_frames(stage, warmup, 2) && (g_flushes.size() == 4U) &&
                 (warmup.kinds_ready() == 3U) && (warmup.kinds_waiting() == 0U),
             "until none waits");
  if (g_flushes.size() == 4U) {
    test.check((g_flushes[1].scene.size() == 3U) &&
                   (g_flushes[2].scene.size() == 3U) &&
                   (g_flushes[1].scene[0] != g_flushes[2].scene[0]) &&
                   g_flushes[3].scene.empty() &&
                   (g_flushes[3].overlay.size() == 3U),
               "each kind in the list of the passes that draw it");
    bool same = true;
    for (const Flush &flush : g_flushes) {
      same = same && flush.bothLightsShadowed && (flush.palettes == 1U);
    }
    test.check(same, "all under a spot and a point light that cast shadows, "
                     "with a palette at hand");
  }
  test.check(run_frames(stage, warmup, 5) && (g_flushes.size() == 4U) &&
                 warmup.settled(),
             "with every kind drawn there is nothing left to do");
  test.check(g_palettes == 0U, "the frame's own palettes stay none");
}

/// Behind a loading screen: a World of more entities than one frame looks
/// at otherwise, whose five kinds are all at its end.
void check_hurry(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the hurry");
    return;
  }
  reset_renderer();
  const std::vector<AssetId> meshes = stage.add_variants(5U);
  constexpr int kPlainEntities = 600;
  for (int i = 0; i < kPlainEntities; ++i) {
    static_cast<void>(stage.add_object(engine::content::kInvalidAssetId));
  }
  for (const AssetId mesh : meshes) {
    static_cast<void>(stage.add_object(mesh));
  }
  PipelineWarmup warmup{};
  warmup.hurry(true);
  static_cast<void>(run_frame(stage, warmup));
  test.check((g_flushes.size() == 1U) && g_flushes[0].effects,
             "in a hurry the effects still come first");
  static_cast<void>(run_frame(stage, warmup));
  test.check((warmup.kinds_ready() == 4U) && (warmup.kinds_waiting() == 1U),
             "then a whole World is looked at, and four kinds drawn");
  static_cast<void>(run_frame(stage, warmup));
  test.check((g_flushes.size() == 3U) && (warmup.kinds_ready() == 5U) &&
                 warmup.settled(),
             "so three frames see all of it");

  warmup.hurry(false);
  ++g_stamp;
  static_cast<void>(run_frames(stage, warmup, 2));
  test.check((warmup.kinds_ready() == 0U) && (warmup.kinds_waiting() == 0U),
             "without it a frame looks at a part");
  static_cast<void>(run_frames(stage, warmup, 2));
  test.check(warmup.kinds_ready() == 1U, "and draws one kind");
}

/// A scene's characters keep the palettes the frame gave them.
void check_palettes(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the palettes");
    return;
  }
  reset_renderer();
  g_palettes = 5U;
  PipelineWarmup warmup{};
  test.check(run_frame(stage, warmup) && (g_flushes.size() == 1U) &&
                 (g_flushes[0].palettes == 5U) && (g_palettes == 5U),
             "palettes that are set are used and left alone");
}

void check_passes_change(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the change of passes");
    return;
  }
  reset_renderer();
  static_cast<void>(add_scene(stage));
  PipelineWarmup warmup{};
  static_cast<void>(run_frames(stage, warmup, 8));
  test.check(warmup.settled(), "the scene is ready");
  g_flushes.clear();
  ++g_stamp;
  test.check(run_frame(stage, warmup) && (g_flushes.size() == 1U) &&
                 g_flushes[0].effects && !warmup.settled() &&
                 (warmup.kinds_ready() == 0U),
             "other passes start it over with the effects");
  static_cast<void>(run_frames(stage, warmup, 7));
  test.check((g_flushes.size() == 4U) && warmup.settled(),
             "and every kind is drawn again");
  g_flushes.clear();
  ViewPostSettings blurred{};
  blurred.motionBlur.enabled = true;
  test.check(run_frame(stage, warmup, &blurred) && (g_flushes.size() == 1U) &&
                 g_flushes[0].effects,
             "motion blur, which reads the velocity pass, is such a change");
}

/// What the device drops leaves pipelines unmade, so the same is drawn
/// again; a device that always drops something must not hold it up.
void check_drops(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the drops");
    return;
  }
  reset_renderer();
  static_cast<void>(add_scene(stage));
  PipelineWarmup warmup{};
  g_dropping = true;
  static_cast<void>(run_frames(stage, warmup, 2));
  test.check((g_flushes.size() == 2U) && g_flushes[1].effects,
             "effects the device dropped are drawn again");
  g_dropping = false;
  static_cast<void>(run_frames(stage, warmup, 2));
  test.check((g_flushes.size() == 4U) && g_flushes[2].effects &&
                 !g_flushes[3].effects && (warmup.kinds_ready() == 1U),
             "until it takes them");
  g_flushes.clear();
  g_dropping = true;
  static_cast<void>(run_frames(stage, warmup, static_cast<int>(kTries) - 1));
  test.check((warmup.kinds_ready() == 1U) && (warmup.kinds_waiting() == 2U),
             "a kind it dropped is not ready");
  static_cast<void>(run_frame(stage, warmup));
  test.check((g_flushes.size() == kTries) && (warmup.kinds_ready() == 2U),
             "after a few tries it is left at that");
  bool same = true;
  for (const Flush &flush : g_flushes) {
    same = same && (flush.scene == g_flushes[0].scene);
  }
  test.check(same, "all of them of that kind");
}

/// A mesh that goes between the look and the draw.
void check_mesh_gone(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the mesh that goes");
    return;
  }
  reset_renderer();
  const std::vector<AssetId> meshes = stage.add_variants(2U);
  static_cast<void>(stage.add_object(meshes[0]));
  static_cast<void>(stage.add_object(meshes[1]));
  PipelineWarmup warmup{};
  static_cast<void>(run_frames(stage, warmup, 2));
  test.check(warmup.kinds_waiting() == 1U, "the second kind waits its turn");
  engine::renderer::unload_gpu_mesh(
      stage.meshes.get(),
      engine::renderer::peek_mesh_asset(stage.database.get(), meshes[1]));
  static_cast<void>(run_frames(stage, warmup, 3));
  test.check((g_flushes.size() == 2U) && (warmup.kinds_ready() == 1U) &&
                 (warmup.kinds_waiting() == 0U),
             "a kind whose mesh has gone is not drawn");
  const engine::renderer::MeshHandle again =
      engine::renderer::register_gpu_mesh(stage.meshes.get(),
                                          engine::tests::mesh_variant(1U));
  static_cast<void>(engine::renderer::set_mesh_asset_state(
      stage.database.get(), meshes[1], engine::content::AssetState::Ready,
      again));
  static_cast<void>(run_frames(stage, warmup, 3));
  test.check((g_flushes.size() == 3U) && (warmup.kinds_ready() == 2U),
             "and is once the mesh is back");
}

/// Everything that keeps the warm-up from drawing, and then does not.
void check_held(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for what holds it");
    return;
  }
  reset_renderer();
  static_cast<void>(add_scene(stage));
  PipelineWarmup warmup{};
  const auto held = [&]() noexcept {
    return run_frames(stage, warmup, 3) && g_flushes.empty() &&
           (warmup.kinds_waiting() == 0U) && !warmup.settled();
  };
  static_cast<void>(engine::core::cvar_set_bool("r_pipeline_warmup", false));
  test.check(held(), "nothing is drawn while r_pipeline_warmup is off");
  static_cast<void>(engine::core::cvar_set_bool("r_pipeline_warmup", true));
  engine::tests::fake_log().present = false;
  test.check(held(), "nor without a device");
  engine::tests::fake_log().present = true;
  engine::tests::fake_device().caps.draws = false;
  test.check(held(), "nor on one that draws nothing");
  engine::tests::fake_device().caps.draws = true;
  g_failure = "a shader did not load";
  test.check(held(), "nor once the renderer cannot draw scenes");
  g_failure = nullptr;
  g_appliesReset = true;
  test.check(held(), "nor on a frame that resets the swapchain");
  g_appliesReset = false;
  test.check(run_frames(stage, warmup, 8) && warmup.settled(),
             "it goes on once nothing does");
}

/// A frame with too few passes left for the hidden view keeps them for what
/// is drawn after it, and the warm-up goes on in the next that has enough.
void check_passes_left(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the passes left");
    return;
  }
  reset_renderer();
  static_cast<void>(add_scene(stage));
  PipelineWarmup warmup{};
  engine::tests::fake_device().frame_passes_free = &passes_free;
  g_passesFree = PipelineWarmup::kPassesPerFlush - 1U;
  test.check(run_frames(stage, warmup, 3) && g_flushes.empty() &&
                 !warmup.settled(),
             "one pass too few holds the effects back");
  g_passesFree = PipelineWarmup::kPassesPerFlush;
  test.check(run_frames(stage, warmup, 2) && (g_flushes.size() == 2U) &&
                 g_flushes[0].effects && (warmup.kinds_ready() == 1U),
             "with exactly enough it starts");
  g_passesFree = 0U;
  test.check(run_frames(stage, warmup, 6) && (g_flushes.size() == 2U) &&
                 (warmup.kinds_waiting() == 2U) && !warmup.settled(),
             "the kinds left wait out the full frames");
  g_passesFree = PipelineWarmup::kPassesPerFlush;
  test.check(run_frames(stage, warmup, 3) && (g_flushes.size() == 4U) &&
                 warmup.settled(),
             "and are drawn after them");
}

/// Counts the warnings the warm-up logs.
void count_warnings(engine::core::LogLevel level, const char *,
                    const char *text, void *count) noexcept {
  if ((level == engine::core::LogLevel::Warning) &&
      (std::strstr(text, "pipeline warm-up") != nullptr)) {
    ++*static_cast<int *>(count);
  }
}

/// A device that drops something from every flush costs one line of the log.
void check_drops_logged(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the log");
    return;
  }
  reset_renderer();
  static_cast<void>(add_scene(stage));
  int warnings = 0;
  test.check(engine::core::log_register_sink(&count_warnings, &warnings),
             "the log is listened to");
  PipelineWarmup warmup{};
  g_dropping = true;
  static_cast<void>(run_frames(stage, warmup, 30));
  engine::core::log_unregister_sink(&count_warnings, &warnings);
  test.check((g_flushes.size() == (4U * kTries)) && (warnings == 1) &&
                 (warmup.kinds_ready() == 3U),
             "what a device always drops is said once and held up by nothing");
}

void do_nothing(void *) noexcept {}

/// A frame graph with no room left takes no scan, and the caller is told.
void check_full_graph(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for a full graph");
    return;
  }
  reset_renderer();
  static_cast<void>(add_scene(stage));
  PipelineWarmup warmup{};
  // The first frame draws the effects; each one after it queues a scan.
  test.check(run_frame(stage, warmup) && engine::core::begin_frame_graph(),
             "a graph opens once the warm-up has started");
  const engine::core::JobHandle first =
      engine::core::submit({&do_nothing, nullptr});
  engine::core::JobHandle last = first;
  for (std::size_t jobs = 1U; jobs < engine::core::kMaxJobs; ++jobs) {
    last = engine::core::submit({&do_nothing, nullptr});
  }
  test.check(engine::core::is_valid_handle(last) &&
                 !warmup.enqueue_scan(stage.sources(), first, last),
             "a scan that no longer fits the graph is refused");
  engine::core::wait_all();
  static_cast<void>(engine::core::end_frame_graph());
}

/// Every check, with `workers` threads beside the main one.
void check_all(TestContext &test, std::uint32_t workers) {
  if (!engine::core::initialize_job_system(workers)) {
    test.fail("the job system starts");
    return;
  }
  check_order(test);
  check_hurry(test);
  check_palettes(test);
  check_passes_change(test);
  check_drops(test);
  check_mesh_gone(test);
  check_held(test);
  check_passes_left(test);
  check_drops_logged(test);
  check_full_graph(test);
  engine::core::shutdown_job_system();
}

} // namespace

int main() {
  TestContext test{};
  if (!engine::core::initialize_logging() ||
      !engine::core::initialize_cvars() ||
      !engine::core::cvar_register_bool("r_pipeline_warmup", true, "test")) {
    test.fail("core starts");
    return test.finish("pipeline_warmup");
  }
  for (const std::uint32_t workers : {0U, 1U, 3U}) {
    check_all(test, workers);
  }
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return test.finish("pipeline_warmup");
}
