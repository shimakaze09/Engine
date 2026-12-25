// Verifies what the CPU profiler says of the production pipeline's frames
// (#1021): a playing scene of falling bodies, a fast one, a joint and a
// script opens the same scopes, as often in every frame, with no worker, one
// and four, whichever thread a job lands on. The steps inside the jobs are
// named, a frame of two steps has twice the simulation's, no thread has a
// scope that is not one of the run's, the jobs EngineStats counts are the
// jobs the profile names, and cpu_times tells an agent the same. Names and
// counts are compared, never how long anything took.

#include "engine/core/console.h"
#include "engine/core/engine_stats.h"
#include "engine/core/job_system.h"
#include "engine/core/profiler.h"
#include "engine/engine.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "engine_pipeline_test_hooks.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../asset_root.h"
#include "../cook_fixture.h"
#include "../test_harness.h"

namespace {

using namespace engine;

constexpr double kStep = 1.0 / 60.0;
/// More than two chunks of 256, so that each graph has several jobs.
constexpr std::uint32_t kBodies = 600U;
/// One set of the averages and some: the first frame is a set of its own.
constexpr std::uint32_t kFrames = 34U;
constexpr const char *kScript = "pipeline_cpu_times_script.lua";

tests::TestContext g_tests;

/// How often each scope ran in a frame, by its name, a job's in brackets.
using ScopeCounts = std::map<std::string, std::uint32_t>;

bool write_script() {
  const std::string text = "local M = {}\n"
                           "function M.on_tick(self, dt) end\n"
                           "function M.on_fixed_tick(self, dt) end\n"
                           "return M\n";
  return tests::write_bytes(kScript, text.data(), text.size());
}

/// A sphere at `position` moving at `velocity`; kInvalidEntity on failure.
runtime::Entity add_sphere(runtime::World &world, const math::Vec3 &position,
                           const math::Vec3 &velocity) {
  runtime::Transform transform{};
  transform.position = position;
  const runtime::Entity entity = world.create_scene_object(transform);
  runtime::RigidBody body{};
  body.inverseMass = 1.0F;
  body.velocity = velocity;
  runtime::Collider collider{};
  collider.shape = runtime::ColliderShape::Sphere;
  collider.halfExtents = math::Vec3(0.4F, 0.4F, 0.4F);
  const bool added = (entity != runtime::kInvalidEntity) &&
                     world.add_rigid_body(entity, body) &&
                     world.add_collider(entity, collider);
  return added ? entity : runtime::kInvalidEntity;
}

/// Bodies that fall on a slab and on one another, two of them joined, one
/// fast enough to sweep ahead of its step, and an entity with a script.
bool fill(runtime::World &world) {
  runtime::Transform below{};
  below.position = math::Vec3(0.0F, -1.0F, 0.0F);
  runtime::Collider slab{};
  slab.shape = runtime::ColliderShape::AABB;
  slab.halfExtents = math::Vec3(64.0F, 1.0F, 64.0F);
  bool ok = world.add_collider(world.create_scene_object(below), slab);
  runtime::Entity before = runtime::kInvalidEntity;
  for (std::uint32_t i = 0U; ok && (i < kBodies); ++i) {
    const math::Vec3 place(static_cast<float>(i % 25U) - 12.0F,
                           0.5F + static_cast<float>(i / 625U),
                           static_cast<float>(i / 25U) - 12.0F);
    const runtime::Entity body = add_sphere(world, place, math::Vec3());
    ok = (body != runtime::kInvalidEntity) &&
         ((i != 1U) || (runtime::add_ball_socket_joint(world, before, body,
                                                       place) !=
                        physics::kInvalidJointId));
    before = body;
  }
  ok = ok && (add_sphere(world, math::Vec3(0.0F, 200.0F, 0.0F),
                         math::Vec3(300.0F, 0.0F, 0.0F)) !=
              runtime::kInvalidEntity);
  runtime::ScriptComponent script{};
  std::snprintf(script.behaviours[0].scriptPath,
                sizeof(script.behaviours[0].scriptPath), "%s", kScript);
  return ok && world.add_script_component(world.create_scene_object(), script);
}

/// Starts the engine with `workers` worker threads and no window.
bool boot(std::uint32_t workers) noexcept {
  EngineConfig config{};
  config.core.platform.headless = true;
  config.core.workerThreads = std::max(workers, 1U);
  if (!bootstrap(config)) {
    return false;
  }
  if (workers > 0U) {
    return true;
  }
  // The configuration reads 0 as one per hardware thread, of which only a
  // machine with a single one gets none.
  core::shutdown_job_system();
  return core::initialize_job_system(0U);
}

/// The last frame's scopes, checked against what the frame was run with.
ScopeCounts read_frame(std::uint32_t workers) {
  std::vector<core::ProfileEntry> entries(core::kProfilerFrameScopes);
  entries.resize(core::profiler_get_entries(entries.data(), entries.size()));
  ScopeCounts counts;
  std::uint64_t jobs = 0U;
  bool nested = !entries.empty();
  for (std::size_t i = 0U; i < entries.size(); ++i) {
    const core::ProfileEntry &entry = entries[i];
    const std::string name = entry.name;
    ++counts[entry.job ? "[" + name + "]" : name];
    jobs += entry.job ? 1U : 0U;
    nested = nested && (entry.track <= workers) &&
             ((entry.depth == 0U)
                  ? (entry.job || (entry.track == 0U))
                  : ((entry.parentIndex < i) &&
                     (entries[entry.parentIndex].track == entry.track)));
  }
  g_tests.check(nested, "a scope is the main thread's, a job's, or inside one "
                        "on the same thread");
  g_tests.check(core::get_engine_stats().jobsExecuted == jobs,
                "EngineStats counts the jobs the profile names");
  return counts;
}

/// cpu_times returns the frames' average and has a line for a job, with how
/// often it ran.
void check_command() {
  core::ConsoleResult result{};
  const std::size_t before = core::console_output_line_count();
  g_tests.check(core::console_execute("cpu_times", &result) && result.ok &&
                    (result.number > 0.0) &&
                    (result.number ==
                     static_cast<double>(core::profiler_cpu_times().averageMs)),
                "cpu_times returns the average");
  bool job = false;
  bool inside = false;
  char line[256] = {};
  for (std::size_t i = before; i < core::console_output_line_count(); ++i) {
    if (core::console_get_output_line(i, line, sizeof(line))) {
      job = job || (std::strncmp(line, "job physics-chunk, 3.0 a frame", 30) ==
                    0);
      inside = inside || (std::strncmp(line, "  broad-phase, ", 15) == 0);
    }
  }
  g_tests.check(job && inside, "and lists a job and a step inside another");
}

/// Plays the scene with `workers` workers; the last frame has two steps.
std::vector<ScopeCounts> play(std::uint32_t workers) {
  std::vector<ScopeCounts> frames;
  if (!boot(workers)) {
    g_tests.fail("start the engine");
    return frames;
  }
  {
    EnginePipeline pipeline;
    bool ok = pipeline.initialize(0U);
    runtime::World *const world =
        ok ? EnginePipelineTestAccess::world(pipeline) : nullptr;
    if (world != nullptr) {
      runtime::reset_world(*world);
      ok = fill(*world) && pipeline.set_frame_delta_override(kStep);
    }
    for (std::uint32_t frame = 0U; ok && (frame < kFrames); ++frame) {
      if (frame == (kFrames - 1U)) {
        check_command();
        ok = pipeline.set_frame_delta_override(2.0 * kStep);
      }
      ok = ok && pipeline.execute_frame();
      frames.push_back(read_frame(workers));
    }
    g_tests.check(ok && (world != nullptr), "every frame ran");
    pipeline.teardown();
  }
  shutdown();
  return frames;
}

/// The jobs of a frame and the steps inside them, as often as this scene has
/// them.
void check_names(const ScopeCounts &frame, std::uint32_t steps) {
  const std::pair<const char *, std::uint32_t> kExpected[] = {
      {"[update-chunk]", 3U * steps},
      {"[physics-chunk]", 3U * steps},
      {"[collisions]", steps},
      {"ccd", steps},
      {"place-colliders", steps},
      {"broad-phase", steps},
      {"narrow-phase", steps},
      {"relax-contacts", steps},
      {"solve-joints", steps},
      {"settle-bodies", steps},
      {"on_fixed_tick", steps},
      {"on_tick", 1U},
      {"[render-prep-chunk]", 3U},
      {"[merge-commands]", 1U},
      {"sort-commands", 1U},
      {"[prep-phase]", 1U},
      {"[render-phase]", 1U},
      {"[end-phase]", 1U},
  };
  for (const auto &[name, times] : kExpected) {
    const auto found = frame.find(name);
    const std::uint32_t ran = (found != frame.end()) ? found->second : 0U;
    if (ran != times) {
      std::fprintf(stderr, "%s ran %u times, not %u\n", name, ran, times);
    }
    g_tests.check(ran == times, "a scope runs as often as the frame needs it");
  }
  for (const char *name : {"propagate-transforms", "transform-history"}) {
    g_tests.check(frame.find(name) != frame.end(), name);
  }
}

/// Says which scope differs first, for the log of a failure.
void print_difference(const ScopeCounts &one, const ScopeCounts &other,
                      std::size_t frame, std::uint32_t workers) {
  ScopeCounts all = one;
  all.insert(other.begin(), other.end());
  for (const auto &[name, ignored] : all) {
    const auto a = one.find(name);
    const auto b = other.find(name);
    const std::uint32_t ranA = (a != one.end()) ? a->second : 0U;
    const std::uint32_t ranB = (b != other.end()) ? b->second : 0U;
    if (ranA != ranB) {
      std::fprintf(stderr, "frame %zu: %s ran %u times with 0 workers, %u "
                           "with %u\n",
                   frame, name.c_str(), ranA, ranB, workers);
    }
  }
}

} // namespace

int main() {
  if (!tests::enter_asset_root() || !write_script()) {
    std::fprintf(stderr, "FAIL: could not write the script\n");
    return 1;
  }
  const std::vector<ScopeCounts> alone = play(0U);
  if (alone.size() == kFrames) {
    check_names(alone[kFrames - 2U], 1U);
    check_names(alone[kFrames - 1U], 2U);
  }
  for (const std::uint32_t workers : {1U, 4U}) {
    const std::vector<ScopeCounts> shared = play(workers);
    g_tests.check(shared == alone,
                  "the frames have the same scopes at any worker count");
    for (std::size_t i = 0U; i < std::min(shared.size(), alone.size()); ++i) {
      if (shared[i] != alone[i]) {
        print_difference(alone[i], shared[i], i, workers);
        break;
      }
    }
  }
  static_cast<void>(std::remove(kScript));
  return g_tests.finish("pipeline_cpu_times");
}
