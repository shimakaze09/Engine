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
  case FrameResource::AmbientOcclusion:
    return "ambient occlusion";
  case FrameResource::SceneColor:
    return "scene colour";
  case FrameResource::SceneDepth:
    return "scene depth";
  case FrameResource::Velocity:
    return "velocity";
  case FrameResource::PostInput:
    return "post input";
  case FrameResource::Bloom:
    return "bloom";
  case FrameResource::Exposure:
    return "exposure";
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

FrameResourceLifetime frame_resource_lifetime(std::span<const FramePass> passes,
                                              FrameResource resource) noexcept {
  const FrameResourceSet bit = frame_resource_bit(resource);
  FrameResourceLifetime lifetime{};
  for (std::size_t i = 0U; i < passes.size(); ++i) {
    if (((passes[i].reads | passes[i].writes) & bit) == 0U) {
      continue;
    }
    if (!lifetime.used) {
      lifetime.first = i;
      lifetime.used = true;
    }
    lifetime.last = i;
  }
  if (lifetime.used && ((kFrameResourcesOutlivingPasses & bit) != 0U)) {
    lifetime.last = passes.size();
  }
  return lifetime;
}

bool frame_resources_disjoint(std::span<const FramePass> passes,
                              FrameResource a, FrameResource b) noexcept {
  const FrameResourceLifetime first = frame_resource_lifetime(passes, a);
  const FrameResourceLifetime second = frame_resource_lifetime(passes, b);
  return !first.used || !second.used || (first.last < second.first) ||
         (second.last < first.first);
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

bool keeps_view_state(const FramePass &pass) noexcept {
  return pass.lifecycle.viewStateBytes > 0U;
}

/// One kind of state a pass keeps: its size, alignment, whether its hooks
/// are there, and the room all passes' states of that kind share.
struct StateShape final {
  std::size_t bytes = 0U;
  std::size_t align = 1U;
  bool hooked = false;
  std::size_t room = 0U;
  const char *kind = "state";
};

/// Places one state of `shape` after `*used` bytes, aligned, into
/// `*offset`; false, logged, when it is misdescribed or does not fit.
bool place(const FramePass &pass, const StateShape &shape, std::size_t *used,
           std::uint16_t *offset) noexcept {
  const std::size_t align = shape.align;
  char what[128] = {};
  if (!shape.hooked || (align == 0U) || ((align & (align - 1U)) != 0U) ||
      (align > kFramePassStateAlign)) {
    std::snprintf(what, sizeof(what),
                  "describes its %s without its hooks or a power-of-two "
                  "alignment of at most 16",
                  shape.kind);
    report(core::LogLevel::Error, pass, what);
    return false;
  }
  const std::size_t start = (*used + align - 1U) & ~(align - 1U);
  if ((start + shape.bytes) > shape.room) {
    std::snprintf(what, sizeof(what),
                  "needs %zu bytes of %s past what its set has room for",
                  shape.bytes, shape.kind);
    report(core::LogLevel::Error, pass, what);
    return false;
  }
  *offset = static_cast<std::uint16_t>(start);
  *used = start + shape.bytes;
  return true;
}

/// Places each pass's state, and its state for a view, in `set`; false,
/// logged, when one is misdescribed or they do not fit together.
bool place_states(FramePassSet &set) noexcept {
  std::size_t used = 0U;
  std::size_t viewUsed = 0U;
  for (std::size_t i = 0U; i < set.passes.size(); ++i) {
    const FramePass &pass = set.passes[i];
    const FramePassLifecycle &life = pass.lifecycle;
    const StateShape state{life.stateBytes, life.stateAlign,
                           (life.init != nullptr) && (life.release != nullptr),
                           kFramePassStateBytes, "state"};
    const StateShape view{life.viewStateBytes, life.viewStateAlign,
                          (life.initView != nullptr) &&
                              (life.releaseView != nullptr),
                          kFramePassViewStateBytes, "state for a view"};
    if ((owns_state(pass) && !place(pass, state, &used, &set.offsets[i])) ||
        (keeps_view_state(pass) &&
         !place(pass, view, &viewUsed, &set.viewOffsets[i]))) {
      return false;
    }
  }
  return true;
}

/// Builds pass `index`'s state for every view, then its own state.
bool init_pass(FramePassSet &set, std::size_t index,
               const RenderDevice *dev) noexcept {
  const FramePass &pass = set.passes[index];
  if (keeps_view_state(pass)) {
    for (std::size_t view = 0U; view < kMaxRenderViews; ++view) {
      pass.lifecycle.initView(frame_pass_set_view_state(set, index, view));
    }
  }
  return !owns_state(pass) ||
         pass.lifecycle.init(frame_pass_set_state(set, index), dev);
}

/// Releases pass `index`'s state for every view, then its own state.
void release_pass(FramePassSet &set, std::size_t index,
                  const RenderDevice *dev) noexcept {
  const FramePass &pass = set.passes[index];
  if (keeps_view_state(pass)) {
    for (std::size_t view = 0U; view < kMaxRenderViews; ++view) {
      pass.lifecycle.releaseView(frame_pass_set_view_state(set, index, view),
                                 dev);
    }
  }
  if (owns_state(pass)) {
    pass.lifecycle.release(frame_pass_set_state(set, index), dev);
  }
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
  for (std::size_t r = 0U; r < set.lifetimes.size(); ++r) {
    set.lifetimes[r] =
        frame_resource_lifetime(passes, static_cast<FrameResource>(r));
  }
  for (std::size_t i = 0U; i < passes.size(); ++i) {
    set.available[i] = init_pass(set, i, dev);
    if (!set.available[i]) {
      report(core::LogLevel::Warning, passes[i],
             "could not build its state and will not run");
    }
  }
  set.initialized = true;
  return true;
}

bool prepare_frame_pass_set(FramePassSet &set,
                            std::span<const FramePass> passes,
                            const RenderDevice *dev) noexcept {
  if (!set.initialized && !set.refused) {
    static_cast<void>(init_frame_pass_set(set, passes, dev));
  }
  return set.initialized;
}

const char *frame_pass_set_missing_required(const FramePassSet &set) noexcept {
  if (!set.initialized) {
    return nullptr;
  }
  for (std::size_t i = 0U; i < set.passes.size(); ++i) {
    if (set.passes[i].lifecycle.required && !set.available[i]) {
      return set.passes[i].name;
    }
  }
  return nullptr;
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
      report(now ? core::LogLevel::Info
                 : (life.required ? core::LogLevel::Error
                                  : core::LogLevel::Warning),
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
      release_pass(set, i, dev);
    }
  }
  set = FramePassSet{};
}

} // namespace engine::renderer
