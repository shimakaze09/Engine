// Implements the frame pass mechanism declared in frame_pass.h: a
// table's check, and the pass set that places, builds, rebuilds and
// releases the state its passes own. Running a table is
// frame_pass_run.cpp, and the engine's own table frame_pass_table.cpp.

#include "frame_pass.h"

#include <cstdio>

#include "engine/core/logging.h"

namespace engine::renderer {

const char *frame_resource_name(FrameResource resource) noexcept {
  switch (resource) {
  case FrameResource::ShadowMaps:
    return "shadow maps";
  case FrameResource::GBuffer:
    return "G-buffer";
  case FrameResource::SceneColor:
    return "scene colour";
  case FrameResource::SceneDepth:
    return "scene depth";
  case FrameResource::PostInput:
    return "post input";
  case FrameResource::FinalColor:
    return "final colour";
  case FrameResource::Count:
  default:
    return "unknown";
  }
}

std::size_t validate_frame_passes(std::span<const FramePass> passes) noexcept {
  std::size_t problems = 0U;
  FrameResourceSet written = 0U;
  for (const FramePass &pass : passes) {
    const char *name = (pass.name != nullptr) ? pass.name : "(unnamed)";
    char message[192] = {};
    if (pass.run == nullptr) {
      std::snprintf(message, sizeof(message),
                    "frame pass '%s' has no body to run", name);
      core::log_message(core::LogLevel::Error, "renderer", message);
      ++problems;
    }
    const FrameResourceSet unwritten = pass.reads & ~written;
    for (std::uint32_t bit = 0U; bit < 32U; ++bit) {
      if ((unwritten & (FrameResourceSet{1U} << bit)) == 0U) {
        continue;
      }
      std::snprintf(message, sizeof(message),
                    "frame pass '%s' reads the %s, which no earlier pass "
                    "writes",
                    name, frame_resource_name(static_cast<FrameResource>(bit)));
      core::log_message(core::LogLevel::Error, "renderer", message);
      ++problems;
    }
    written |= pass.writes;
  }
  return problems;
}

namespace {

const char *pass_name(const FramePass &pass) noexcept {
  return (pass.name != nullptr) ? pass.name : "(unnamed)";
}

/// Logs "frame pass '<name>' <what>".
void report(core::LogLevel level, const FramePass &pass,
            const char *what) noexcept {
  char message[256] = {};
  std::snprintf(message, sizeof(message), "frame pass '%s' %s", pass_name(pass),
                what);
  core::log_message(level, "renderer", message);
}

bool owns_state(const FramePass &pass) noexcept {
  return pass.lifecycle.stateBytes > 0U;
}

/// Places each owning pass's state in `set`, aligned; false, logged, when
/// a state is misdescribed or they do not fit together.
bool place_states(FramePassSet &set) noexcept {
  std::size_t used = 0U;
  for (std::size_t i = 0U; i < set.passes.size(); ++i) {
    const FramePass &pass = set.passes[i];
    if (!owns_state(pass)) {
      continue;
    }
    const FramePassLifecycle &life = pass.lifecycle;
    const std::size_t align = life.stateAlign;
    if ((life.init == nullptr) || (life.release == nullptr) || (align == 0U) ||
        ((align & (align - 1U)) != 0U) || (align > alignof(std::max_align_t))) {
      report(core::LogLevel::Error, pass,
             "describes its state without init, release or a power-of-two "
             "alignment no greater than std::max_align_t's");
      return false;
    }
    const std::size_t start = (used + align - 1U) & ~(align - 1U);
    if ((start + life.stateBytes) > kFramePassStateBytes) {
      char what[96] = {};
      std::snprintf(what, sizeof(what),
                    "needs %zu bytes of state past what its set has room for",
                    life.stateBytes);
      report(core::LogLevel::Error, pass, what);
      return false;
    }
    set.offsets[i] = static_cast<std::uint16_t>(start);
    used = start + life.stateBytes;
  }
  return true;
}

} // namespace

bool init_frame_pass_set(FramePassSet &set, std::span<const FramePass> passes,
                         const RenderDevice *dev) noexcept {
  set = FramePassSet{};
  if (passes.size() > kMaxFramePasses) {
    report(core::LogLevel::Error, passes[0],
           "starts a table of more passes than a set holds");
    set.refused = true;
    return false;
  }
  set.passes = passes;
  if ((validate_frame_passes(passes) != 0U) || !place_states(set)) {
    set = FramePassSet{};
    set.refused = true;
    return false;
  }
  for (std::size_t i = 0U; i < passes.size(); ++i) {
    set.available[i] =
        !owns_state(passes[i]) ||
        passes[i].lifecycle.init(frame_pass_set_state(set, i), dev);
    if (!set.available[i]) {
      report(core::LogLevel::Warning, passes[i],
             "could not build its state and will not run");
    }
  }
  set.initialized = true;
  return true;
}

void prepare_frame_pass_set(FramePassSet &set,
                            std::span<const FramePass> passes,
                            const RenderDevice *dev) noexcept {
  if (!set.initialized && !set.refused) {
    static_cast<void>(init_frame_pass_set(set, passes, dev));
  }
}

void resolve_frame_pass_set(FramePassSet &set,
                            const RenderDevice *dev) noexcept {
  if (!set.initialized) {
    return;
  }
  for (std::size_t i = 0U; i < set.passes.size(); ++i) {
    const FramePassLifecycle &life = set.passes[i].lifecycle;
    if (!owns_state(set.passes[i]) || (life.resolve == nullptr)) {
      continue;
    }
    const bool now = life.resolve(frame_pass_set_state(set, i), dev);
    if (now != set.available[i]) {
      report(now ? core::LogLevel::Info : core::LogLevel::Warning,
             set.passes[i],
             now ? "is restored by a shader reload"
                 : "lost its programs on a shader reload and will not run");
    }
    set.available[i] = now;
  }
}

void release_frame_pass_set(FramePassSet &set,
                            const RenderDevice *dev) noexcept {
  if (set.initialized) {
    for (std::size_t i = 0U; i < set.passes.size(); ++i) {
      if (owns_state(set.passes[i])) {
        set.passes[i].lifecycle.release(frame_pass_set_state(set, i), dev);
      }
    }
  }
  set = FramePassSet{};
}

} // namespace engine::renderer
