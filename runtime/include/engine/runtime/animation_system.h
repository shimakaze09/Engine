// Declares the runtime animation system: animation controller assets
// (skeleton, clips, and a minimal state machine parsed from JSON, each
// stored at the size its asset declares), the fixed-slot controller
// registry, per-step evaluation with crossfade and clip-timeline events,
// and the parameter API gameplay drives.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/entity.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/runtime/animation.h"

namespace engine::runtime {

class World;

/// Distinct controllers loaded at once; a slot costs a pointer until a
/// controller loads into it.
inline constexpr std::size_t kMaxAnimControllers = 256U;
/// Per-controller ceilings. A controller's tables are allocated at load to
/// the counts its asset declares, so these bound malformed or runaway
/// assets rather than size storage; a controller past one is refused whole,
/// with the file and the ceiling logged.
inline constexpr std::size_t kMaxAnimClips = 256U;
inline constexpr std::size_t kMaxAnimStates = 256U;
inline constexpr std::size_t kMaxAnimTransitions = 1024U;
inline constexpr std::size_t kMaxAnimEvents = 1024U;
inline constexpr std::size_t kMaxFiredAnimEvents = 32U;

/// Comparison a transition applies to its parameter value.
enum class AnimCondition : std::uint8_t {
  Greater = 0,
  Less = 1,
  Equals = 2,
};

/// One state machine state: a clip index with loop and speed settings.
struct AnimState final {
  std::uint32_t nameHash = 0U;
  std::uint32_t clipIndex = 0U;
  bool loop = true;
  float speed = 1.0F;
};

/// One transition: taken from fromState (kInvalidAnimSlot = any state)
/// when the named parameter satisfies the condition; the new state blends
/// in over blendSeconds.
struct AnimTransition final {
  std::uint32_t fromState = kInvalidAnimSlot;
  std::uint32_t toState = 0U;
  std::uint32_t paramHash = 0U;
  AnimCondition condition = AnimCondition::Greater;
  float value = 0.0F;
  float blendSeconds = 0.15F;
};

/// One clip-timeline event (e.g. a footstep) fired when playback crosses
/// timeSeconds within the owning clip.
struct AnimEvent final {
  static constexpr std::size_t kMaxNameLength = 31U; // +1 for null
  std::uint32_t clipIndex = 0U;
  float timeSeconds = 0.0F;
  std::uint32_t nameHash = 0U;
  char name[kMaxNameLength + 1U] = {};
};

/// One loaded animation controller: the skeleton, its clips, and the
/// state machine description shared by every entity referencing the same
/// controller JSON. Each table holds exactly its count entries, allocated
/// when the controller loads; evaluation only reads them.
struct AnimControllerData final {
  bool active = false;
  char sourcePath[128] = {};
  AnimSkeleton skeleton{};
  std::uint32_t clipCount = 0U;
  core::NothrowBuffer<AnimationClip> clips{};
  core::NothrowBuffer<std::uint32_t> clipNameHashes{};
  std::uint32_t initialState = 0U;
  std::uint32_t stateCount = 0U;
  core::NothrowBuffer<AnimState> states{};
  std::uint32_t transitionCount = 0U;
  core::NothrowBuffer<AnimTransition> transitions{};
  std::uint32_t eventCount = 0U;
  core::NothrowBuffer<AnimEvent> events{};
};

/// One event fired during the last update_animations call.
struct FiredAnimEvent final {
  core::Entity entity{};
  std::uint32_t nameHash = 0U;
  char name[AnimEvent::kMaxNameLength + 1U] = {};
};

/// Loads (or returns the cached slot of) the controller JSON at the VFS
/// path; kInvalidAnimSlot on parse or budget failure (logged).
std::uint32_t acquire_anim_controller(const char *virtualPath) noexcept;

/// Read access to a loaded controller; nullptr when the slot is empty.
const AnimControllerData *get_anim_controller(std::uint32_t slot) noexcept;

/// Clears every cached controller (scene teardown and tests).
void reset_anim_controllers() noexcept;

/// Advances every AnimationComponent by dt seconds: resolves controllers,
/// evaluates transitions and crossfades, computes skinning palettes, hands
/// them to the renderer, and stamps each component's paletteSlot.
void update_animations(World &world, float dt) noexcept;

/// Queues a write of the entity's named animation parameter, new or not. The
/// next update_animations applies it before it looks at any transition, so
/// scripts may call this from any phase. An entity without an animation
/// component is passed over then, and a new parameter past
/// AnimationComponent::kMaxParams is refused with a warning. False for an
/// empty name or a full queue; a full one warns.
bool queue_anim_param(core::Entity entity, const char *name,
                      float value) noexcept;

/// Number of events fired by the last update_animations call.
std::size_t fired_anim_event_count() noexcept;

/// One fired event by index; nullptr when out of range.
const FiredAnimEvent *fired_anim_event_at(std::size_t index) noexcept;

} // namespace engine::runtime
