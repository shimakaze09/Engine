// Implements the editor Inspector's semantic field/component metadata
// tables and the pure Euler/layer-name helpers declared in
// editor_inspector_metadata.h.

#include "editor_inspector_metadata.h"

#include <cstdio>
#include <cstring>

#include "engine/runtime/collision_layers.h"

namespace engine::editor {

namespace {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kRadToDeg = 180.0F / kPi;
constexpr float kDegToRad = kPi / 180.0F;

// The names of each Enum-widget field's values, by value. Only the
// analytically authorable Collider shapes are offered: a convex hull needs
// primitive-spawn provenance and heightfields are not editor-authorable at
// all, so switching a live collider into either would create a payload-
// less shape.
constexpr const char *kColliderShapeLabels[] = {"Box", "Sphere", "Capsule"};
constexpr const char *kLightTypeLabels[] = {"Directional", "Point"};
/// audio::AudioBus's values in order: what an AudioSource's bus field holds.
constexpr const char *kAudioBusLabels[] = {"Master", "Music", "SFX"};
/// FogComponent::distanceMode's values in order.
constexpr const char *kFogDistanceModeLabels[] = {
    "None", "Linear", "Exponential", "Exponential Squared"};
constexpr std::uint32_t kLinearFog = 1U << 1U;
constexpr std::uint32_t kExponentialFog = (1U << 2U) | (1U << 3U);
constexpr const char *kCameraProjectionLabels[] = {"Perspective",
                                                    "Orthographic"};
constexpr std::uint32_t kPerspective = 1U << 0U;
constexpr std::uint32_t kOrthographic = 1U << 1U;
// Indexed by math::BodyType.
constexpr const char *kBodyTypeLabels[] = {"Dynamic", "Kinematic", "Static"};

// One row per annotated field. Fields with no row here still draw through
// the generic Auto path -- omission never hides a field.
constexpr FieldMetadata kFieldMetadataTable[] = {
    {"engine::runtime::Collider", "shape", "Shape", "Shape",
     "The shape other objects collide with; it need not match the mesh. Mesh "
     "uses a mesh's own triangles, for things that never move.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Enum, false, false,
     kColliderShapeLabels, 3U, true},
    {"engine::runtime::LightComponent", "type", "Type", "Light",
     "Directional lights the whole scene from one side, as the sun does. "
     "Point shines every way from where the object is.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Enum, false, false, kLightTypeLabels,
     2U, true},
    {"engine::runtime::Transform", "position", "Position", "Transform",
     "Where the object is, in meters: from its parent, or in the world when "
     "it has none.",
     0.05F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::Transform", "rotation", "Rotation", "Transform",
     "How the object is turned, in degrees about its X, Y and Z axes "
     "(pitch, yaw and roll).",
     1.0F, 0.0F, 0.0F, InspectorWidget::EulerDegrees, false, false},
    {"engine::runtime::Transform", "scale", "Scale", "Transform",
     "The object's size along each of its own axes; 1 is the size it was "
     "made at.",
     0.02F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::Transform", "parentId", "Parent Id", "Transform",
     "The persistent id of the object's parent. To change the parent, drag "
     "the object onto another in the Entities panel.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, true},

    {"engine::runtime::RigidBody", "bodyType", "Body Type", "Physics",
     "Dynamic: moved by gravity, forces and collisions. Kinematic: moved "
     "only by its velocity or a script, pushing and carrying what it "
     "touches without being pushed back (a moving platform, a door). "
     "Static: never moves.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Enum, false, false, kBodyTypeLabels,
     3U},
    {"engine::runtime::RigidBody", "inverseMass", "Inverse Mass", "Physics",
     "One divided by the mass, so a heavier body has a smaller value. Only a "
     "Dynamic body uses it; at 0 no force moves it, which Kinematic and "
     "Static say better.",
     0.01F, 0.0F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::RigidBody", "gravityScale", "Gravity Scale", "Physics",
     "How much of the world's gravity the body feels: 1 the full pull, 0 "
     "none (a driven platform, a held rock).",
     0.01F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::RigidBody", "inverseInertia", "Inverse Inertia",
     "Physics",
     "How easily the body turns about each of its own axes: a smaller value "
     "resists more, and 0 stops it turning about that axis. Editing it turns "
     "Authored Inertia on.",
     0.01F, 0.0F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::RigidBody", "inertiaAuthored", "Authored Inertia",
     "Physics",
     "On keeps the Inverse Inertia as typed. Off works it out from the "
     "body's colliders, again whenever they change.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::RigidBody", "velocity", "Velocity", "Physics",
     "How fast the body moves along each of the world's axes, in meters per "
     "second.",
     0.05F, 0.0F, 0.0F, InspectorWidget::Drag, true, false},
    {"engine::runtime::RigidBody", "acceleration", "Acceleration", "Physics",
     "How much its velocity changes each second besides what gravity and "
     "contacts do.",
     0.05F, 0.0F, 0.0F, InspectorWidget::Drag, true, false},
    {"engine::runtime::RigidBody", "angularVelocity", "Angular Velocity",
     "Physics",
     "How fast the body turns about each of the world's axes, in radians per "
     "second.",
     0.05F, 0.0F, 0.0F, InspectorWidget::Drag, true, false},
    {"engine::runtime::RigidBody", "sleeping", "Sleeping", "Physics",
     "Whether the physics has set the body aside because it came to rest; "
     "being touched wakes it.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, false},

    {"engine::runtime::Collider", "restitution", "Bounciness",
     "Physics Material",
     "How much of its speed a hit gives back: 0 never bounces, 1 bounces "
     "without losing any.",
     0.0F, 0.0F, 1.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::Collider", "staticFriction", "Static Friction",
     "Physics Material", "How strongly it holds on before it starts to slide.",
     0.0F, 0.0F, 2.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::Collider", "dynamicFriction", "Dynamic Friction",
     "Physics Material", "How strongly it is held back while it slides.", 0.0F,
     0.0F, 2.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::Collider", "density", "Density", "Physics Material",
     "How heavy this shape is for its size beside the body's other shapes, "
     "which decides how the body turns. The mass itself is the Rigid Body's.",
     0.05F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::Collider", "collisionLayer", "Collision Layer",
     "Collision",
     "The layers this collider is on. Project Settings name them and say "
     "which collide.",
     0.0F, 0.0F, 0.0F, InspectorWidget::LayerMask, false, false},
    {"engine::runtime::Collider", "collisionMask", "Collides With", "Collision",
     "The layers it collides with; the other collider has to list its layer "
     "too.",
     0.0F, 0.0F, 0.0F, InspectorWidget::LayerMask, false, false},
    {"engine::runtime::Collider", "isTrigger", "Trigger", "Collision",
     "Reports when other colliders enter and leave it instead of blocking "
     "them (Lua engine.on_trigger_handler). Raycasts and other queries pass "
     "through it.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::Collider", "localPosition", "Local Position", "Shape",
     "Where the shape's center is from the entity's origin.", 0.02F, 0.0F, 0.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::Collider", "localRotation", "Local Rotation", "Shape",
     "How the shape is turned in the entity, as pitch, yaw and roll.", 1.0F,
     0.0F, 0.0F, InspectorWidget::EulerDegrees, false, false},
    {"engine::runtime::Collider", "halfExtents", "Half Extents", "Shape",
     "Half the shape's size along each axis. A Sphere takes its radius from "
     "X; a Capsule its radius from X and half the length of its straight "
     "middle from Y.",
     0.02F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},

    {"engine::runtime::FogComponent", "distanceMode", "Distance Fog",
     "Distance", "How the fog thickens with distance from the camera.", 0.0F,
     0.0F, 0.0F, InspectorWidget::Enum, false, false, kFogDistanceModeLabels,
     4U},
    {"engine::runtime::FogComponent", "distanceStart", "Start", "Distance",
     "Where the fog begins, in meters from the camera.", 0.5F, 0.0F, 10000.0F,
     InspectorWidget::Drag, false, false, nullptr, 0U, false, "distanceMode",
     kLinearFog},
    {"engine::runtime::FogComponent", "distanceEnd", "End", "Distance",
     "Where the fog hides everything, in meters from the camera.", 0.5F, 0.0F,
     10000.0F, InspectorWidget::Drag, false, false, nullptr, 0U, false,
     "distanceMode", kLinearFog},
    {"engine::runtime::FogComponent", "distanceDensity", "Density", "Distance",
     "How fast the fog thickens with distance.", 0.001F, 0.0F, 1.0F,
     InspectorWidget::Drag, false, false, nullptr, 0U, false, "distanceMode",
     kExponentialFog},
    {"engine::runtime::FogComponent", "color", "Color", "Distance",
     "What far things fade into; height fog has the same color.", 0.0F, 0.0F,
     0.0F, InspectorWidget::Color, false, false},
    {"engine::runtime::FogComponent", "heightFog", "Height Fog", "Height",
     "Fog lying low over the ground, thinning upward.", 0.0F, 0.0F, 0.0F,
     InspectorWidget::Auto, false, false},
    {"engine::runtime::FogComponent", "heightBase", "Base Height", "Height",
     "The height above the world's origin where the height fog is densest, "
     "in meters.",
     0.1F, -10000.0F, 10000.0F, InspectorWidget::Drag, false, false, nullptr,
     0U, false, "heightFog", kWhenOn},
    {"engine::runtime::FogComponent", "heightDensity", "Density", "Height",
     "The height fog's density at its base height.", 0.001F, 0.0F, 1.0F,
     InspectorWidget::Drag, false, false, nullptr, 0U, false, "heightFog",
     kWhenOn},
    {"engine::runtime::FogComponent", "heightFalloff", "Falloff", "Height",
     "How fast the height fog thins above its base.", 0.001F, 0.0F, 10.0F,
     InspectorWidget::Drag, false, false, nullptr, 0U, false, "heightFog",
     kWhenOn},

    {"engine::runtime::MeshScatterComponent", "count", "Count", "Scatter",
     "How many instances to scatter, up to 1,048,576.", 0.0F, 0.0F, 1048576.0F,
     InspectorWidget::Auto, false, false},
    {"engine::runtime::MeshScatterComponent", "size", "Size", "Scatter",
     "The box's width, height and length in meters along the object's X, Y "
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
     "Scatter", "Whether the copies throw shadows on what is behind them.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::MeshScatterComponent", "receiveShadows",
     "Receive Shadows", "Scatter",
     "Whether other things' shadows fall on the copies.", 0.0F, 0.0F, 0.0F,
     InspectorWidget::Auto, false, false},
    {"engine::runtime::DecalComponent", "size", "Size", "Decal",
     "The box's width, depth and length in meters along the object's X, Y "
     "and Z, before its scale; it projects down Y.",
     0.02F, 0.001F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::DecalComponent", "sortOrder", "Sort Order", "Decal",
     "Where decals overlap, a higher order draws over a lower.", 0.0F, 0.0F,
     0.0F, InspectorWidget::Auto, false, false},

    {"engine::runtime::PointLightComponent", "color", "Color", "Light",
     "Tints what the light falls on.", 0.0F, 0.0F, 0.0F, InspectorWidget::Color,
     false, false},
    {"engine::runtime::PointLightComponent", "intensity", "Intensity", "Light",
     "How bright the light is; 0 gives none.", 0.01F, 0.0F, 100000.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::PointLightComponent", "radius", "Range", "Light",
     "How far the light reaches, in meters; it fades to nothing there.", 0.05F,
     0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::PointLightComponent", "castShadow", "Cast Shadow",
     "Light",
     "Whether things in its light throw shadows. At most four Point Lights "
     "do at a time, the nearest to the camera first.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},

    {"engine::runtime::SpotLightComponent", "color", "Color", "Light",
     "Tints what the light falls on.", 0.0F, 0.0F, 0.0F, InspectorWidget::Color,
     false, false},
    {"engine::runtime::SpotLightComponent", "direction", "Direction", "Light",
     "Which way the light shines, in the object's own axes: turning the "
     "object turns the light.",
     0.01F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::SpotLightComponent", "intensity", "Intensity", "Light",
     "How bright the light is; 0 gives none.", 0.01F, 0.0F, 100000.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::SpotLightComponent", "radius", "Range", "Light",
     "How far the light reaches, in meters; it fades to nothing there.", 0.05F,
     0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::SpotLightComponent", "innerConeAngle", "Inner Cone",
     "Light",
     "How far from the middle of the beam the light stays at full strength, "
     "in degrees.",
     1.0F, 0.0F, 90.0F, InspectorWidget::AngleDegrees, false, false},
    {"engine::runtime::SpotLightComponent", "outerConeAngle", "Outer Cone",
     "Light",
     "How far from the middle of the beam the light ends, in degrees; never "
     "less than the Inner Cone.",
     1.0F, 0.0F, 90.0F, InspectorWidget::AngleDegrees, false, false},
    {"engine::runtime::SpotLightComponent", "castShadow", "Cast Shadow",
     "Light",
     "Whether things in its light throw shadows. At most four Spot Lights "
     "do at a time, the nearest to the camera first.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},

    {"engine::runtime::LightComponent", "color", "Color", "Light",
     "Tints what the light falls on.", 0.0F, 0.0F, 0.0F, InspectorWidget::Color,
     false, false},
    {"engine::runtime::LightComponent", "direction", "Direction", "Light",
     "Which way a directional light shines, in the object's own axes: "
     "turning the object turns the light.",
     0.01F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::LightComponent", "intensity", "Intensity", "Light",
     "How bright the light is; 0 gives none.", 0.01F, 0.0F, 100000.0F,
     InspectorWidget::Drag, false, false},

    {"engine::runtime::SpringArmComponent", "armLength", "Arm Length", "Arm",
     "How far behind the pivot the object's Camera stands, in meters, with "
     "nothing in the way.",
     0.05F, 0.0F, 10000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::SpringArmComponent", "currentLength", "Current Length",
     "Arm", "How long the arm is now, on its way to the length above.", 0.05F,
     0.0F, 0.0F, InspectorWidget::Drag, true, true},
    {"engine::runtime::SpringArmComponent", "offset", "Pivot Offset", "Arm",
     "Where the pivot is from the object's origin, in the object's own axes.",
     0.02F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::SpringArmComponent", "lagSpeed", "Lag Speed", "Arm",
     "How quickly the arm stretches back to its length: higher is quicker.",
     0.1F, 0.0F, 1000.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::SpringArmComponent", "collisionEnabled", "Collision",
     "Arm",
     "Shortens the arm when something stands between the pivot and the "
     "Camera, so the view never passes through a wall.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::SpringArmComponent", "collisionRadius",
     "Collision Radius", "Arm",
     "How much room the Camera keeps around itself, in meters.", 0.01F, 0.0F,
     100.0F, InspectorWidget::Drag, false, false, nullptr, 0U, false,
     "collisionEnabled", kWhenOn},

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
     "Probe",
     "How strong the probe's light and reflections are; 1 is as captured.",
     0.01F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::ReflectionProbeComponent", "boxProjection",
     "Box Projection", "Probe",
     "Reflects against the box's walls rather than at infinity, for a probe "
     "that fills a room.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, false, false},
    {"engine::runtime::ReflectionProbeComponent", "prefilteredResolution",
     "Resolution", "Bake",
     "How sharp the reflections are: the size of each of the capture's six "
     "faces, in pixels.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, false},
    {"engine::runtime::ReflectionProbeComponent", "irradianceResolution",
     "Irradiance Resolution", "Bake",
     "How fine the probe's soft, diffuse light is: the size of each of its "
     "six faces, in pixels.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, false},
    {"engine::runtime::ReflectionProbeComponent", "mipLevels", "Mip Levels",
     "Bake", "How many steps the reflections blur in, for rougher surfaces.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Auto, true, false},

    {"engine::runtime::SceneCaptureComponent", "enabled", "Enabled", "Capture",
     "A disabled capture renders nothing."},
    {"engine::runtime::SceneCaptureComponent", "width", "Width", "Capture",
     "The width of the texture it renders into, in pixels."},
    {"engine::runtime::SceneCaptureComponent", "height", "Height", "Capture",
     "The height of the texture it renders into, in pixels."},
    {"engine::runtime::SceneCaptureComponent", "fovRadians", "Field of View",
     "Capture", "How much it sees from top to bottom, in degrees.", 1.0F, 1.0F,
     179.0F, InspectorWidget::AngleDegrees, false, false},
    {"engine::runtime::SceneCaptureComponent", "nearPlane", "Near Plane",
     "Capture", "Nothing nearer than this is drawn, in meters.", 0.01F, 0.001F,
     0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::SceneCaptureComponent", "farPlane", "Far Plane",
     "Capture", "Nothing farther than this is drawn, in meters.", 0.5F, 0.001F,
     0.0F, InspectorWidget::Drag, false, false},

    {"engine::runtime::PostVolumeComponent", "global", "Global", "Volume",
     "Covers the whole scene instead of the box."},
    {"engine::runtime::PostVolumeComponent", "halfExtents", "Half Extents",
     "Volume", "Half the box's size along each of the object's own axes.",
     0.05F, 0.0F, 100000.0F, InspectorWidget::Drag, false, false, nullptr, 0U,
     false, "global", kWhenOff},
    {"engine::runtime::PostVolumeComponent", "blendDistance", "Blend Distance",
     "Volume",
     "How far outside the box the volume fades to nothing, in meters; 0 ends "
     "it at the box.",
     0.05F, 0.0F, 100000.0F, InspectorWidget::Drag, false, false, nullptr, 0U,
     false, "global", kWhenOff},
    {"engine::runtime::PostVolumeComponent", "priority", "Priority", "Volume",
     "Where volumes overlap, a higher one applies over a lower.", 0.1F, 0.0F,
     0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::PostVolumeComponent", "weight", "Weight", "Volume",
     "How much of the profile replaces what it applies over.", 0.0F, 0.0F, 1.0F,
     InspectorWidget::Slider, false, false},

    {"engine::runtime::CameraComponent", "active", "Active", "Camera",
     "Whether the game may show this camera."},
    {"engine::runtime::CameraComponent", "projection", "Projection", "Camera",
     "Perspective shows far things smaller. Orthographic shows everything at "
     "one size however far it is, as 2D games and plans do.",
     0.0F, 0.0F, 0.0F, InspectorWidget::Enum, false, false,
     kCameraProjectionLabels, 2U},
    {"engine::runtime::CameraComponent", "fovRadians", "Field of View",
     "Camera", "How much the camera sees from top to bottom, in degrees.", 1.0F,
     1.0F, 179.0F, InspectorWidget::AngleDegrees, false, false, nullptr, 0U,
     false, "projection", kPerspective},
    {"engine::runtime::CameraComponent", "orthographicSize",
     "Orthographic Size", "Camera",
     "Half the height of what the camera sees, in meters.", 0.1F, 0.01F, 0.0F,
     InspectorWidget::Drag, false, false, nullptr, 0U, false, "projection",
     kOrthographic},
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
     "How loud the sound is before its bus's volume; 1 is as recorded.", 0.01F,
     0.0F, 4.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::AudioSourceComponent", "pitch", "Pitch", "Audio",
     "Playback rate: 2 plays an octave up and twice as fast.", 0.01F, 0.1F,
     4.0F, InspectorWidget::Slider, false, false},
    {"engine::runtime::AudioSourceComponent", "minDistance", "Min Distance",
     "Audio",
     "Within this distance of the listener a spatial source plays at full "
     "volume.",
     0.1F, 0.01F, 1000.0F, InspectorWidget::Drag, false, false, nullptr, 0U,
     false, "spatial", kWhenOn},
    {"engine::runtime::AudioSourceComponent", "rolloff", "Rolloff", "Audio",
     "How fast a spatial source quiets past Min Distance; 1 is the physical "
     "inverse law, 0 never quiets.",
     0.01F, 0.0F, 10.0F, InspectorWidget::Drag, false, false, nullptr, 0U,
     false, "spatial", kWhenOn},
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
     "Picks the random values its particles take: the same seed repeats them. "
     "0 takes one from this object, so two emitters differ.",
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
     "the capsule's height when the origin is the capsule's center.",
     0.01F, -10.0F, 10.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "nearPlane", "Near Plane", "Camera",
     "Nothing nearer than this is drawn, in meters.", 0.01F, 0.001F, 0.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "farPlane", "Far Plane", "Camera",
     "Nothing farther than this is drawn, in meters.", 0.5F, 0.001F, 0.0F,
     InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "priority", "Priority", "Camera",
     "The game shows the active camera with the highest priority; of equal "
     "ones, the first in the scene.",
     0.1F, 0.0F, 0.0F, InspectorWidget::Drag, false, false},
    {"engine::runtime::CameraComponent", "blendSpeed", "Blend Speed", "Camera",
     "How fast the view moves over to this camera when the game starts to "
     "show it: 1 takes a second, 5 a fifth of one.",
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
     "The shape the object collides with, and how it bounces and slides."},
    {"engine::runtime::MeshComponent", "Mesh", "Rendering",
     "Renders a mesh asset with a material."},
    {"engine::runtime::LightComponent", "Light", "Rendering",
     "A directional or point light, chosen by Type; a directional one is the "
     "scene's sun. Point Light and Spot Light also say how far they reach."},
    {"engine::runtime::PointLightComponent", "Point Light", "Rendering",
     "Shines every way from the object, as far as its Range."},
    {"engine::runtime::SpotLightComponent", "Spot Light", "Rendering",
     "Shines in a cone from the object, as a torch does."},
    {"engine::runtime::ReflectionProbeComponent", "Reflection Probe",
     "Rendering",
     "Captures the scene around it into a cubemap that lights and reflects "
     "on everything a camera inside its box sees; the smallest box around "
     "the camera wins, and a Sky Light lights the views outside every box. "
     "Bake captures it again."},
    {"engine::runtime::SkyLightComponent", "Sky Light", "Rendering",
     "Lights the whole scene from an environment picture (.hdr), reflections "
     "included, under any sky."},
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
     "Projects its material onto the surfaces inside its box, down the "
     "object's Y axis, as a poster, a stain or a road mark."},
    {"engine::runtime::SceneCaptureComponent", "Scene Capture", "Rendering",
     "Renders the scene from this object's transform into a texture."},
    {"engine::runtime::FoliagePatchComponent", "Foliage Patch", "Rendering",
     "Up to 64 copies of a plant, each placed by hand, that sway in the "
     "wind."},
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
     "Holds this object's Camera at a distance behind it, as a third-person "
     "camera is, and draws it in when something stands in the way."},
    {"engine::runtime::ScriptComponent", "Script", "Gameplay",
     "Attaches a Lua behaviour script to this object."},
    {"engine::runtime::AnimationComponent", "Animation", "Gameplay",
     "Moves the object's skeleton through the states of an animation "
     "controller."},
    {"engine::runtime::CameraComponent", "Camera", "Gameplay",
     "What the game shows, seen from this object: of the active cameras, "
     "the one with the highest Priority."},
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
