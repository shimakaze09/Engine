// Implements the AudioSource component's scene and prefab codec declared
// in serialization_util.h: its sound as an AssetRef beside the settings
// reflection describes, so the reader stays the reflected one and only
// the reference is written by hand.

#include "serialization_util.h"

#include "engine/content/asset_ref_json.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

/// Wire key of the emitter's sound reference.
constexpr const char *kSoundRefField = "sound";

} // namespace

void write_audio_source_component(
    core::JsonWriter &writer, const AudioSourceComponent &component) noexcept {
  writer.write_key(kJsonKeyAudioSourceComponent);
  writer.begin_object();
  content::write_asset_ref(writer, kSoundRefField, component.soundRef);
  // The reflected field names, in reflection order (reflect_types.cpp):
  // the reader below reads them through the same descriptor.
  writer.write_uint("bus", component.bus);
  writer.write_float("volume", component.volume);
  writer.write_float("pitch", component.pitch);
  writer.write_float("minDistance", component.minDistance);
  writer.write_float("rolloff", component.rolloff);
  writer.write_bool("enabled", component.enabled);
  writer.write_bool("playOnStart", component.playOnStart);
  writer.write_bool("loop", component.loop);
  writer.write_bool("spatial", component.spatial);
  writer.end_object();
}

bool read_audio_source_component(const core::JsonParser &parser,
                                 const core::JsonValue &value,
                                 const ReflectedComponentDescriptors &descs,
                                 AudioSourceComponent *outComponent) noexcept {
  if ((outComponent == nullptr) || (value.type != core::JsonValue::Type::Object)) {
    return false;
  }
  AudioSourceComponent component{};
  if (!read_reflected_component(parser, value,
                                component_descriptor(descs, &component),
                                &component)) {
    return false;
  }
  core::JsonValue refValue{};
  if (parser.get_object_field(value, kSoundRefField, &refValue) &&
      !content::read_asset_ref(parser, refValue, &component.soundRef)) {
    return false;
  }
  if (!audio_source_is_valid(component)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime
