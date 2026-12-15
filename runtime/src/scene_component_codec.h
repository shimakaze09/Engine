// The scene file's per-component codec: which key each persistent
// component is written under and how its value is read and written. The
// scene serializer and the per-entity codec (scene_entity_codec.cpp) both
// expand ENGINE_PERSISTENT_COMPONENT_TABLE over these, so a component has
// one wire shape wherever a scene's JSON is read or written.

#pragma once

#include <cstdint>
#include <type_traits>

#include "engine/core/json.h"
#include "engine/runtime/serialization_keys.h"
#include "engine/runtime/world.h"
#include "serialization_util.h"

namespace engine::runtime {

/// v6 names mesh and material assets by their persistent reference rather
/// than by a hash of their path, so a scene keeps drawing after an asset
/// is renamed, moved or recooked. The project is unreleased, so the tree
/// was migrated once and the reader accepts this version alone.
inline constexpr std::uint32_t kCurrentSceneVersion = 6U;

/// A scene entity's keys: its persistent id, its components object, and
/// the bare name NameComponent is written as.
inline constexpr const char *kComponentsKey = "components";
inline constexpr const char *kPersistentIdKey = "persistentId";
inline constexpr const char *kNameFieldKey = "name";

// Membership and row order for both serializer directions expand from
// ENGINE_PERSISTENT_COMPONENT_TABLE; only each type's wire shape lives
// below. A new registry row without a descriptor/decode/encode path fails
// to compile, so a persistent component cannot be silently absent from the
// scene format.

/// Scene key for a row: the registry key, except NameComponent's
/// pre-registry bare "name" field.
template <typename T>
const char *scene_component_key(const char *registryKey) noexcept {
  if constexpr (std::is_same_v<T, NameComponent>) {
    return kNameFieldKey;
  } else {
    return registryKey;
  }
}

/// Decodes one component value into `out`; the default path is the
/// reflected codec, with the custom wire shapes (collider payloads, mesh
/// LODs, light enums, foliage arrays, tag arrays, the bare Name/Script
/// strings, and
/// Animation's string-or-object) enumerated explicitly.
template <typename T>
bool decode_scene_component(const core::JsonParser &parser,
                            const core::JsonValue &value,
                            const ReflectedComponentDescriptors &descs,
                            std::uint32_t documentVersion, T *out) noexcept {
  if constexpr (std::is_same_v<T, Collider>) {
    return read_collider_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, MeshComponent>) {
    return read_mesh_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, SkyLightComponent>) {
    return read_sky_light_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, NavMeshSurfaceComponent>) {
    return read_nav_mesh_surface_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, LightComponent>) {
    return read_light_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, FoliagePatchComponent>) {
    return read_foliage_patch_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, AudioSourceComponent>) {
    return read_audio_source_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, ParticleEmitterComponent>) {
    return read_particle_emitter_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, MaterialSlotsComponent>) {
    return read_material_slots_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, CameraComponent>) {
    return read_camera_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, PostVolumeComponent>) {
    return read_post_volume_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, DecalComponent>) {
    return read_decal_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, MeshScatterComponent>) {
    return read_mesh_scatter_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, ReflectionProbeComponent> ||
                       std::is_same_v<T, SceneCaptureComponent> ||
                       std::is_same_v<T, PointLightComponent> ||
                       std::is_same_v<T, SpotLightComponent>) {
    T component{};
    if (!read_culling_mask_component(parser, value,
                                     component_descriptor(descs, out),
                                     &component, &component.cullingMask)) {
      return false;
    }
    *out = component;
    return true;
  } else if constexpr (std::is_same_v<T, NameComponent>) {
    // Strict copy: an authored name that cannot round-trip through the
    // component's fixed field fails the load instead of silently losing
    // bytes a later save would make permanent.
    return parser.copy_string_strict(value, out->name, sizeof(out->name));
  } else if constexpr (std::is_same_v<T, ScriptComponent>) {
    return read_script_component(parser, value, false, out);
  } else if constexpr (std::is_same_v<T, AnimationComponent>) {
    return read_animation_component(parser, value, false, out);
  } else if constexpr (std::is_same_v<T, TagSetComponent>) {
    return read_tag_set_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, ScriptPropertiesComponent>) {
    return read_script_properties_component(parser, value, out);
  } else {
    static_cast<void>(documentVersion);
    return read_reflected_component(parser, value,
                                    component_descriptor(descs, out), out);
  }
}

/// The components whose writer cannot fail, so it returns nothing.
template <typename T>
inline constexpr bool kWriterCannotFail =
    std::is_same_v<T, MeshComponent> || std::is_same_v<T, SkyLightComponent> ||
    std::is_same_v<T, NavMeshSurfaceComponent> ||
    std::is_same_v<T, LightComponent> ||
    std::is_same_v<T, FoliagePatchComponent> ||
    std::is_same_v<T, AudioSourceComponent> ||
    std::is_same_v<T, ParticleEmitterComponent> ||
    std::is_same_v<T, MaterialSlotsComponent>;

/// Writes one of the kWriterCannotFail components under its key.
template <typename T>
void write_infallible_component(core::JsonWriter &writer,
                                const T &component) noexcept {
  if constexpr (std::is_same_v<T, MeshComponent>) {
    write_mesh_component(writer, component);
  } else if constexpr (std::is_same_v<T, SkyLightComponent>) {
    write_sky_light_component(writer, component);
  } else if constexpr (std::is_same_v<T, NavMeshSurfaceComponent>) {
    write_nav_mesh_surface_component(writer, component);
  } else if constexpr (std::is_same_v<T, LightComponent>) {
    write_light_component(writer, component);
  } else if constexpr (std::is_same_v<T, FoliagePatchComponent>) {
    write_foliage_patch_component(writer, component);
  } else if constexpr (std::is_same_v<T, AudioSourceComponent>) {
    write_audio_source_component(writer, component);
  } else if constexpr (std::is_same_v<T, ParticleEmitterComponent>) {
    write_particle_emitter_component(writer, component);
  } else {
    static_assert(std::is_same_v<T, MaterialSlotsComponent>);
    write_material_slots_component(writer, component);
  }
}

/// Encodes one component under its key; mirrors decode_scene_component's
/// shape split. Empty Script/Animation paths write nothing, matching the
/// pre-registry writer.
template <typename T>
bool encode_scene_component(core::JsonWriter &writer, const char *key,
                            const ReflectedComponentDescriptors &descs,
                            const T &component) noexcept {
  if constexpr (std::is_same_v<T, Collider>) {
    return write_collider_component(writer, component);
  } else if constexpr (kWriterCannotFail<T>) {
    write_infallible_component(writer, component);
    return true;
  } else if constexpr (std::is_same_v<T, CameraComponent>) {
    return write_camera_component(writer, descs, component);
  } else if constexpr (std::is_same_v<T, PostVolumeComponent>) {
    return write_post_volume_component(writer, descs, component);
  } else if constexpr (std::is_same_v<T, DecalComponent>) {
    return write_decal_component(writer, descs, component);
  } else if constexpr (std::is_same_v<T, MeshScatterComponent>) {
    return write_mesh_scatter_component(writer, descs, component);
  } else if constexpr (std::is_same_v<T, ReflectionProbeComponent> ||
                       std::is_same_v<T, SceneCaptureComponent> ||
                       std::is_same_v<T, PointLightComponent> ||
                       std::is_same_v<T, SpotLightComponent>) {
    return write_culling_mask_component(writer, key,
                                        component_descriptor(descs, &component),
                                        &component, component.cullingMask);
  } else if constexpr (std::is_same_v<T, NameComponent>) {
    writer.write_string(key, component.name);
    return true;
  } else if constexpr (std::is_same_v<T, ScriptComponent>) {
    write_script_component(writer, key, component);
    return true;
  } else if constexpr (std::is_same_v<T, AnimationComponent>) {
    write_animation_component(writer, key, component);
    return true;
  } else if constexpr (std::is_same_v<T, TagSetComponent>) {
    write_tag_set_component(writer, key, component);
    return true;
  } else if constexpr (std::is_same_v<T, ScriptPropertiesComponent>) {
    write_script_properties_component(writer, key, component);
    return true;
  } else {
    return write_reflected_component(
        writer, key, component_descriptor(descs, &component), &component);
  }
}

} // namespace engine::runtime
