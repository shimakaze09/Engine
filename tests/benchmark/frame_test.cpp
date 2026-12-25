// Benchmarks the production pipeline's whole CPU frame, each kind of scene at
// two sizes ten times apart (#1011): drawn meshes, trees of moving parents,
// physics bodies and animated characters. Then a scene's save, and its load up
// to the frame that binds what it refers to, both in memory, as Play keeps the
// scene it started from: a disk's own time would drown the engine's. It runs
// without a window on the null render device, so a frame is all of the CPU's
// work but the driver's. The renderer takes part only in a build with cooked
// shaders; the benchmark skips any other, and a Debug build.
//
// Two figures of each are gated, both ratios, taken with every job run by the
// main thread so that they measure the work and not the scheduling. "growth"
// is the larger size's time over the smaller's: about ten, or less, for work
// done once for each thing, a hundred for a scan of the others. "cost" is the
// larger's time in units of the reference work (bench_harness.h). The
// milliseconds are diagnostics, and so are the frame with a worker on each
// other core, as a player has it, and what its steps took.

#include "bench_harness.h"

#include "engine/content/asset_identity.h"
#include "engine/content/asset_metadata.h"
#include "engine/core/cpu_times.h"
#include "engine/core/engine_stats.h"
#include "engine/core/job_system.h"
#include "engine/core/profiler.h"
#include "engine/engine.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "engine_pipeline_test_hooks.h"

#include "../asset_root.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using namespace engine;

constexpr double kStep = 1.0 / 60.0;
/// The profiler averages its first frame alone and then 30 at a time, so the
/// frames sampled are one set of its averages when the engine starts with
/// them. Few enough that no ball has come to rest and slept.
constexpr std::uint32_t kWarmupFrames = 31U;
constexpr std::uint32_t kSampleFrames = 30U;
constexpr std::uint32_t kSaveSamples = 5U;

/// One kind of scene.
struct SceneKind final {
  const char *name = nullptr;
  /// How many things of its kind the two sizes have.
  std::uint32_t few = 1000U;
  std::uint32_t many = 10000U;
  /// Puts `count` of them in the startup scene.
  bool (*fill)(runtime::World &world, std::uint32_t count) = nullptr;
  /// Moves what a frame needs moved, before it; null for nothing.
  void (*move)(runtime::World &world, std::uint32_t frame) = nullptr;
  /// Whether the last frame did the work the scene is timed for.
  bool (*worked)(const runtime::World &world, std::uint32_t count) = nullptr;
};

/// The place of the i-th thing on a square grid of `count` around the origin.
math::Vec3 grid_place(std::uint32_t i, std::uint32_t count, float spacing) {
  std::uint32_t side = 1U;
  while ((side * side) < count) {
    ++side;
  }
  const float half = 0.5F * static_cast<float>(side - 1U);
  return {(static_cast<float>(i % side) - half) * spacing, 0.0F,
          (static_cast<float>(i / side) - half) * spacing};
}

/// Moves the startup scene's camera to where it sees every grid whole.
bool place_camera(runtime::World &world) {
  bool placed = false;
  world.for_each<runtime::CameraComponent>(
      [&](runtime::Entity entity, const runtime::CameraComponent &) {
        runtime::CameraComponent camera{};
        camera.farPlane = 1000.0F;
        runtime::Transform above{};
        above.position = math::Vec3(0.0F, 200.0F, 0.0F);
        // Looking straight down: a quarter turn about the x axis.
        above.rotation =
            math::from_axis_angle(math::Vec3(1.0F, 0.0F, 0.0F), -1.5707963F);
        placed = world.add_transform(entity, above) &&
                 world.add_camera_component(entity, camera);
      });
  return placed;
}

runtime::Entity add_mesh(runtime::World &world,
                         const runtime::MeshComponent &mesh,
                         const runtime::Transform &transform) {
  const runtime::Entity entity = world.create_scene_object(transform);
  const bool added = (entity != runtime::kInvalidEntity) &&
                     world.add_mesh_component(entity, mesh);
  return added ? entity : runtime::kInvalidEntity;
}

bool fill_meshes(runtime::World &world, std::uint32_t count) {
  constexpr const char *kMeshes[] = {"builtin://cube", "builtin://sphere",
                                     "builtin://cylinder", "builtin://capsule"};
  bool ok = true;
  for (std::uint32_t i = 0U; ok && (i < count); ++i) {
    runtime::Transform transform{};
    transform.position = grid_place(i, count, 1.5F);
    // By reference, as a scene file names it, which each frame binds.
    runtime::MeshComponent mesh{};
    mesh.meshRef = content::asset_ref_primary(
        content::builtin_asset_guid(kMeshes[i % std::size(kMeshes)]));
    ok = add_mesh(world, mesh, transform) != runtime::kInvalidEntity;
  }
  return ok;
}

bool meshes_drawn(const runtime::World &, std::uint32_t count) {
  return core::get_engine_stats().drawCommands >= count;
}

/// The parents fill_trees made, which move_trees turns.
std::vector<runtime::Entity> g_roots;

/// Trees of ten: a root, its three children, and two more below each.
bool fill_trees(runtime::World &world, std::uint32_t count) {
  constexpr std::uint32_t kTree = 10U;
  g_roots.clear();
  bool ok = true;
  for (std::uint32_t i = 0U; ok && (i < (count / kTree)); ++i) {
    runtime::Entity tree[kTree] = {};
    for (std::uint32_t node = 0U; ok && (node < kTree); ++node) {
      runtime::Transform local{};
      local.position = (node == 0U) ? grid_place(i, count / kTree, 4.0F)
                                    : math::Vec3(0.5F, 0.25F, 0.0F);
      if (node > 0U) {
        const std::uint32_t parent =
            (node <= 3U) ? 0U : (1U + ((node - 4U) / 2U));
        local.parentId = world.persistent_id(tree[parent]);
      }
      tree[node] = world.create_scene_object(local);
      ok = tree[node] != runtime::kInvalidEntity;
    }
    g_roots.push_back(tree[0]);
  }
  return ok;
}

void move_trees(runtime::World &world, std::uint32_t frame) {
  const math::Quat turn = math::from_axis_angle(
      math::Vec3(0.0F, 1.0F, 0.0F), 0.01F * static_cast<float>(frame));
  for (const runtime::Entity root : g_roots) {
    runtime::Transform transform{};
    if (world.get_transform(root, &transform)) {
      transform.rotation = turn;
      static_cast<void>(world.add_transform(root, transform));
    }
  }
}

/// The last leaf is where its turned root carries it, not where it began.
bool trees_moved(const runtime::World &world, std::uint32_t) {
  const runtime::WorldTransform *leaf = nullptr;
  world.for_each<runtime::WorldTransform>(
      [&](runtime::Entity, const runtime::WorldTransform &transform) {
        leaf = &transform;
      });
  return (leaf != nullptr) && (leaf->rotation.y != 0.0F);
}

/// Balls four deep over a slab, which fall on it and on one another.
bool fill_bodies(runtime::World &world, std::uint32_t count) {
  constexpr std::uint32_t kLayers = 4U;
  runtime::Transform below{};
  below.position = math::Vec3(0.0F, -1.0F, 0.0F);
  runtime::Collider slab{};
  slab.shape = runtime::ColliderShape::AABB;
  slab.halfExtents = math::Vec3(200.0F, 1.0F, 200.0F);
  bool ok = world.add_collider(world.create_scene_object(below), slab);
  for (std::uint32_t i = 0U; ok && (i < count); ++i) {
    runtime::Transform transform{};
    transform.position = grid_place(i / kLayers, count / kLayers, 1.1F);
    transform.position.y = 0.6F + static_cast<float>(i % kLayers);
    // Off the axis of the ball below, so that a pile leans and works.
    transform.position.x += 0.05F * static_cast<float>(i % kLayers);
    const runtime::Entity ball = world.create_scene_object(transform);
    runtime::Collider collider{};
    collider.shape = runtime::ColliderShape::Sphere;
    collider.halfExtents = math::Vec3(0.45F, 0.45F, 0.45F);
    ok = world.add_rigid_body(ball, runtime::RigidBody{}) &&
         world.add_collider(ball, collider);
  }
  return ok;
}

/// Every ball is awake, so that each costs its share, and has come down.
bool bodies_awake(const runtime::World &world, std::uint32_t count) {
  std::uint32_t awake = 0U;
  world.for_each<runtime::RigidBody, runtime::Transform>(
      [&](runtime::Entity, const runtime::RigidBody &body,
          const runtime::Transform &transform) {
        awake += (!body.sleeping && (transform.position.y < 3.55F)) ? 1U : 0U;
      });
  return awake == count;
}

/// The sample project's rigged character, each with its own controller.
bool fill_characters(runtime::World &world, std::uint32_t count) {
  const std::string mount = active_config().assetMount;
  const std::string controller = mount + "/character.animctrl";
  runtime::MeshComponent mesh{};
  mesh.meshAssetId =
      content::make_asset_id_from_path((mount + "/character.mesh").c_str());
  bool ok = true;
  for (std::uint32_t i = 0U; ok && (i < count); ++i) {
    runtime::Transform transform{};
    transform.position = grid_place(i, count, 2.0F);
    const runtime::Entity entity = add_mesh(world, mesh, transform);
    runtime::AnimationComponent animation{};
    std::snprintf(animation.controllerPath, sizeof(animation.controllerPath),
                  "%s", controller.c_str());
    ok = world.add_animation_component(entity, animation);
  }
  return ok;
}

/// Every character has a pose of its own and is drawn.
bool characters_play(const runtime::World &world, std::uint32_t count) {
  std::uint32_t playing = 0U;
  world.for_each<runtime::AnimationComponent>(
      [&](runtime::Entity, const runtime::AnimationComponent &animation) {
        playing += ((animation.paletteSlot != runtime::kInvalidAnimSlot) &&
                    (animation.stateTime > 0.0F))
                       ? 1U
                       : 0U;
      });
  return (playing == count) && meshes_drawn(world, count);
}

constexpr SceneKind kScenes[] = {
    {"meshes", 1000U, 10000U, &fill_meshes, nullptr, &meshes_drawn},
    {"hierarchy", 1000U, 10000U, &fill_trees, &move_trees, &trees_moved},
    {"bodies", 1000U, 10000U, &fill_bodies, nullptr, &bodies_awake},
    // A World animates at most 256 characters.
    {"characters", 25U, 250U, &fill_characters, nullptr, &characters_play},
};

/// Starts the engine without a window; with no worker threads, or with one
/// for each core but the main thread's.
bool boot(bool workers) {
  EngineConfig config{};
  config.core.platform.headless = true;
  if (!bootstrap(config)) {
    return false;
  }
  if (workers) {
    return true;
  }
  // The configuration has no number for none: 0 asks for one a core.
  core::shutdown_job_system();
  return core::initialize_job_system(0U);
}

/// A pipeline with `count` things of a kind in its startup scene.
class Stage final {
public:
  Stage(const SceneKind &kind, std::uint32_t count) {
    m_ok =
        m_pipeline.initialize(0U) && m_pipeline.set_frame_delta_override(kStep);
    m_world = m_ok ? EnginePipelineTestAccess::world(m_pipeline) : nullptr;
    m_ok = (m_world != nullptr) && place_camera(*m_world) &&
           kind.fill(*m_world, count);
  }
  ~Stage() { m_pipeline.teardown(); }
  Stage(const Stage &) = delete;
  Stage &operator=(const Stage &) = delete;

  bool ok() const { return m_ok; }
  runtime::World &world() { return *m_world; }
  bool frame() { return m_pipeline.execute_frame(); }

private:
  EnginePipeline m_pipeline;
  runtime::World *m_world = nullptr;
  bool m_ok = false;
};

/// The median frame of `count` things in milliseconds; 0 when a frame failed
/// or did not do its work.
double time_frame(const SceneKind &kind, std::uint32_t count) {
  Stage stage(kind, count);
  bool ok = stage.ok();
  std::vector<double> samples;
  for (std::uint32_t frame = 0U;
       ok && (frame < (kWarmupFrames + kSampleFrames)); ++frame) {
    if (kind.move != nullptr) {
      kind.move(stage.world(), frame);
    }
    const bench::Clock::time_point start = bench::Clock::now();
    ok = stage.frame();
    if (frame >= kWarmupFrames) {
      samples.push_back(bench::ms_since(start));
    }
  }
  if (!ok || !kind.worked(stage.world(), count)) {
    std::fprintf(stderr, "FAIL: %s at %u did not do its work\n", kind.name,
                 count);
    return 0.0;
  }
  return bench::median(samples);
}

/// Prints what the steps of the frames just sampled took, by the profiler,
/// which started with them; false when its averages are of others.
bool print_breakdown() {
  const core::CpuTimes times = core::profiler_cpu_times();
  for (const core::CpuScopeTime &scope : times.scopes) {
    std::printf("    %*s%-*s %8.1f a frame %9.3f ms\n",
                static_cast<int>(2U * scope.depth), "",
                static_cast<int>(28U - (2U * scope.depth)), scope.name,
                static_cast<double>(scope.runs),
                static_cast<double>(scope.averageMs));
  }
  return (times.frames == kSampleFrames) && (times.dropped == 0U);
}

/// Adds the two gated figures of a thing timed at two sizes.
bool add_ratios(bench::Report &report, const std::string &name, double fewMs,
                double manyMs, double referenceMs) {
  if ((fewMs <= 0.0) || (manyMs <= 0.0) || (referenceMs <= 0.0)) {
    return false;
  }
  report.add(name + "_growth", manyMs / fewMs);
  report.add(name + "_cost", manyMs / referenceMs);
  return true;
}

bool time_scenes(bench::Report &report, bench::ReferenceWork &reference) {
  bool ok = true;
  for (const SceneKind &kind : kScenes) {
    const std::string name = std::string("frame_") + kind.name;
    const double before = reference.time_ms();
    const double fewMs = time_frame(kind, kind.few);
    const double manyMs = time_frame(kind, kind.many);
    const double referenceMs = 0.5 * (before + reference.time_ms());
    report.add(name + "_few_ms", fewMs);
    report.add(name + "_many_ms", manyMs);
    ok = add_ratios(report, name, fewMs, manyMs, referenceMs) && ok;
  }
  return ok;
}

/// The frames as a player has them, and what their steps took.
bool time_with_workers(bench::Report &report) {
  bool ok = true;
  for (const SceneKind &kind : kScenes) {
    if (!boot(true)) {
      return false;
    }
    const double ms = time_frame(kind, kind.many);
    report.add(std::string("frame_") + kind.name + "_many_workers_ms", ms);
    ok = print_breakdown() && (ms > 0.0) && ok;
    shutdown();
  }
  return ok;
}

/// The median save of a scene of `count` meshes, and the median load of it
/// with the frame after, which binds its references.
bool time_saves(std::uint32_t count, double *outSaveMs, double *outLoadMs) {
  Stage stage(kScenes[0], count);
  bool ok = stage.ok() && stage.frame();
  std::vector<double> saves;
  std::vector<double> loads;
  for (std::uint32_t sample = 0U; ok && (sample < kSaveSamples); ++sample) {
    std::unique_ptr<char[]> document;
    std::size_t size = 0U;
    const bench::Clock::time_point start = bench::Clock::now();
    ok = runtime::save_scene(stage.world(), &document, &size);
    saves.push_back(bench::ms_since(start));
    const bench::Clock::time_point saved = bench::Clock::now();
    ok = ok && runtime::load_scene(stage.world(), document.get(), size) &&
         stage.frame();
    loads.push_back(bench::ms_since(saved));
    ok = ok && meshes_drawn(stage.world(), count);
  }
  *outSaveMs = bench::median(saves);
  *outLoadMs = bench::median(loads);
  return ok;
}

bool time_scene_saves(bench::Report &report, bench::ReferenceWork &reference) {
  double save[2] = {};
  double load[2] = {};
  const double before = reference.time_ms();
  const bool ok = time_saves(kScenes[0].few, &save[0], &load[0]) &&
                  time_saves(kScenes[0].many, &save[1], &load[1]);
  const double referenceMs = 0.5 * (before + reference.time_ms());
  report.add("scene_save_many_ms", save[1]);
  report.add("scene_load_few_ms", load[0]);
  report.add("scene_load_many_ms", load[1]);
  return ok &&
         add_ratios(report, "scene_save", save[0], save[1], referenceMs) &&
         add_ratios(report, "scene_load", load[0], load[1], referenceMs);
}

/// Whether the renderer draws in this build; nothing when the frame that
/// would tell failed.
std::optional<bool> renderer_draws() {
  Stage stage(kScenes[0], 1U);
  if (!stage.ok() || !stage.frame()) {
    return std::nullopt;
  }
  return core::get_engine_stats().drawCalls > 0U;
}

/// Whether the build is an optimized one.
bool optimized_build() {
#ifdef NDEBUG
  return true;
#else
  return false;
#endif
}

} // namespace

/// Runs the benchmark; --json-out writes its figures.
int main(int argc, char **argv) {
  // Read at run time, so that no compiler finds code here it cannot reach.
  const volatile bool optimized = optimized_build();
  if (!optimized) {
    std::printf("SKIPPED: a Debug build's times say nothing\n");
    return 0;
  }
  if (!tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: could not locate bundled assets\n");
    return 1;
  }
  const std::optional<bool> draws =
      boot(false) ? renderer_draws() : std::nullopt;
  if (!draws.has_value()) {
    std::fprintf(stderr, "FAIL: could not run a frame\n");
    return 1;
  }
  if (!*draws) {
    std::printf("SKIPPED: a frame without the renderer, which needs the "
                "cooked shaders of an ENGINE_BGFX_SHADERC build\n");
    shutdown();
    return 0;
  }
  bench::Report report;
  bench::ReferenceWork reference;
  report.add("reference_ms", reference.time_ms());
  const bool alone =
      time_scenes(report, reference) && time_scene_saves(report, reference);
  shutdown();
  return (alone && time_with_workers(report)) ? report.finish(argc, argv) : 2;
}
