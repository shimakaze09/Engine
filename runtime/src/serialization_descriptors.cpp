// Implements find_reflected_component_descriptors (serialization_util.h):
// the one table pairing each reflected component's descriptor slot with
// the name its reflection registers under.

#include "serialization_util.h"

#include <utility>

#include "engine/core/logging.h"
#include "engine/runtime/reflect_types.h"

namespace engine::runtime {

bool find_reflected_component_descriptors(
    ReflectedComponentDescriptors *outDescs, const char *logChannel) noexcept {
  if (outDescs == nullptr) {
    return false;
  }
  ensure_runtime_reflection_registered();
  const core::TypeRegistry &registry = core::global_type_registry();
  using Slot = const core::TypeDescriptor *ReflectedComponentDescriptors::*;
  using Descs = ReflectedComponentDescriptors;
  static constexpr std::pair<Slot, const char *> kRows[] = {
      {&Descs::transform, "engine::runtime::Transform"},
      {&Descs::rigidBody, "engine::runtime::RigidBody"},
      {&Descs::springArm, "engine::runtime::SpringArmComponent"},
      {&Descs::reflectionProbe, "engine::runtime::ReflectionProbeComponent"},
      {&Descs::pointLight, "engine::runtime::PointLightComponent"},
      {&Descs::spotLight, "engine::runtime::SpotLightComponent"},
      {&Descs::sceneCapture, "engine::runtime::SceneCaptureComponent"},
      {&Descs::camera, "engine::runtime::CameraComponent"},
      {&Descs::characterController,
       "engine::runtime::CharacterControllerComponent"},
      {&Descs::navAgent, "engine::runtime::NavAgentComponent"},
      {&Descs::audioSource, "engine::runtime::AudioSourceComponent"},
      {&Descs::particleEmitter, "engine::runtime::ParticleEmitterComponent"},
      {&Descs::postVolume, "engine::runtime::PostVolumeComponent"},
      {&Descs::decal, "engine::runtime::DecalComponent"},
      {&Descs::meshScatter, "engine::runtime::MeshScatterComponent"},
      {&Descs::fog, "engine::runtime::FogComponent"}};
  bool found = true;
  for (const auto &[slot, name] : kRows) {
    outDescs->*slot = registry.find_type(name);
    found = found && ((outDescs->*slot) != nullptr);
  }
  if (!found && (logChannel != nullptr)) {
    core::log_message(core::LogLevel::Error, logChannel,
                      "missing runtime reflection descriptors");
  }
  return found;
}

} // namespace engine::runtime
