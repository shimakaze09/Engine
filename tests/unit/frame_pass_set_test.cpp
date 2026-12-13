// Verifies the state a frame pass owns (renderer/src/frame_pass.h,
// #1024): a pass set places each owning pass's state, value-initialized,
// in its own aligned room and builds it once; each run hands a pass its
// own state, kept from frame to frame; a shader reload that loses a
// pass's programs stops it, and one that restores them starts it again,
// each logged; a pass whose state will not build is left out while the
// rest run; release destroys every state and empties the set. A table
// whose state does not fit, whose lifecycle is incomplete, that has too
// many passes or that reads what nothing writes is refused, logged and
// marked so it is not tried again. A pass a test adds after the engine's
// own, with state of its own, takes one row and no backend member.

#include "frame_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/core/logging.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/scene_lights.h"

#include "../test_harness.h"

#include <array>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {

namespace r = engine::renderer;
using r::frame_resource_bit;
using r::FramePass;
using r::FrameResource;

engine::tests::TestContext g_tests;

/// Every Warning, Error and Info the set logs, in order.
std::vector<std::string> g_log;

void capture(engine::core::LogLevel level, const char *, const char *message,
             void *) noexcept {
  if (level != engine::core::LogLevel::Trace) {
    g_log.emplace_back(message);
  }
}

bool logged(const char *text) noexcept {
  for (const std::string &line : g_log) {
    if (line.find(text) != std::string::npos) {
      return true;
    }
  }
  return false;
}

/// What the probe passes' lifecycles did, by every probe together.
struct Record final {
  int inits = 0;
  int releases = 0;
  int destroyed = 0;
  bool initSucceeds = true;
  bool resolveSucceeds = true;
};
Record g_record;

/// A pass's state: a value it starts at, what its runs counted, and a
/// field aligned past the others so placement is checked.
struct ProbeState final {
  int startsAt = 7;
  int runs = 0;
  alignas(r::kFramePassStateAlign) std::uint64_t aligned = 0U;
  ProbeState() = default;
  ProbeState(const ProbeState &) = delete;
  ProbeState &operator=(const ProbeState &) = delete;
  ~ProbeState() { ++g_record.destroyed; }
};

bool probe_init(ProbeState &state, const r::RenderDevice *) noexcept {
  ++g_record.inits;
  return (state.startsAt == 7) && g_record.initSucceeds;
}
bool probe_resolve(ProbeState &, const r::RenderDevice *) noexcept {
  return g_record.resolveSucceeds;
}
void probe_release(ProbeState &, const r::RenderDevice *) noexcept {
  ++g_record.releases;
}

constexpr r::FramePassLifecycle kProbeState =
    r::make_frame_pass_lifecycle<ProbeState, &probe_init, &probe_resolve,
                                 &probe_release>();

/// The states the probe passes saw, in run order.
std::vector<void *> g_seen;

void run_probe(r::FrameFlushContext &ctx) noexcept {
  g_seen.push_back(ctx.passState);
  if (ctx.passState != nullptr) {
    ++r::frame_pass_state<ProbeState>(ctx.passState).runs;
  }
}

constexpr auto kColor = frame_resource_bit(FrameResource::SceneColor);
constexpr auto kFinal = frame_resource_bit(FrameResource::FinalColor);

/// Runs `set` once with a flush context of its own.
void run_once(r::FramePassSet &set) noexcept {
  std::unique_ptr<r::BackendState> backend(new (std::nothrow)
                                               r::BackendState());
  const r::SceneLightData lights{};
  r::FrameFlushContext ctx{.backend = *backend,
                           .dev = nullptr,
                           .commandBufferView = {},
                           .registry = nullptr,
                           .lights = lights,
                           .timeSeconds = 0.0F,
                           .passRes = r::get_pass_resources(),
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
  r::run_frame_pass_set(set, ctx);
  g_tests.check(ctx.passState == nullptr,
                "no pass's state outlives its run on the context");
}

const std::array<FramePass, 3> kTable{{
    {"draw", 0U, kColor, nullptr, &run_probe},
    {"glow", kColor, kColor, nullptr, &run_probe, kProbeState},
    {"outline", kColor, kFinal, nullptr, &run_probe, kProbeState},
}};

void check_lifecycle() {
  g_record = Record{};
  g_log.clear();
  auto set = std::make_unique<r::FramePassSet>();
  g_tests.check(r::init_frame_pass_set(*set, kTable, nullptr) &&
                    set->initialized && !set->refused,
                "a sound table with owning passes initializes");
  g_tests.check(g_record.inits == 2,
                "each owning pass builds its state once, from its default");
  r::prepare_frame_pass_set(*set, kTable, nullptr);
  g_tests.check(g_record.inits == 2, "preparing a built set builds nothing");
  if (!set->initialized) {
    return;
  }
  void *glow = r::frame_pass_set_state(*set, 1U);
  void *outline = r::frame_pass_set_state(*set, 2U);
  const auto glowAt = reinterpret_cast<std::uintptr_t>(glow);
  const auto outlineAt = reinterpret_cast<std::uintptr_t>(outline);
  g_tests.check((r::frame_pass_set_state(*set, 0U) == nullptr) &&
                    (glowAt % alignof(ProbeState) == 0U) &&
                    (outlineAt % alignof(ProbeState) == 0U) &&
                    (outlineAt >= glowAt + sizeof(ProbeState)),
                "each state has its own aligned room; a stateless pass none");

  g_seen.clear();
  run_once(*set);
  run_once(*set);
  g_tests.check((g_seen.size() == 6U) && (g_seen[0] == nullptr) &&
                    (g_seen[1] == glow) && (g_seen[2] == outline),
                "each run hands a pass its own state, a stateless one none");
  g_tests.check(r::frame_pass_state<ProbeState>(glow).runs == 2,
                "a pass's state is kept from frame to frame");

  g_record.resolveSucceeds = false;
  r::resolve_frame_pass_set(*set, nullptr);
  g_seen.clear();
  run_once(*set);
  g_tests.check((g_seen.size() == 1U) &&
                    logged("frame pass 'glow' lost its programs"),
                "a reload that loses a pass's programs stops it, logged");
  g_record.resolveSucceeds = true;
  r::resolve_frame_pass_set(*set, nullptr);
  g_seen.clear();
  run_once(*set);
  g_tests.check((g_seen.size() == 3U) &&
                    logged("frame pass 'outline' is restored"),
                "a reload that restores them starts it again, logged");

  r::release_frame_pass_set(*set, nullptr);
  g_tests.check((g_record.releases == 2) && (g_record.destroyed == 2) &&
                    !set->initialized,
                "release releases and destroys every state");
  g_seen.clear();
  run_once(*set);
  g_tests.check(g_seen.empty(), "a released set runs nothing");
}

void check_failed_init() {
  g_record = Record{};
  g_record.initSucceeds = false;
  g_log.clear();
  auto set = std::make_unique<r::FramePassSet>();
  g_tests.check(r::init_frame_pass_set(*set, kTable, nullptr),
                "a pass whose state will not build does not refuse the table");
  g_seen.clear();
  run_once(*set);
  g_tests.check((g_seen.size() == 1U) && (g_seen[0] == nullptr) &&
                    logged("frame pass 'glow' could not build its state"),
                "it is left out, logged, while the rest run");
  r::release_frame_pass_set(*set, nullptr);
  g_tests.check(g_record.releases == 2,
                "release still releases what its init began");
}

void check_refusals() {
  g_log.clear();
  auto set = std::make_unique<r::FramePassSet>();
  r::FramePassLifecycle huge = kProbeState;
  huge.stateBytes = r::kFramePassStateBytes + 1U;
  const std::array<FramePass, 1> tooLarge{{
      {"huge", 0U, kColor, nullptr, &run_probe, huge},
  }};
  g_tests.check(!r::init_frame_pass_set(*set, tooLarge, nullptr) &&
                    set->refused && !set->initialized &&
                    logged("frame pass 'huge' needs 4097 bytes of state"),
                "state past the set's room is refused by name");

  r::FramePassLifecycle unreleased = kProbeState;
  unreleased.release = nullptr;
  const std::array<FramePass, 1> incomplete{{
      {"leaky", 0U, kColor, nullptr, &run_probe, unreleased},
  }};
  g_tests.check(!r::init_frame_pass_set(*set, incomplete, nullptr) &&
                    set->refused && logged("frame pass 'leaky' describes"),
                "a lifecycle without its release is refused");

  const std::array<FramePass, 1> unwritten{{
      {"reader", kColor, kFinal, nullptr, &run_probe, kProbeState},
  }};
  g_record = Record{};
  g_tests.check(!r::init_frame_pass_set(*set, unwritten, nullptr) &&
                    set->refused && (g_record.inits == 0),
                "a table reading what nothing writes builds no state");

  std::vector<FramePass> many(
      r::kMaxFramePasses + 1U,
      FramePass{"many", 0U, kColor, nullptr, &run_probe});
  g_tests.check(!r::init_frame_pass_set(*set, many, nullptr) && set->refused,
                "a table past the set's passes is refused");
  g_log.clear();
  r::prepare_frame_pass_set(*set, many, nullptr);
  g_tests.check(g_log.empty() && !set->initialized,
                "a refused table is not tried again");
}

/// A pass added after the engine's own, owning state: one row in a table
/// the test builds, nothing on the backend.
void check_adding_an_owning_pass() {
  g_record = Record{};
  const auto engine = r::engine_frame_passes();
  std::vector<FramePass> table(engine.begin(), engine.end());
  table.push_back(
      {"outline", kFinal, kFinal, nullptr, &run_probe, kProbeState});
  auto set = std::make_unique<r::FramePassSet>();
  g_tests.check(r::init_frame_pass_set(*set, table, nullptr) &&
                    set->available[table.size() - 1U] && (g_record.inits == 1),
                "a pass added after the engine's builds its own state");
  r::release_frame_pass_set(*set, nullptr);
  g_tests.check(g_record.destroyed == 1, "and releases it with the rest");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::log_register_sink(&capture, nullptr)) {
    return 2;
  }
  check_lifecycle();
  check_failed_init();
  check_refusals();
  check_adding_an_owning_pass();
  engine::core::log_unregister_sink(&capture, nullptr);
  engine::core::shutdown_logging();
  return g_tests.finish("frame_pass_set");
}
