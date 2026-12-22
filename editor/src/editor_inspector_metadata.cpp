// Implements the editor Inspector's semantic field/component metadata
// tables and the pure Euler/layer-name helpers declared in
// editor_inspector_metadata.h.

#include "editor_facet_combos.h"
#include "editor_inspector_metadata.h"

#include <cstdio>
#include <cstring>

#include "engine/runtime/collision_layers.h"

namespace engine::editor {

namespace {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kRadToDeg = 180.0F / kPi;
constexpr float kDegToRad = kPi / 180.0F;

// Enum label tables for the two current Enum-widget fields; only the
// analytically authorable Collider shapes are offered (a convex hull needs
// primitive-spawn provenance and heightfields are not editor-authorable at
// all, so switching a live collider into either would create a payload-
// less shape) -- matches the pre-existing custom combo's authorable count.
constexpr const char *kColliderShapeLabels[] = {"Box", "Sphere", "Capsule"};
constexpr const char *kLightTypeLabels[] = {"Directional", "Point"};
/// audio::AudioBus's values in order: what an AudioSource's bus field holds.
constexpr const char *kAudioBusLabels[] = {"Master", "Music", "SFX"};
/// FogComponent::distanceMode's values in order.
constexpr const char *kFogDistanceModeLabels[] = {
    "None", "Linear", "Exponential", "Exponential Squared"};
constexpr const char *kCameraProjectionLabels[] = {"Perspective",
                                                    "Orthographic"};
// Indexed by math::BodyType.
constexpr const char *kBodyTypeLabels[] = {"Dynamic", "Kinematic", "Static"};

// One row per annotated field. Fields with no row here still draw through
// the generic Auto path -- omission never hides a field.
constexpr FieldMetadata kFieldMetadataTable[] = {
    {"engine::runtime::Collider", "shape", "Shape", "Shape",
     "Box, Sphere and Capsule are analytic shapes; Mesh collides with the "
     "triangles of a mesh asset and is static geometry only. Convex hull "
     "and heightfield shapes are set by primitive spawn/import, not this "
     "combo.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Enum, false, false,
     kColliderShapeLabels, 3U, true},
    {"engine::runtime::LightComponent", "type", "Type", "Light", nullptr, 0.0F,
     0.0F, 0.0F, InspectorWidget::Enum, false, false, kLightTypeLabels, 2U,
     true},
    {"engine::runtime::Transform", "position", "Position", "Transform",
     "World-relative position of the object's local origin.", 0.05F, 0.0F, 0.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::Transform", "rotation", "Rotation", "Transform",
     "Orientation as pitch, yaw and roll. Stored internally as a "
     "normalized quaternion; the three angles are a display projection "
     "recomputed each frame, never the source of truth.",
     1.0F, 0.0F, 0.0F, InspectorWidget::EulerDegrees, false, false},
    {"engine::runtime::Transform", "scale", "Scale", "Transform",
     "Non-uniform local scale multiplier.", 0.02F, 0.0F, 0.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::Transform", "parentId", "Parent Id", "Transform",
     "Internal persistent id of the parent transform; use Reparent in the "
     "Hierarchy panel instead of editing this directly.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, true},

    {"engine::runtime::RigidBody", "bodyType", "Body Type", "Physics",
     "Dynamic: moved by gravity, forces and collisions. Kinematic: moved "
     "only by its velocity or a script, pushing and carrying what it "
     "touches without being pushed back (a moving platform, a door). "
     "Static: never moves.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Enum, false, false, kBodyTypeLabels,
     3U},
    {"engine::runtime::RigidBody", "inverseMass", "Inverse Mass", "Physics",
     "1 / mass, used while the body is Dynamic. 0 on a Dynamic "
     "body means infinite mass; prefer Body Type Kinematic or Static.",
     0.01F, 0.0F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::RigidBody", "gravityScale", "Gravity Scale", "Physics",
     "How much of the world's gravity the body feels: 1 the full pull, 0 "
     "none (a driven platform, a held rock).",
     0.01F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::RigidBody", "inverseInertia", "Inverse Inertia",
     "Physics",
     "1 / rotational inertia about each body axis. 0 locks that axis. "
     "Editing it marks the tensor authored; otherwise it is derived from "
     "the colliders the body owns.",
     0.01F, 0.0F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::RigidBody", "inertiaAuthored", "Authored Inertia",
     "Physics",
     "On: the inverse inertia above is content and kept as typed. Off: "
     "the engine derives it from the body's colliders and rewrites it when "
     "they change.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::RigidBody", "velocity", "Velocity", "Physics",
     "Linear velocity.", 0.05F, 0.0F, 0.0F, InspectorWidget::Drag, true, false},
    {"engine::runtime::RigidBody", "acceleration", "Acceleration", "Physics",
     "Accumulated linear acceleration for the current step.", 0.05F, 0.0F, 0.0F,
     InspectorWidget::Drag, true, false},
    {"engine::runtime::RigidBody", "angularVelocity", "Angular Velocity",
     "Physics", "Angular velocity.", 0.05F, 0.0F, 0.0F, InspectorWidget::Drag,
     true, false},
    {"engine::runtime::RigidBody", "sleeping", "Sleeping", "Physics",
     "Simulation runtime state, not authored data.", 0.0F, 0.0F, 0.0F,
     InspectorWidget::Auto, true, false},

    {"engine::runtime::Collider", "restitution", "Bounciness",
     "Physics Material",
     "Fraction of impact speed returned on collision "
     "(0 = no bounce, 1 = perfectly elastic).",
     0.0F, 0.0F, 1.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::Collider", "staticFriction", "Static Friction",
     "Physics Material",
     "Friction coefficient resisting the start of "
     "relative sliding.",
     0.0F, 0.0F, 2.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::Collider", "dynamicFriction", "Dynamic Friction",
     "Physics Material",
     "Friction coefficient resisting ongoing relative "
     "sliding.",
     0.0F, 0.0F, 2.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::Collider", "density", "Density", "Physics Material",
     "Mass per unit volume, used to derive body mass from this shape.", 0.05F,
     0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::Collider", "collisionLayer", "Collision Layer",
     "Collision", "Layers this collider belongs to.", 0.0F, 0.0F, 0.0F,
     InspectorWidget::LayerMask, false, false},
    {"engine::runtime::Collider", "collisionMask", "Collides With", "Collision",
     "Layers this collider is tested against.", 0.0F, 0.0F, 0.0F,
     InspectorWidget::LayerMask, false, false},
    {"engine::runtime::Collider", "isTrigger", "Is Trigger", "Collision",
     "Reports when other colliders enter and leave it instead of blocking "
     "them (Lua engine.on_trigger_handler). Raycasts and other queries pass "
     "through it.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::Collider", "localPosition", "Local Position", "Shape",
     nullptr, 0.02F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::Collider", "halfExtents", "Half Extents", "Shape",
     "Meaning depends on Shape: box half-size, sphere/capsule radius in x, "
     "or hull bounds.",
     0.02F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},

    {"engine::runtime::FogComponent", "distanceMode", "Distance Fog",
     "Distance", "How the fog thickens with distance from the camera.", 0.0F,
     0.0F, 0.0F, InspectorWidget::Enum, false, false, kFogDistanceModeLabels,
     4U},
    {"engine::runtime::FogComponent", "distanceStart", "Start", "Distance",
     "Where linear fog begins, in metres from the camera.", 0.5F, 0.0F,
     10000.0F, InspectorWidget::Drag, false, false, nullptr, 0U, false,
     "distanceMode", 1U},
    {"engine::runtime::FogComponent", "distanceEnd", "End", "Distance",
     "Where linear fog hides everything, in metres from the camera.", 0.5F,
     0.0F, 10000.0F, InspectorWidget::Drag, false, false, nullptr, 0U, false,
     "distanceMode", 1U},
    {"engine::runtime::FogComponent", "distanceDensity", "Density", "Distance",
     "How fast exponential fog thickens with distance.", 0.001F, 0.0F, 1.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::FogComponent", "color", "Color", "Distance",
     "The fog's colour, linear RGB; height fog takes it too.", 0.0F, 0.0F, 0.0F,
     InspectorWidget::Color, false, false},
    {"engine::runtime::FogComponent", "heightFog", "Height Fog", "Height",
     "Fog lying low over the ground, thinning upward.", 0.0F, 0.0F, 0.0F,
     InspectorWidget::Auto, false, false},
    {"engine::runtime::FogComponent", "heightBase", "Base Height", "Height",
     "The world height in metres where the height fog is densest.", 0.1F,
     -10000.0F, 10000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::FogComponent", "heightDensity", "Density", "Height",
     "The height fog's density at its base height.", 0.001F, 0.0F, 1.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::FogComponent", "heightFalloff", "Falloff", "Height",
     "How fast the height fog thins above its base.", 0.001F, 0.0F, 10.0F,
     InspectorWidget::Drag, false, false},

    {"engine::runtime::MeshScatterComponent", "count", "Count", "Scatter",
     "How many instances to scatter, up to 1,048,576.", 0.0F, 0.0F, 1048576.0F,
     InspectorWidget::Auto, false, false},
    {"engine::runtime::MeshScatterComponent", "size", "Size", "Scatter",
     "The box's width, height and length in metres along the object's X, Y "
     "and Z, before its scale; a zero side scatters in a plane.",
     0.05F, 0.0F, 100000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::MeshScatterComponent", "seed", "Seed", "Scatter",
     "Picks the arrangement: the same seed places every instance the same "
     "way on every machine.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::MeshScatterComponent", "minScale", "Min Scale",
     "Scatter", "The smallest uniform scale an instance takes.", 0.01F, 0.001F,
     1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::MeshScatterComponent", "maxScale", "Max Scale",
     "Scatter", "The largest uniform scale an instance takes.", 0.01F, 0.001F,
     1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::MeshScatterComponent", "randomYaw", "Random Turn",
     "Scatter",
     "Turns each instance a random amount about the object's Y "
     "axis.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::MeshScatterComponent", "castShadows", "Cast Shadows",
     "Scatter", nullptr, 0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::MeshScatterComponent", "receiveShadows",
     "Receive Shadows", "Scatter", nullptr, 0.0F, 0.0F, 0.0F,
     InspectorWidget::Auto, false, false},
    {"engine::runtime::DecalComponent", "size", "Size", "Decal",
     "The box's width, depth and length in metres along the object's X, Y "
     "and Z, before its scale; it projects down Y.",
     0.02F, 0.001F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::DecalComponent", "sortOrder", "Sort Order", "Decal",
     "Where decals overlap, a higher order draws over a lower.", 0.0F, 0.0F,
     0.0F, InspectorWidget::Auto, false, false},

    {"engine::runtime::PointLightComponent", "color", "Color", "Light", nullptr,
     0.0F, 0.0F, 0.0F, InspectorWidget::Color, false, false},
    {"engine::runtime::PointLightComponent", "radius", "Range", "Light",
     "Distance at which the light's contribution reaches zero.", 0.05F, 0.0F,
     0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::PointLightComponent", "castShadow", "Cast Shadow",
     "Light",
     "Renders a cubemap shadow for this light; the four nearest casters "
     "shadow each frame.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},

    {"engine::runtime::SpotLightComponent", "color", "Color", "Light", nullptr,
     0.0F, 0.0F, 0.0F, InspectorWidget::Color, false, false},
    {"engine::runtime::SpotLightComponent", "radius", "Range", "Light",
     "Distance at which the light's contribution reaches zero.", 0.05F, 0.0F,
     0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::SpotLightComponent", "innerConeAngle", "Inner Cone",
     "Light", "Full-intensity cone half-angle.", 1.0F, 0.0F, 90.0F,
     InspectorWidget::AngleDegrees, false, false},
    {"engine::runtime::SpotLightComponent", "outerConeAngle", "Outer Cone",
     "Light", "Falloff cone half-angle; must be >= Inner Cone.", 1.0F, 0.0F,
     90.0F, InspectorWidget::AngleDegrees, false, false},
    {"engine::runtime::SpotLightComponent", "castShadow", "Cast Shadow",
     "Light",
     "Renders a shadow map for this light; the four nearest casters shadow "
     "each frame.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},

    {"engine::runtime::LightComponent", "color", "Color", "Light", nullptr,
     0.0F, 0.0F, 0.0F, InspectorWidget::Color, false, false},

    {"engine::runtime::ReflectionProbeComponent", "boxExtents", "Box Extents",
     "Probe",
     "Half size of the box around the probe, along the world axes. A view "
     "whose camera is inside it is lit by this probe instead of the sky; "
     "where boxes overlap, the smaller one wins.",
     0.05F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::ReflectionProbeComponent", "radius", "Capture Distance",
     "Probe",
     "How far the probe sees. Geometry beyond it is not captured, and the "
     "sky shows through there instead.",
     0.05F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::ReflectionProbeComponent", "intensity", "Intensity",
     "Probe", "Scales the diffuse and specular light the probe gives.", 0.01F,
     0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::ReflectionProbeComponent", "boxProjection",
     "Box Projection", "Probe",
     "Reflects against the box's walls rather than at infinity, for a probe "
     "that fills a room.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::ReflectionProbeComponent", "prefilteredResolution",
     "Resolution", "Bake",
     "Cubemap face size of the capture and of its specular prefilter "
     "chain.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, false},
    {"engine::runtime::ReflectionProbeComponent", "irradianceResolution",
     "Irradiance Resolution", "Bake",
     "Cubemap face size for the diffuse "
     "irradiance map.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, false},
    {"engine::runtime::ReflectionProbeComponent", "mipLevels", "Mip Levels",
     "Bake", nullptr, 0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, false},

    {"engine::runtime::SceneCaptureComponent", "fovRadians", "Field of View",
     "Capture", nullptr, 1.0F, 1.0F, 179.0F, InspectorWidget::AngleDegrees,
     false, false},
    {"engine::runtime::SceneCaptureComponent", "nearPlane", "Near Plane",
     "Capture", nullptr, 0.01F, 0.001F, 0.0F, InspectorWidget::Drag, false,
     false},
    {"engine::runtime::SceneCaptureComponent", "farPlane", "Far Plane",
     "Capture", nullptr, 0.5F, 0.001F, 0.0F, InspectorWidget::Drag, false,
     false},

    {"engine::runtime::CameraComponent", "projection", "Projection", "Camera",
     "Perspective renders with field-of-view depth; Orthographic "
     "renders parallel-projected using Ortho Size as the half-height "
     "(the sky keeps perspective directional sampling).",
     0.0F, 0.0F, 0.0F, InspectorWidget::Enum, false, false,
     kCameraProjectionLabels, 2U},
    {"engine::runtime::CameraComponent", "fovRadians", "Field of View",
     "Camera", nullptr, 1.0F, 1.0F, 179.0F, InspectorWidget::AngleDegrees,
     false, false, nullptr, 0U, false, "projection", 0U},
    {"engine::runtime::CameraComponent", "orthographicSize",
     "Orthographic Size", "Camera",
     "Half-height of the orthographic view volume, in world units.", 0.1F,
     0.01F, 0.0F, InspectorWidget::Drag, false, false, nullptr, 0U, false,
     "projection", 1U},
    {"engine::runtime::CharacterControllerComponent", "slopeLimit",
     "Slope Limit", "Character",
     "The steepest slope walked on; a steeper one is a wall.", 0.5F, 0.0F,
     89.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CharacterControllerComponent", "stepOffset",
     "Step Offset", "Character", "The highest step climbed without jumping.",
     0.01F, 0.0F, 10.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CharacterControllerComponent", "skinWidth", "Skin Width",
     "Character", "The gap kept between the capsule and what it touches.",
     0.001F, 0.001F, 1.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::AudioSourceComponent", "bus", "Bus", "Audio",
     "The mixer bus it plays into, whose volume applies to it.", 0.0F, 0.0F,
     0.0F, InspectorWidget::Enum, false, false, kAudioBusLabels, 3U},
    {"engine::runtime::AudioSourceComponent", "volume", "Volume", "Audio",
     "Gain on the sound, before the bus volume.", 0.01F, 0.0F, 4.0F,
     InspectorWidget::Slider, false, false},
    {"engine::runtime::AudioSourceComponent", "pitch", "Pitch", "Audio",
     "Playback rate: 2 plays an octave up and twice as fast.", 0.01F, 0.1F,
     4.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::AudioSourceComponent", "minDistance", "Min Distance",
     "Audio",
     "Within this distance of the listener a spatial source plays at full "
     "volume.",
     0.1F, 0.01F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::AudioSourceComponent", "rolloff", "Rolloff", "Audio",
     "How fast a spatial source quiets past Min Distance; 1 is the physical "
     "inverse law, 0 never quiets.",
     0.01F, 0.0F, 10.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::AudioSourceComponent", "enabled", "Enabled", "Audio",
     "A disabled source is silent and starts nothing."},
    {"engine::runtime::AudioSourceComponent", "playOnStart", "Play On Start",
     "Audio", "Starts the sound when play starts."},
    {"engine::runtime::AudioSourceComponent", "loop", "Loop", "Audio",
     "Plays the sound over and over until stopped."},
    {"engine::runtime::AudioSourceComponent", "spatial", "Spatial", "Audio",
     "Plays from this object's position, quieter with distance; off plays "
     "it flat, as music and interface sounds are."},
    {"engine::runtime::ParticleEmitterComponent", "enabled", "Enabled",
     "Emission", "A disabled emitter shows and emits nothing."},
    {"engine::runtime::ParticleEmitterComponent", "playOnStart",
     "Play On Start", "Emission", "Starts emitting when play starts."},
    {"engine::runtime::ParticleEmitterComponent", "worldSpace", "World Space",
     "Emission",
     "Particles stay where they were spawned as this object moves; off "
     "carries them along with it."},
    {"engine::runtime::ParticleEmitterComponent", "seed", "Seed", "Emission",
     "The random stream's seed; 0 derives one from this object, so two "
     "emitters of one Particle System differ.",
     1.0F, 0.0F, 0.0F, InspectorWidget::Drag, true, false},
    {"engine::runtime::NavAgentComponent", "speed", "Speed", "Agent",
     "The top speed it walks at.", 0.05F, 0.01F, 100.0F, InspectorWidget::Drag,
     false, false},
    {"engine::runtime::NavAgentComponent", "acceleration", "Acceleration",
     "Agent", "How fast it speeds up and brakes.", 0.1F, 0.01F, 1000.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::NavAgentComponent", "angularSpeed", "Angular Speed",
     "Agent",
     "How fast it turns to face where it walks; 0 leaves it facing "
     "as it is.",
     1.0F, 0.0F, 3600.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::NavAgentComponent", "stoppingDistance",
     "Stopping Distance", "Agent",
     "How close to the destination counts as arrived.", 0.01F, 0.0F, 10.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::NavAgentComponent", "baseOffset", "Base Offset", "Agent",
     "The height of this object's origin above the ground it walks: half "
     "the capsule's height when the origin is the capsule's centre.",
     0.01F, -10.0F, 10.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "nearPlane", "Near Plane", "Camera",
     nullptr, 0.01F, 0.001F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "farPlane", "Far Plane", "Camera",
     nullptr, 0.5F, 0.001F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "priority", "Priority", "Camera",
     "Highest active priority wins CameraManager's selection; ties resolve "
     "by authoring order.",
     0.1F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "blendSpeed", "Blend Speed", "Camera",
     "How fast CameraManager blends toward this camera once it "
     "becomes active.",
     0.1F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
};

constexpr ComponentMetadata kComponentMetadataTable[] = {
    {"engine::runtime::Transform", "Transform", "Core",
     "Position, rotation, and scale. Every scene object owns one."},
    {"engine::runtime::NameComponent", "Name", "Core",
     "Display name. Every scene object owns one."},
    {"engine::runtime::ScriptPropertiesComponent", "Script Properties",
     "Gameplay",
     "This entity's values for its script's properties, where they differ "
     "from the script's defaults.",
     "they are set in the Script section's property fields"},
    {"engine::runtime::TagSetComponent", "Tags", "Core",
     "Gameplay tags scripts find entities by "
     "(engine.find_entities_by_tag), up to 8 per entity.",
     "tags are added in the Tags row under the name"},
    {"engine::runtime::RigidBody", "Rigid Body", "Physics",
     "Makes the object simulate under physics (gravity, forces, impacts)."},
    {"engine::runtime::Collider", "Collider", "Physics",
     "Defines the object's collision shape and physical material."},
    {"engine::runtime::MeshComponent", "Mesh", "Rendering",
     "Renders a mesh asset with a material."},
    {"engine::runtime::LightComponent", "Light", "Rendering",
     "Directional or point light, chosen by Type; a directional Light is "
     "the scene's sun. Point Light and Spot Light add falloff control."},
    {"engine::runtime::PointLightComponent", "Point Light", "Rendering",
     "Omnidirectional light with a falloff range."},
    {"engine::runtime::SpotLightComponent", "Spot Light", "Rendering",
     "Cone-shaped light with inner/outer falloff angles."},
    {"engine::runtime::ReflectionProbeComponent", "Reflection Probe",
     "Rendering",
     "Captures the scene around it into a cubemap that lights and reflects "
     "on everything a camera inside its box sees; the smallest box around "
     "the camera wins, and a Sky Light lights the views outside every box. "
     "Bake captures it again."},
    {"engine::runtime::SkyLightComponent", "Sky Light", "Rendering",
     "Lights the whole scene from an environment map (.hdr): image-based "
     "specular and diffuse light under any sky."},
    {"engine::runtime::PostVolumeComponent", "Post Volume", "Rendering",
     "Finishes the image with its Post Profile while the camera stands in "
     "its box, blending in over Blend Distance outside it; higher Priority "
     "applies over lower, and Global covers the whole scene."},
    {"engine::runtime::FogComponent", "Fog", "Rendering",
     "The scene's fog: distance fog that thickens away from the camera and "
     "height fog lying low over the ground. The first Fog in the scene "
     "fogs it; a scene without one has none."},
    {"engine::runtime::MeshScatterComponent", "Mesh Scatter", "Rendering",
     "Scatters copies of a mesh through a box around the object, each at "
     "a random place, turn and size its Seed decides; a larger Count keeps "
     "the instances a smaller one placed."},
    {"engine::runtime::DecalComponent", "Decal", "Rendering",
     "Projects its material's colour onto the surfaces inside its box, "
     "down the object's -Y axis; Render Layers limit which surfaces it "
     "covers, and a higher Sort Order draws over a lower."},
    {"engine::runtime::SceneCaptureComponent", "Scene Capture", "Rendering",
     "Renders the scene from this object's transform into a texture."},
    {"engine::runtime::FoliagePatchComponent", "Foliage Patch", "Rendering",
     "Instanced foliage placement with wind and LODs."},
    {"engine::runtime::MaterialSlotsComponent", "Material Slots", "Rendering",
     "The materials of the Mesh's sections past the first, one per slot; "
     "an empty slot draws with the Mesh's own material."},
    {"engine::runtime::NavMeshSurfaceComponent", "Nav Mesh Surface",
     "Navigation",
     "Where agents can walk: Bake samples the static colliders inside its "
     "box for an agent of its size and saves the mesh to a .navmesh file, "
     "which the scene loads."},
    {"engine::runtime::AudioSourceComponent", "Audio Source", "Audio",
     "Plays a sound from this object: once or looping, at its position or "
     "flat, starting when play starts."},
    {"engine::runtime::ParticleEmitterComponent", "Particle Emitter", "Effects",
     "Emits the particles of a Particle System asset from this object "
     "during play: sparks, smoke, magic, weather."},
    {"engine::runtime::NavAgentComponent", "Nav Agent", "Navigation",
     "Walks the scene's navigation meshes to a destination a script sets "
     "(engine.set_nav_destination), through this object's Character "
     "Controller when it has one."},
    {"engine::runtime::CharacterControllerComponent", "Character Controller",
     "Physics",
     "Moves this object's Capsule Collider from a script "
     "(engine.move_character), sliding along walls, climbing steps and "
     "keeping off steep slopes."},
    {"engine::runtime::SpringArmComponent", "Spring Arm", "Gameplay",
     "Camera boom that resolves collisions between its owner and a target "
     "length."},
    {"engine::runtime::ScriptComponent", "Script", "Gameplay",
     "Attaches a Lua behaviour script to this object."},
    {"engine::runtime::AnimationComponent", "Animation", "Gameplay",
     "Drives a skeletal animation controller state machine."},
    {"engine::runtime::CameraComponent", "Camera", "Gameplay",
     "Authored camera: pose follows this object's transform and publishes "
     "into the CameraManager priority/blend stack when active."},
};

} // namespace

const FieldMetadata *find_field_metadata(const char *typeName,
                                         const char *fieldName) noexcept {
  if ((typeName == nullptr) || (fieldName == nullptr)) {
    return nullptr;
  }
  for (const FieldMetadata &row : kFieldMetadataTable) {
    if ((std::strcmp(row.typeName, typeName) == 0) &&
        (std::strcmp(row.fieldName, fieldName) == 0)) {
      return &row;
    }
  }
  return nullptr;
}

const FieldMetadata *field_metadata_rows(std::size_t *outCount) noexcept {
  if (outCount != nullptr) {
    *outCount = sizeof(kFieldMetadataTable) / sizeof(kFieldMetadataTable[0]);
  }
  return kFieldMetadataTable;
}

const ComponentMetadata *find_component_metadata(const char *typeName) noexcept {
  if (typeName == nullptr) {
    return nullptr;
  }
  for (const ComponentMetadata &row : kComponentMetadataTable) {
    if (std::strcmp(row.typeName, typeName) == 0) {
      return &row;
    }
  }
  return nullptr;
}

const ComponentMetadata *
component_metadata_rows(std::size_t *outCount) noexcept {
  if (outCount != nullptr) {
    *outCount =
        sizeof(kComponentMetadataTable) / sizeof(kComponentMetadataTable[0]);
  }
  return kComponentMetadataTable;
}

math::Vec3 euler_degrees_from_quat(const math::Quat &rotation) noexcept {
  float pitch = 0.0F;
  float yaw = 0.0F;
  float roll = 0.0F;
  static_cast<void>(math::to_euler(rotation, &pitch, &yaw, &roll));
  return math::Vec3(pitch * kRadToDeg, yaw * kRadToDeg, roll * kRadToDeg);
}

math::Quat quat_from_euler_degrees(const math::Vec3 &degrees) noexcept {
  return math::from_euler(degrees.x * kDegToRad, degrees.y * kDegToRad,
                          degrees.z * kDegToRad);
}

const char *inspector_layer_name(std::uint32_t index,
                                 LayerNameSet set) noexcept {
  // The project's name for the bit, else a fixed literal (no lazy static
  // init, no per-call formatting).
  static constexpr const char *kNames[kInspectorLayerCount] = {
      "Layer 0",  "Layer 1",  "Layer 2",  "Layer 3",  "Layer 4",  "Layer 5",
      "Layer 6",  "Layer 7",  "Layer 8",  "Layer 9",  "Layer 10", "Layer 11",
      "Layer 12", "Layer 13", "Layer 14", "Layer 15", "Layer 16", "Layer 17",
      "Layer 18", "Layer 19", "Layer 20", "Layer 21", "Layer 22", "Layer 23",
      "Layer 24", "Layer 25", "Layer 26", "Layer 27", "Layer 28", "Layer 29",
      "Layer 30", "Layer 31",
  };
  if (index >= kInspectorLayerCount) {
    return nullptr;
  }
  const char *name = (set == LayerNameSet::Render)
                         ? runtime::project_render_layers().names[index]
                         : runtime::project_collision_layers().names[index];
  return (name[0] != '\0') ? name : kNames[index];
}

void layer_mask_summary(std::uint32_t mask, char *out, std::size_t capacity,
                        LayerNameSet set) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return;
  }
  if ((mask == 0U) || (mask == 0xFFFFFFFFU)) {
    std::snprintf(out, capacity, "%s", (mask == 0U) ? "Nothing" : "Everything");
    return;
  }
  // Room for ", +NN" is kept back so the count of what did not fit always
  // shows.
  constexpr std::size_t kSuffixRoom = 6U;
  out[0] = '\0';
  std::size_t length = 0U;
  std::uint32_t omitted = 0U;
  for (std::uint32_t bit = 0U; bit < kInspectorLayerCount; ++bit) {
    if ((mask & (1U << bit)) == 0U) {
      continue;
    }
    const char *name = inspector_layer_name(bit, set);
    const std::size_t needed = std::strlen(name) + ((length > 0U) ? 2U : 0U);
    if ((omitted > 0U) || (length + needed + kSuffixRoom >= capacity)) {
      ++omitted;
      continue;
    }
    std::snprintf(out + length, capacity - length, "%s%s",
                  (length > 0U) ? ", " : "", name);
    length += needed;
  }
  if (omitted > 0U) {
    std::snprintf(out + length, capacity - length, "%s+%u",
                  (length > 0U) ? ", " : "", omitted);
  }
}

} // namespace engine::editor
