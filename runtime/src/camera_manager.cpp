// Implements camera manager behavior for the Engine runtime world.

#include "engine/runtime/camera_manager.h"

#include <cmath>
#include <cstdint>

#include "engine/core/logging.h"
#include "engine/math/interpolation.h"
#include "engine/math/world_component_types.h"

namespace engine::runtime {

namespace {
constexpr const char *kLogChannel = "camera";

/// True when a Vec3 carries only finite components.
bool finite_vec3(const math::Vec3 &v) noexcept {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/// Validates a camera entry and its priority at the manager boundary.
/// Every field evaluate() folds into frame state must be finite — one NaN
/// contaminates blend state, the view/culling camera, and the audio
/// listener until a clear resets it — and the documented range
/// relationships hold: a positive near plane, far beyond near, a
/// nonnegative blend speed, a projection this build knows, and a positive
/// orthographic size when the entry selects the orthographic projection.
bool camera_entry_valid(const CameraEntry &entry, float priority) noexcept {
  if (!finite_vec3(entry.position) || !finite_vec3(entry.target) ||
      !finite_vec3(entry.up)) {
    return false;
  }
  if (!std::isfinite(entry.fovRadians) || !std::isfinite(entry.nearPlane) ||
      !std::isfinite(entry.farPlane) ||
      !std::isfinite(entry.orthographicSize) ||
      !std::isfinite(entry.blendSpeed) || !std::isfinite(priority)) {
    return false;
  }
  if (!(entry.nearPlane > 0.0F) || !(entry.farPlane > entry.nearPlane)) {
    return false;
  }
  if (entry.blendSpeed < 0.0F) {
    return false;
  }
  if (!math::camera_projection_known(entry.projection) ||
      (math::projection_is_orthographic(entry.projection) &&
       !(entry.orthographicSize > 0.0F))) {
    return false;
  }
  return true;
}

float clamp01(float v) noexcept {
  if (v < 0.0F) {
    return 0.0F;
  }
  if (v > 1.0F) {
    return 1.0F;
  }
  return v;
}

} // namespace

bool CameraManager::push_camera(core::Entity ownerEntity,
                                const CameraEntry &entry,
                                float priority) noexcept {
  if (ownerEntity == core::kInvalidEntity) {
    return false;
  }

  // Validated before any slot is touched, so a refused push — a fresh
  // entry or an update to a live one — leaves the stack and the current
  // evaluated state exactly as they were.
  if (!camera_entry_valid(entry, priority)) {
    core::log_message(core::LogLevel::Warning, kLogChannel,
                      "push_camera rejected non-finite or out-of-range "
                      "camera parameters");
    return false;
  }

  // An existing owner's update adopts the whole caller payload — pose and
  // lens alike, the projection kind and orthographic size included — as one
  // struct copy so a field added to CameraEntry cannot be silently dropped
  // from republish. Only the manager-owned slot state survives the copy:
  // identity, activity, and the blend weight, which carries the entry's
  // position in an in-flight priority blend across per-frame republishes.
  for (auto &cam : m_cameras) {
    if (cam.active && (cam.ownerEntity == ownerEntity)) {
      const float blendWeight = cam.blendWeight;
      cam = entry;
      cam.ownerEntity = ownerEntity;
      cam.priority = priority;
      cam.blendWeight = blendWeight;
      cam.active = true;
      return true;
    }
  }

  for (auto &cam : m_cameras) {
    if (!cam.active) {
      cam = entry;
      cam.ownerEntity = ownerEntity;
      cam.priority = priority;
      cam.blendWeight = 0.0F;
      cam.active = true;
      return true;
    }
  }

  core::log_message(core::LogLevel::Warning, kLogChannel,
                    "camera manager full, cannot push another camera");
  return false;
}

bool CameraManager::pop_camera(core::Entity ownerEntity) noexcept {
  if (ownerEntity == core::kInvalidEntity) {
    return false;
  }

  for (auto &cam : m_cameras) {
    if (cam.active && (cam.ownerEntity == ownerEntity)) {
      cam.active = false;
      return true;
    }
  }
  return false;
}

void CameraManager::on_entity_destroyed(core::Entity entity) noexcept {
  static_cast<void>(pop_camera(entity));
}

const CameraEntry *CameraManager::active_camera() const noexcept {
  const CameraEntry *best = nullptr;
  for (const auto &cam : m_cameras) {
    if (!cam.active) {
      continue;
    }
    if ((best == nullptr) || (cam.priority > best->priority)) {
      best = &cam;
    }
  }
  return best;
}

bool CameraManager::add_shake(float amplitude, float frequency, float duration,
                              float decay) noexcept {
  // Same boundary rule as push_camera: shake parameters feed the evaluated
  // camera additively every frame, so non-finite values, a non-positive
  // duration, or a negative amplitude/frequency/decay are refused before
  // any slot activates.
  if (!std::isfinite(amplitude) || !std::isfinite(frequency) ||
      !std::isfinite(duration) || !std::isfinite(decay) ||
      !(duration > 0.0F) || (amplitude < 0.0F) || (frequency < 0.0F) ||
      (decay < 0.0F)) {
    core::log_message(core::LogLevel::Warning, kLogChannel,
                      "add_shake rejected non-finite or out-of-range shake "
                      "parameters");
    return false;
  }

  for (auto &shake : m_shakes) {
    if (!shake.active) {
      shake.amplitude = amplitude;
      shake.frequency = frequency;
      shake.duration = duration;
      shake.decay = decay;
      shake.elapsed = 0.0F;
      shake.active = true;
      return true;
    }
  }
  core::log_message(core::LogLevel::Warning, kLogChannel,
                    "camera shake slots full");
  return false;
}

/// Simple value noise: integer-lattice hash to [-1, 1] with smoothstep
/// interpolation between lattice points.
float CameraManager::noise1d(float t) noexcept {
  if (!std::isfinite(t)) {
    return 0.0F;
  }

  const double lattice = std::floor(static_cast<double>(t));
  constexpr double kUint32Period = 4294967296.0;
  double wrappedLattice = std::fmod(lattice, kUint32Period);
  if (wrappedLattice < 0.0) {
    wrappedLattice += kUint32Period;
  }
  const std::uint32_t i0 = static_cast<std::uint32_t>(wrappedLattice);
  const float frac = static_cast<float>(static_cast<double>(t) - lattice);

  const auto hash = [](std::uint32_t value) noexcept -> float {
    const std::uint32_t mixed = (value << 13U) ^ value;
    const std::uint32_t hashed =
        (mixed * ((mixed * mixed * 15731U) + 789221U) + 1376312589U) &
        0x7FFFFFFFU;
    return 1.0F - static_cast<float>(hashed) / 1073741824.0F;
  };
  const float v0 = hash(i0);
  const float v1 = hash(i0 + 1U);
  return math::lerp(v0, v1, math::smoothstep(0.0F, 1.0F, frac));
}

/// The projection kind and the culling mask never interpolate — the
/// winning camera's apply instantly (there is no meaningful matrix blend
/// between perspective and orthographic) while orthographicSize lerps
/// exactly like fovRadians, its perspective analogue.
void CameraManager::evaluate(float dt, CameraEntry *outCamera) noexcept {
  if (outCamera == nullptr) {
    return;
  }

  const CameraEntry *best = active_camera();
  if (best == nullptr) {
    // Nothing is live, so the next camera has nothing to blend from: it
    // cuts in, as a first camera does.
    cut();
    write_current(math::Vec3(0.0F, 0.0F, 0.0F), outCamera);
    return;
  }

  advance_weights(*best, dt);
  approach(*best, dt);
  m_currentProjection = best->projection;
  m_currentCullingMask = best->cullingMask;
  m_currentOverlayMask = best->overlayMask;
  m_hasEvaluated = true;

  write_current(advance_shakes(dt), outCamera);
}

void CameraManager::cut() noexcept { m_hasEvaluated = false; }

void CameraManager::advance_weights(const CameraEntry &live,
                                    float dt) noexcept {
  for (auto &cam : m_cameras) {
    if (!cam.active) {
      continue;
    }
    const bool isLive = &cam == &live;
    if (!m_hasEvaluated) {
      cam.blendWeight = isLive ? 1.0F : 0.0F;
    } else {
      const float share = cam.blendSpeed * dt;
      cam.blendWeight = clamp01(cam.blendWeight + (isLive ? share : -share));
    }
  }
}

void CameraManager::approach(const CameraEntry &live, float dt) noexcept {
  // Each call moves the pose by the weight again, so a call in which no
  // time passed would carry a hand-over on while the game stands still.
  if ((live.blendWeight < 1.0F) && !(dt > 0.0F)) {
    return;
  }
  if (!m_hasEvaluated) {
    m_currentPosition = live.position;
    m_currentTarget = live.target;
    m_currentUp = live.up;
    m_currentFov = live.fovRadians;
    m_currentNear = live.nearPlane;
    m_currentFar = live.farPlane;
    m_currentOrthoSize = live.orthographicSize;
    return;
  }
  const float t = live.blendWeight;
  m_currentPosition = math::lerp(m_currentPosition, live.position, t);
  m_currentTarget = math::lerp(m_currentTarget, live.target, t);
  m_currentUp = math::lerp(m_currentUp, live.up, t);
  m_currentFov = math::lerp(m_currentFov, live.fovRadians, t);
  m_currentNear = math::lerp(m_currentNear, live.nearPlane, t);
  m_currentFar = math::lerp(m_currentFar, live.farPlane, t);
  m_currentOrthoSize = math::lerp(m_currentOrthoSize, live.orthographicSize, t);
}

math::Vec3 CameraManager::advance_shakes(float dt) noexcept {
  math::Vec3 shakeOffset(0.0F, 0.0F, 0.0F);
  for (auto &shake : m_shakes) {
    if (!shake.active) {
      continue;
    }
    shake.elapsed += dt;
    if (shake.elapsed >= shake.duration) {
      shake.active = false;
      continue;
    }
    const float progress = shake.elapsed / shake.duration;
    const float envelope = shake.amplitude * math::det_exp(-shake.decay * progress);
    const float phase = shake.elapsed * shake.frequency;
    shakeOffset.x += envelope * noise1d(phase);
    shakeOffset.y += envelope * noise1d(phase + 100.0F);
    shakeOffset.z += envelope * noise1d(phase + 200.0F);
  }
  return shakeOffset;
}

void CameraManager::write_current(const math::Vec3 &shake,
                                  CameraEntry *out) const noexcept {
  out->position = math::add(m_currentPosition, shake);
  out->target = math::add(m_currentTarget, shake);
  out->up = m_currentUp;
  out->fovRadians = m_currentFov;
  out->nearPlane = m_currentNear;
  out->farPlane = m_currentFar;
  out->projection = m_currentProjection;
  out->cullingMask = m_currentCullingMask;
  out->overlayMask = m_currentOverlayMask;
  out->orthographicSize = m_currentOrthoSize;
}

void CameraManager::clear() noexcept {
  for (auto &cam : m_cameras) {
    cam = CameraEntry{};
  }
  for (auto &shake : m_shakes) {
    shake = CameraShakeEntry{};
  }
  m_hasEvaluated = false;
  m_currentProjection = 0U;
  m_currentCullingMask = math::kRenderLayersAll;
  m_currentOverlayMask = 0U;
  m_currentOrthoSize = 5.0F;
}

std::size_t CameraManager::camera_count() const noexcept {
  std::size_t count = 0U;
  for (const auto &cam : m_cameras) {
    if (cam.active) {
      ++count;
    }
  }
  return count;
}

} // namespace engine::runtime
