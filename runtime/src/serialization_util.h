// Shared file-IO and JSON field helpers for the runtime serializers.
// scene_serializer.cpp and prefab_serializer.cpp previously kept diverging
// private copies of these (REVIEW_FINDINGS S5); this module-internal header
// is now the single implementation both compile against.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>

#include "engine/core/asset_identity.h"
#include "engine/core/json.h"
#include "engine/core/reflect.h"
#include "engine/core/validation_report.h"
#include "engine/math/quat.h"
#include "engine/math/vec2.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

// --- Whole-file IO ---------------------------------------------------------

/// The longest OS path a document read or write resolves a virtual path to.
inline constexpr std::size_t kMaxDocumentOsPath = 1024U;

/// The OS path a scene, prefab or other document at `path` lives at: a
/// path under a mounted virtual prefix ("assets/level.scene") resolves
/// through the VFS into `buffer`, so it names the project's file wherever
/// the process was started; any other path (an OS path from a file
/// dialog, or one under no mount) is returned as it is. A virtual path
/// whose resolution does not fit `buffer` is returned unresolved, and
/// then names no file.
const char *resolve_document_path(const char *path, char *buffer,
                                  std::size_t capacity) noexcept;

/// Opens `path` for binary reading; false on null args or open failure.
/// Deliberately read-only: every production write goes through
/// write_text_file's atomic replacement, so this header offers no
/// truncating-open counterpart for a caller to bypass it with.
bool open_file_for_read(const char *path, FILE **outFile) noexcept;
/// Reads an entire file, at `path` as resolve_document_path resolves it,
/// into a null-terminated heap buffer. Fails on empty files, short reads,
/// or allocation failure.
bool read_text_file(const char *path, std::unique_ptr<char[]> *outBuffer,
                    std::size_t *outSize) noexcept;
/// Writes `size` bytes to `path`, as resolve_document_path resolves it,
/// through the staged atomic replace; false unless every byte lands.
bool write_text_file(const char *path, const char *text,
                     std::size_t size) noexcept;

// --- Schema version --------------------------------------------------------

/// JSON key naming the schema revision a document was written against.
/// Both runtime serializers write it and gate their reads on it.
inline constexpr const char *kSchemaVersionKey = "version";

/// Whether a document's schema revision is the one this build reads.
///
/// Exactly one: the key must be present and hold `currentVersion`. An
/// older revision is refused rather than migrated, because the project is
/// unreleased — the tree is migrated once per format change and no
/// dual-read layer is kept. Reading an older revision through a newer
/// reader is the failure this guards: the fields it no longer knows would
/// be dropped in silence, and the document would resave as a reduction of
/// itself. A newer revision is refused for the same reason in the other
/// direction.
///
/// `noun` names the document in the diagnostics logged on `channel`.
/// Callers check this before consuming any payload, so a refused document
/// leaves the destination untouched.
bool schema_version_supported(const core::JsonParser &parser,
                              const core::JsonValue &root,
                              std::uint32_t currentVersion, const char *noun,
                              const char *channel,
                              std::uint32_t *outVersion = nullptr) noexcept;

/// Names every key of a scene or prefab document that no reader looked
/// up, so a misspelt component, a field from a newer build or a key a
/// codec forgot is reported instead of vanishing on the next save.
/// `tracker` must have been set on the parser for the whole read. Each
/// unread key is a Warning `unknown_key` in `report` (when given, keyed by
/// its path) and in the log on `channel`, naming `noun` and `documentPath`;
/// the first 32 are logged one by one, then one line gives the total.
/// Keys a past format carried and this build retires on purpose are not
/// reported. The document still loads. Returns the number reported; an
/// unarmed tracker skips the check with one Info line and returns 0.
std::size_t report_unread_document_keys(
    const core::JsonValue &root, const core::JsonReadTracker &tracker,
    const char *noun, const char *documentPath, const char *channel,
    core::ValidationReport *report) noexcept;

// --- Vector / quaternion JSON fields (fixed-size float arrays) -------------

/// Writes a Vec2 as a 2-element float array under `key`.
void write_vec2(core::JsonWriter &writer, const char *key,
                const math::Vec2 &value) noexcept;
/// Writes a Vec3 as a 3-element float array under `key`.
void write_vec3(core::JsonWriter &writer, const char *key,
                const math::Vec3 &value) noexcept;
/// Writes a Vec4 as a 4-element float array under `key`.
void write_vec4(core::JsonWriter &writer, const char *key,
                const math::Vec4 &value) noexcept;
/// Writes a Quat as a 4-element float array (x, y, z, w) under `key`.
void write_quat(core::JsonWriter &writer, const char *key,
                const math::Quat &value) noexcept;

/// Reads exactly `expectedCount` floats from a JSON array; the element count
/// must match exactly (serializers always write exact-size arrays).
bool read_float_array(const core::JsonParser &parser,
                      const core::JsonValue &arrayValue, float *outValues,
                      std::size_t expectedCount) noexcept;
/// Reads an optional float field strictly: absent leaves `*out` (the
/// caller's default), present and a number assigns it, present and anything
/// else fails with an Error naming the field, because loading the default
/// would overwrite the authored value on the next save.
bool read_optional_float_strict(const core::JsonParser &parser,
                                const core::JsonValue &object, const char *key,
                                float *out) noexcept;

/// Wire keys of the mesh and material references a component carries.
inline constexpr const char *kMeshRefField = "mesh";
inline constexpr const char *kMaterialRefField = "material";

/// Reads a Vec2 from a 2-element float array.
bool read_vec2(const core::JsonParser &parser, const core::JsonValue &value,
               math::Vec2 *outVec) noexcept;
/// Reads a Vec3 from a 3-element float array.
bool read_vec3(const core::JsonParser &parser, const core::JsonValue &value,
               math::Vec3 *outVec) noexcept;
/// Reads a Vec4 from a 4-element float array.
bool read_vec4(const core::JsonParser &parser, const core::JsonValue &value,
               math::Vec4 *outVec) noexcept;
/// Reads a Quat from a 4-element float array (x, y, z, w).
bool read_quat(const core::JsonParser &parser, const core::JsonValue &value,
               math::Quat *outQuat) noexcept;

// --- Reflection-backed component codecs ------------------------------------

/// Reflection descriptors for the component types both serializers encode
/// through core reflection metadata (registered in reflect_types.cpp).
struct ReflectedComponentDescriptors final {
  const core::TypeDescriptor *transform = nullptr;
  const core::TypeDescriptor *rigidBody = nullptr;
  const core::TypeDescriptor *springArm = nullptr;
  const core::TypeDescriptor *reflectionProbe = nullptr;
  const core::TypeDescriptor *pointLight = nullptr;
  const core::TypeDescriptor *spotLight = nullptr;
  const core::TypeDescriptor *sceneCapture = nullptr;
  const core::TypeDescriptor *camera = nullptr;
  const core::TypeDescriptor *characterController = nullptr;
  const core::TypeDescriptor *navAgent = nullptr;
  const core::TypeDescriptor *audioSource = nullptr;
  const core::TypeDescriptor *particleEmitter = nullptr;
  const core::TypeDescriptor *postVolume = nullptr;
  const core::TypeDescriptor *decal = nullptr;
  const core::TypeDescriptor *meshScatter = nullptr;
  const core::TypeDescriptor *fog = nullptr;
};

/// Fog descriptor selector: every field is reflected.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const FogComponent *) noexcept {
  return *descs.fog;
}
/// Reflection descriptor for a reflected component type (one overload per
/// type; a new reflected row without one fails to compile).
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const Transform *) noexcept {
  return *descs.transform;
}
/// RigidBody descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const RigidBody *) noexcept {
  return *descs.rigidBody;
}
/// SpringArm descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const SpringArmComponent *) noexcept {
  return *descs.springArm;
}
/// CharacterController descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const CharacterControllerComponent *) noexcept {
  return *descs.characterController;
}
/// NavAgent descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const NavAgentComponent *) noexcept {
  return *descs.navAgent;
}
/// AudioSource descriptor selector: its reflected settings; the sound is
/// written beside them (write_audio_source_component).
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const AudioSourceComponent *) noexcept {
  return *descs.audioSource;
}
/// ParticleEmitter descriptor selector: its reflected settings; the asset
/// is written beside them (write_particle_emitter_component).
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const ParticleEmitterComponent *) noexcept {
  return *descs.particleEmitter;
}
/// ReflectionProbe descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const ReflectionProbeComponent *) noexcept {
  return *descs.reflectionProbe;
}
/// PointLight descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const PointLightComponent *) noexcept {
  return *descs.pointLight;
}
/// SpotLight descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const SpotLightComponent *) noexcept {
  return *descs.spotLight;
}
/// SceneCapture descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const SceneCaptureComponent *) noexcept {
  return *descs.sceneCapture;
}
/// Camera descriptor selector.
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const CameraComponent *) noexcept {
  return *descs.camera;
}
/// PostVolume descriptor selector: its reflected box and blend; the
/// profile is written beside them (write_post_volume_component).
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const PostVolumeComponent *) noexcept {
  return *descs.postVolume;
}
/// The decal's reflected box and sort order; its material and receiver
/// layers are written beside them (write_decal_component).
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const DecalComponent *) noexcept {
  return *descs.decal;
}
/// The scatter's reflected settings; its mesh, material and layers are
/// written beside them (write_mesh_scatter_component).
inline const core::TypeDescriptor &
component_descriptor(const ReflectedComponentDescriptors &descs,
                     const MeshScatterComponent *) noexcept {
  return *descs.meshScatter;
}

/// Looks up every reflected component descriptor; logs under `logChannel`
/// and fails when any registration is missing.
bool find_reflected_component_descriptors(
    ReflectedComponentDescriptors *outDescs, const char *logChannel) noexcept;

/// Writes `instance`'s reflected fields, one member per field descriptor
/// in descriptor order, into the object the caller has open, so a codec
/// can write members of its own beside them.
bool write_reflected_fields(core::JsonWriter &writer,
                            const core::TypeDescriptor &descriptor,
                            const void *instance) noexcept;
/// Writes `instance` as a JSON object keyed `componentName`, one entry per
/// reflection field descriptor.
bool write_reflected_component(core::JsonWriter &writer,
                               const char *componentName,
                               const core::TypeDescriptor &descriptor,
                               const void *instance) noexcept;
/// Reads reflected fields into `instance`; missing fields keep the caller's
/// defaults, present-but-malformed fields fail the read.
bool read_reflected_component(const core::JsonParser &parser,
                              const core::JsonValue &componentObject,
                              const core::TypeDescriptor &descriptor,
                              void *instance) noexcept;

// --- SkyLightComponent / MeshComponent / LightComponent --------------------

/// Writes the sky light under kJsonKeySkyLightComponent as
/// {"environment": "<ref>"}, the reference only when set; the resolved id
/// is runtime state and is never written.
void write_sky_light_component(core::JsonWriter &writer,
                               const SkyLightComponent &component) noexcept;
/// Reads a sky light; an absent environment leaves it nil, and a present
/// one that is not a valid reference fails the read.
bool read_sky_light_component(const core::JsonParser &parser,
                              const core::JsonValue &value,
                              SkyLightComponent *outComponent) noexcept;

/// Writes the mesh component under kJsonKeyMeshComponent: the authored
/// mesh and material references (each only when set) and the inline
/// material fallback. The resolved ids beside the references are runtime
/// state and are never written.
void write_mesh_component(core::JsonWriter &writer,
                          const MeshComponent &component) noexcept;
/// Reads a mesh component. The mesh and material references are read
/// strictly; a present-but-unparsable one fails the read.
bool read_mesh_component(const core::JsonParser &parser,
                         const core::JsonValue &meshObject,
                         MeshComponent *outComponent) noexcept;
/// Writes the light component under kJsonKeyLightComponent, its culling
/// mask only when it leaves out a render layer
/// (serialization_light.cpp).
void write_light_component(core::JsonWriter &writer,
                           const LightComponent &component) noexcept;
/// Reads a light component; a type this build does not know, or any
/// malformed field, refuses it.
bool read_light_component(const core::JsonParser &parser,
                          const core::JsonValue &lightObject,
                          LightComponent *outComponent) noexcept;

// --- Collider -------------------------------------------------------------

/// Writes every collider field, including its validated shape and local pose.
bool write_collider_component(core::JsonWriter &writer,
                              const Collider &component) noexcept;
/// Reads a collider strictly while retaining defaults for omitted legacy data.
bool read_collider_component(const core::JsonParser &parser,
                             const core::JsonValue &colliderObject,
                             Collider *outComponent) noexcept;

// --- FoliagePatchComponent -------------------------------------------------

/// Writes the full foliage patch object (LOD mesh references, material,
/// wind, and the clamped instance array) under
/// kJsonKeyFoliagePatchComponent.
void write_foliage_patch_component(
    core::JsonWriter &writer, const FoliagePatchComponent &component) noexcept;
/// Reads a foliage patch object. Strict: any present-but-malformed field
/// fails the read (missing fields keep component defaults). Instance counts
/// are clamped to kMaxInstances and the serialized instanceCount.
bool read_foliage_patch_component(const core::JsonParser &parser,
                                  const core::JsonValue &foliageObject,
                                  FoliagePatchComponent *outComponent) noexcept;

// --- TagSetComponent -------------------------------------------------------

/// Writes the entity's tags as a string array under `key`, in their order.
void write_tag_set_component(core::JsonWriter &writer, const char *key,
                             const TagSetComponent &component) noexcept;
/// Reads a tag array. Strict: a value that is not an array of strings, more
/// than kMaxTags entries, a tag that is not a name token of at most
/// kMaxTagLength characters, or a repeat ignoring case fails the read;
/// nothing is truncated or dropped.
bool read_tag_set_component(const core::JsonParser &parser,
                            const core::JsonValue &tagArray,
                            TagSetComponent *outComponent) noexcept;

// --- NavMeshSurfaceComponent ----------------------------------------------

/// Writes the navigation surface under kJsonKeyNavMeshSurfaceComponent:
/// its volume, its agent and, once a bake has named one, its .navmesh
/// path.
void write_nav_mesh_surface_component(
    core::JsonWriter &writer,
    const NavMeshSurfaceComponent &component) noexcept;
/// Reads a navigation surface. Absent fields keep their defaults; a
/// present field of the wrong type, or a path that does not fit whole,
/// fails the read.
bool read_nav_mesh_surface_component(
    const core::JsonParser &parser, const core::JsonValue &value,
    NavMeshSurfaceComponent *outComponent) noexcept;

// --- ScriptComponent -------------------------------------------------------

/// Writes an entity's behaviour list under `key`. One enabled behaviour
/// writes the bare script path the format has always used, so existing
/// files stay byte-identical. Any other list writes an array in call
/// order: an enabled behaviour as its path, a disabled one as
/// {"scriptPath": path, "enabled": false}. An empty list writes nothing.
void write_script_component(core::JsonWriter &writer, const char *key,
                            const ScriptComponent &component) noexcept;
/// Reads a behaviour list: a path string (one enabled behaviour; the empty
/// string is no behaviour), or an array of one to kMaxScriptBehaviours
/// entries, each a path string or an object with a required "scriptPath"
/// and an optional bool "enabled". `allowPathObject` also accepts a bare
/// {"scriptPath": ...} object, the prefab format's legacy spelling. Strict:
/// an empty or over-long path inside an array or object, a repeated
/// script, an unknown member, an empty or too-long array, or any other
/// JSON type fails the read; nothing is truncated or dropped.
bool read_script_component(const core::JsonParser &parser,
                           const core::JsonValue &value, bool allowPathObject,
                           ScriptComponent *outComponent) noexcept;

// --- ScriptPropertiesComponent ---------------------------------------------

/// Writes an entity's script property overrides under `key`. When every
/// override belongs to the first behaviour, the value is one object with a
/// member per override in their order; otherwise it is an array holding
/// one such object per behaviour index, up to the last one with an
/// override, `{}` for a behaviour with none. A bool writes as true/false,
/// a string as a string, an integer as a JSON integer and a float always
/// with a '.' or an exponent, so the reader tells the two apart as Lua 5.4
/// does. An empty set writes nothing.
void write_script_properties_component(
    core::JsonWriter &writer, const char *key,
    const ScriptPropertiesComponent &component) noexcept;
/// Reads property overrides: an object (the first behaviour's) or an array
/// of up to kMaxScriptBehaviours objects (behaviour i's at index i).
/// Strict: any other shape, more than kMaxOverrides overrides in all, a
/// name that is not a Lua identifier of at most 31 bytes, a name repeated
/// within one behaviour, a string past 47 bytes, a non-finite or
/// out-of-range number, or any other JSON type fails the read; nothing is
/// truncated or dropped.
bool read_script_properties_component(
    const core::JsonParser &parser, const core::JsonValue &value,
    ScriptPropertiesComponent *outComponent) noexcept;

// --- AudioSourceComponent (serialization_audio.cpp) ------------------------

/// Writes the sound emitter under kJsonKeyAudioSourceComponent: its sound
/// as an AssetRef under "sound", then its reflected settings under their
/// field names.
void write_audio_source_component(core::JsonWriter &writer,
                                  const AudioSourceComponent &component) noexcept;
/// Reads a sound emitter. An absent field keeps its default; a malformed
/// one, a setting out of range or a bus this build does not know refuses
/// the whole component.
bool read_audio_source_component(const core::JsonParser &parser,
                                 const core::JsonValue &value,
                                 const ReflectedComponentDescriptors &descs,
                                 AudioSourceComponent *outComponent) noexcept;

// --- Culling masks (serialization_culling_mask.cpp) -------------------------

/// Writes a render-layer culling mask as "cullingMask" into the open
/// object, only when it leaves out a layer, so a component that sets none
/// keeps the form it had without one.
void write_culling_mask(core::JsonWriter &writer,
                        std::uint32_t cullingMask) noexcept;
/// Reads the "cullingMask" member of `object` into `*cullingMask`: absent
/// is every layer; a present value that is not an unsigned 32-bit integer
/// returns false and leaves `*cullingMask` unchanged.
bool read_culling_mask(const core::JsonParser &parser,
                       const core::JsonValue &object,
                       std::uint32_t *cullingMask) noexcept;
/// Writes `instance`, of type `descriptor`, under `key`: its reflected
/// fields, then its culling mask as write_culling_mask writes it. For the
/// components whose other fields are all reflected: the reflection probe,
/// the scene capture, the point and spot lights.
bool write_culling_mask_component(core::JsonWriter &writer, const char *key,
                                  const core::TypeDescriptor &descriptor,
                                  const void *instance,
                                  std::uint32_t cullingMask) noexcept;
/// Reads a component written so into `instance` and `*cullingMask`; a
/// malformed field refuses the whole component.
bool read_culling_mask_component(const core::JsonParser &parser,
                                 const core::JsonValue &value,
                                 const core::TypeDescriptor &descriptor,
                                 void *instance,
                                 std::uint32_t *cullingMask) noexcept;

// --- PostVolumeComponent (serialization_post_volume.cpp) -----------------

/// Writes the volume under kJsonKeyPostVolumeComponent: its reflected box,
/// priority and blend, then its Post Profile as an AssetRef under
/// "profile" when it names one.
bool write_post_volume_component(core::JsonWriter &writer,
                                 const ReflectedComponentDescriptors &descs,
                                 const PostVolumeComponent &component) noexcept;
/// Reads a volume. An absent field keeps its default; a malformed one, a
/// "profile" that is not an asset reference, or a volume
/// post_volume_is_valid refuses, refuses the whole component.
bool read_post_volume_component(const core::JsonParser &parser,
                                const core::JsonValue &value,
                                const ReflectedComponentDescriptors &descs,
                                PostVolumeComponent *outComponent) noexcept;

// --- DecalComponent (serialization_decal.cpp) -----------------------------

/// Writes the decal under kJsonKeyDecalComponent: its reflected box and
/// sort order, its material as an AssetRef under "material", and its
/// receiver layers under "layers" only when they leave out a layer. The
/// resolved material id is runtime state and is never written.
bool write_decal_component(core::JsonWriter &writer,
                           const ReflectedComponentDescriptors &descs,
                           const DecalComponent &component) noexcept;
/// Reads a decal. An absent field keeps its default; a malformed one, a
/// "material" that is not an asset reference, or a box decal_is_valid
/// refuses, refuses the whole component.
bool read_decal_component(const core::JsonParser &parser,
                          const core::JsonValue &value,
                          const ReflectedComponentDescriptors &descs,
                          DecalComponent *outComponent) noexcept;

// --- MeshScatterComponent (serialization_mesh_scatter.cpp) ----------------

/// Writes the scatter under kJsonKeyMeshScatterComponent: its reflected
/// settings, its mesh and material as AssetRefs under "mesh" and
/// "material" (each absent when nil), and its render layers under
/// "layers" only when they are not the default layer. The resolved ids are
/// runtime state and are never written.
bool write_mesh_scatter_component(
    core::JsonWriter &writer, const ReflectedComponentDescriptors &descs,
    const MeshScatterComponent &component) noexcept;
/// Reads a scatter. An absent field keeps its default; a malformed one, a
/// reference that is not an asset reference, or settings
/// mesh_scatter_is_valid refuses, refuses the whole component.
bool read_mesh_scatter_component(const core::JsonParser &parser,
                                 const core::JsonValue &value,
                                 const ReflectedComponentDescriptors &descs,
                                 MeshScatterComponent *outComponent) noexcept;

// --- CameraComponent (serialization_camera.cpp) ---------------------------

/// Writes the camera under kJsonKeyCameraComponent: its reflected lens and
/// priority fields, then its Post Profile as an AssetRef under
/// "postProfile" only when it names one, so a camera without one writes
/// what the reflected writer alone wrote.
bool write_camera_component(core::JsonWriter &writer,
                            const ReflectedComponentDescriptors &descs,
                            const CameraComponent &component) noexcept;
/// Reads a camera. An absent field keeps its default; a malformed one, or
/// a "postProfile" that is not an asset reference, refuses the whole
/// component.
bool read_camera_component(const core::JsonParser &parser,
                           const core::JsonValue &value,
                           const ReflectedComponentDescriptors &descs,
                           CameraComponent *outComponent) noexcept;

// --- ParticleEmitterComponent (serialization_effects.cpp) ------------------

/// Writes the particle emitter under kJsonKeyParticleEmitterComponent: its
/// asset as an AssetRef under "system", then its reflected settings under
/// their field names.
void write_particle_emitter_component(
    core::JsonWriter &writer, const ParticleEmitterComponent &component) noexcept;
/// Reads a particle emitter. An absent field keeps its default; a
/// malformed one refuses the whole component.
bool read_particle_emitter_component(
    const core::JsonParser &parser, const core::JsonValue &value,
    const ReflectedComponentDescriptors &descs,
    ParticleEmitterComponent *outComponent) noexcept;

// --- Asset reference arrays and MaterialSlotsComponent
// (serialization_asset_refs.cpp) ---------------------------------------------

/// Writes `count` references under `key` as an array of their text forms,
/// a nil one as the empty string, so each keeps its index.
void write_asset_ref_array(core::JsonWriter &writer, const char *key,
                           const core::AssetRef *refs,
                           std::size_t count) noexcept;
/// Reads such an array into `refs`, leaving an empty entry and every slot
/// past the array's end nil. False, with `refs` partly read, for a value
/// that is not an array, one longer than `capacity`, or an entry that is
/// neither empty nor a reference.
bool read_asset_ref_array(const core::JsonParser &parser,
                          const core::JsonValue &value, core::AssetRef *refs,
                          std::size_t capacity) noexcept;

/// Writes the material slots under kJsonKeyMaterialSlotsComponent: every
/// slot's reference, in slot order, under "materials".
void write_material_slots_component(
    core::JsonWriter &writer, const MaterialSlotsComponent &component) noexcept;
/// Reads material slots. An absent array leaves every slot nil; a
/// malformed one refuses the whole component.
bool read_material_slots_component(
    const core::JsonParser &parser, const core::JsonValue &value,
    MaterialSlotsComponent *outComponent) noexcept;

// --- AnimationComponent ----------------------------------------------------

/// Writes the animation component under `key`, carrying every authored
/// field. A component whose `playing`/`playbackSpeed` still
/// hold their defaults writes the bare controller-path string the format
/// has always used, so files that author no non-default value stay
/// byte-identical; only a component that the string shape cannot represent
/// widens to an object. An empty controller path writes nothing, matching
/// the pre-registry writer. Runtime state (slots, current/previous state,
/// blend timers, parameters) is never serialized.
void write_animation_component(core::JsonWriter &writer, const char *key,
                               const AnimationComponent &component) noexcept;
/// Reads an animation component from either shape: a bare string is the
/// legacy/default form and supplies the controller path with defaults for
/// the remaining authored fields; an object reads `controllerPath` plus the
/// optional `playing` and `playbackSpeed`. Strict: a present-but-malformed
/// field fails the read (absent fields keep component defaults). The
/// controller path is required by both shapes; `requireNonEmptyPath`
/// additionally rejects an empty one, which the prefab format has always
/// done.
bool read_animation_component(const core::JsonParser &parser,
                              const core::JsonValue &value,
                              bool requireNonEmptyPath,
                              AnimationComponent *outComponent) noexcept;

} // namespace engine::runtime
