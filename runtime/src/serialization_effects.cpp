// Implements the ParticleEmitter component's scene and prefab codec
// declared in serialization_util.h: its Particle System asset as an
// AssetRef beside the settings reflection describes, so the reader stays
// the reflected one and only the reference is written by hand.

#include "serialization_util.h"

#include "engine/content/asset_ref_json.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

/// Wire key of the emitter's asset reference.
constexpr const char *kSystemRefField = "system";

} // namespace

void write_particle_emitter_component(
    core::JsonWriter &writer,
    const ParticleEmitterComponent &component) noexcept {
  writer.write_key(kJsonKeyParticleEmitterComponent);
  writer.begin_object();
  content::write_asset_ref(writer, kSystemRefField, component.systemRef);
  // The reflected field names, in reflection order (reflect_types.cpp):
  // the reader below reads them through the same descriptor.
  writer.write_uint("seed", component.seed);
  writer.write_bool("enabled", component.enabled);
  writer.write_bool("playOnStart", component.playOnStart);
  writer.write_bool("worldSpace", component.worldSpace);
  writer.end_object();
}

bool read_particle_emitter_component(
    const core::JsonParser &parser, const core::JsonValue &value,
    const ReflectedComponentDescriptors &descs,
    ParticleEmitterComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (value.type != core::JsonValue::Type::Object)) {
    return false;
  }
  ParticleEmitterComponent component{};
  if (!read_reflected_component(parser, value,
                                component_descriptor(descs, &component),
                                &component)) {
    return false;
  }
  core::JsonValue refValue{};
  if (parser.get_object_field(value, kSystemRefField, &refValue) &&
      !content::read_asset_ref(parser, refValue, &component.systemRef)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime
