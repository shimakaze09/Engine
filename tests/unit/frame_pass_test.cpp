// Verifies the frame's pass records (renderer/src/frame_pass.h): the
// engine's own table is sound; a pass that reads what no earlier pass
// writes is reported by its name and the resource's, as is a pass with no
// body; two alternative writers (the deferred and forward paths) each
// satisfy what follows them; adding a pass is one row in a table a test
// builds, with no backend member, and the table runs its passes in order,
// each only when its enabled test passes (#1024).

#include "frame_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/core/logging.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/scene_lights.h"

#include "../test_harness.h"

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace {

using engine::renderer::FramePass;
using engine::renderer::FrameResource;
using engine::renderer::frame_resource_bit;

engine::tests::TestContext g_tests;

/// Every Error the checks log, in order.
std::vector<std::string> g_errors;

void capture(engine::core::LogLevel level, const char *, const char *message,
             void *) noexcept {
  if (level == engine::core::LogLevel::Error) {
    g_errors.emplace_back(message);
  }
}

bool logged(const char *text) noexcept {
  for (const std::string &error : g_errors) {
    if (error.find(text) != std::string::npos) {
      return true;
    }
  }
  return false;
}

/// The order the recording passes below ran in.
std::string g_order;

void run_a(engine::renderer::FrameFlushContext &) noexcept { g_order += 'a'; }
void run_b(engine::renderer::FrameFlushContext &) noexcept { g_order += 'b'; }
void run_c(engine::renderer::FrameFlushContext &) noexcept { g_order += 'c'; }
bool never(const engine::renderer::FrameFlushContext &) noexcept {
  return false;
}

constexpr auto kColor = frame_resource_bit(FrameResource::SceneColor);
constexpr auto kDepth = frame_resource_bit(FrameResource::SceneDepth);
constexpr auto kPost = frame_resource_bit(FrameResource::PostInput);
constexpr auto kFinal = frame_resource_bit(FrameResource::FinalColor);

void check_engine_table() noexcept {
  g_errors.clear();
  g_tests.check(engine::renderer::validate_frame_passes(
                    engine::renderer::engine_frame_passes()) == 0U,
                "the engine's pass table is sound");
  g_tests.check(g_errors.empty(), "and checking it logs nothing");
}

void check_reports() noexcept {
  g_errors.clear();
  const std::array<FramePass, 2> unwritten{{
      {"draw", 0U, kColor, nullptr, &run_a},
      {"resolve", kColor | kDepth, kPost, nullptr, &run_b},
  }};
  g_tests.check(engine::renderer::validate_frame_passes(unwritten) == 1U,
                "one unwritten read is one problem");
  g_tests.check(logged("'resolve' reads the scene depth"),
                "the report names the pass and the resource");

  g_errors.clear();
  const std::array<FramePass, 2> backwards{{
      {"post", kPost, kFinal, nullptr, &run_a},
      {"resolve", 0U, kPost, nullptr, &run_b},
  }};
  g_tests.check(engine::renderer::validate_frame_passes(backwards) == 1U &&
                    logged("'post' reads the post input"),
                "a read before its writer is reported");

  g_errors.clear();
  const std::array<FramePass, 1> bodiless{{
      {"empty", 0U, kColor, nullptr, nullptr},
  }};
  g_tests.check(engine::renderer::validate_frame_passes(bodiless) == 1U &&
                    logged("'empty' has no body"),
                "a pass with no body is reported");

  g_errors.clear();
  const std::array<FramePass, 3> alternatives{{
      {"deferred", 0U, kColor | kDepth, &never, &run_a},
      {"forward", 0U, kColor | kDepth, nullptr, &run_b},
      {"resolve", kColor | kDepth, kPost, nullptr, &run_c},
  }};
  g_tests.check(engine::renderer::validate_frame_passes(alternatives) == 0U,
                "either of two alternative writers satisfies a read");
}

/// A pass added after the engine's: one more row, read off what the
/// engine's table writes, and nothing on the backend.
void check_adding_a_pass() noexcept {
  const auto engine = engine::renderer::engine_frame_passes();
  std::vector<FramePass> table(engine.begin(), engine.end());
  table.push_back({"outline", kFinal | kDepth, kFinal, nullptr, &run_a});
  g_errors.clear();
  g_tests.check(engine::renderer::validate_frame_passes(table) == 0U,
                "a pass added after the engine's checks clean");
}

void check_run_order() noexcept {
  engine::renderer::BackendState backend{};
  const engine::renderer::SceneLightData lights{};
  engine::renderer::FrameFlushContext ctx{
      .backend = backend,
      .dev = nullptr,
      .commandBufferView = {},
      .registry = nullptr,
      .lights = lights,
      .timeSeconds = 0.0F,
      .passRes = engine::renderer::get_pass_resources(),
      .drawableWidth = 1,
      .drawableHeight = 1,
      .fogSettings = {},
      .heightFogSettings = {},
      .envSkyboxTexture = {},
      .ibl = {},
      .viewMat = {},
      .projMat = {},
      .viewProjection = {},
      .nearP = 0.1F,
      .farP = 100.0F,
      .opaqueCount = 0U,
      .totalCount = 0U,
      .opaqueBatchCount = 0U,
      .gbufferDebugMode = 0};
  const std::array<FramePass, 3> table{{
      {"c", 0U, 0U, nullptr, &run_c},
      {"skipped", 0U, 0U, &never, &run_b},
      {"a", 0U, 0U, nullptr, &run_a},
  }};
  g_order.clear();
  engine::renderer::run_frame_passes(table, ctx);
  g_tests.check(g_order == "ca",
                "passes run in table order, a disabled one not at all");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::log_register_sink(&capture, nullptr)) {
    return 2;
  }
  check_engine_table();
  check_reports();
  check_adding_a_pass();
  check_run_order();
  engine::core::log_unregister_sink(&capture, nullptr);
  engine::core::shutdown_logging();
  return g_tests.finish("frame_pass");
}
