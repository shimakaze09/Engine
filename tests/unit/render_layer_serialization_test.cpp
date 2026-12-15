// Pins how scenes carry render layers (#937, #637, #1492): a mesh's layers and
// Cast Shadows and a camera's culling and overlay masks round-trip exactly
// through the production scene writer and reader, and save
// byte-identically twice; a mesh and a camera left at their defaults write
// none of the four keys,
// so scenes that never set them keep their form; and a present value of the
// wrong type refuses the load and leaves the destination World unchanged.
// A reflection probe's and a scene capture's culling masks do the same,
// and so do the directional, point and spot lights' culling masks and a
// mesh's Receive Shadows.

#include "engine/core/json.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace {

using engine::runtime::CameraComponent;
using engine::runtime::MeshComponent;
using engine::runtime::World;

using SceneBuffer = std::array<char, engine::core::JsonWriter::kBufferBytes>;

std::unique_ptr<World> make_world() noexcept {
  return std::unique_ptr<World>(new (std::nothrow) World());
}

/// One entity with `mesh` and `camera`.
bool author(World &world, const MeshComponent &mesh,
            const CameraComponent &camera) noexcept {
  const engine::runtime::Entity entity = world.create_scene_object();
  return (entity != engine::runtime::kInvalidEntity) &&
         world.add_mesh_component(entity, mesh) &&
         world.add_camera_component(entity, camera);
}

bool save(const World &world, SceneBuffer *buffer, std::size_t *size) noexcept {
  return engine::runtime::save_scene(world, buffer->data(), buffer->size(),
                                     size);
}

/// The first mesh and camera `world` holds, or false when it has neither.
bool first_components(World &world, MeshComponent *mesh,
                      CameraComponent *camera) noexcept {
  bool found = false;
  world.for_each<MeshComponent>(
      [&](engine::runtime::Entity entity, const MeshComponent &component) {
        const CameraComponent *cameraComponent =
            world.get_camera_component_ptr(entity);
        if (!found && (cameraComponent != nullptr)) {
          *mesh = component;
          *camera = *cameraComponent;
          found = true;
        }
      });
  return found;
}

bool contains(const SceneBuffer &buffer, std::size_t size,
              const char *text) noexcept {
  const std::size_t length = std::strlen(text);
  for (std::size_t i = 0U; (i + length) <= size; ++i) {
    if (std::memcmp(buffer.data() + i, text, length) == 0) {
      return true;
    }
  }
  return false;
}

/// Set values come back exactly, and a second save of what loaded is
/// byte-identical to the first.
int check_round_trip() noexcept {
  std::unique_ptr<World> source = make_world();
  std::unique_ptr<World> loaded = make_world();
  std::unique_ptr<World> reloaded = make_world();
  if ((source == nullptr) || (loaded == nullptr) || (reloaded == nullptr)) {
    return 1;
  }
  MeshComponent mesh{};
  mesh.layers = 0x80000006U;
  mesh.castShadows = false;
  CameraComponent camera{};
  camera.cullingMask = 0x00000005U;
  camera.overlayMask = 0x40000008U;
  if (!author(*source, mesh, camera)) {
    return 2;
  }
  // Static: two 256 KiB buffers are too large for a test's stack.
  static SceneBuffer first{};
  std::size_t firstSize = 0U;
  if (!save(*source, &first, &firstSize) ||
      !engine::runtime::load_scene(*loaded, first.data(), firstSize)) {
    return 3;
  }
  MeshComponent readMesh{};
  CameraComponent readCamera{};
  if (!first_components(*loaded, &readMesh, &readCamera)) {
    return 4;
  }
  if ((readMesh.layers != 0x80000006U) || readMesh.castShadows ||
      (readCamera.cullingMask != 0x00000005U) ||
      (readCamera.overlayMask != 0x40000008U)) {
    std::fprintf(stderr,
                 "FAIL: layers %08x, castShadows %d, mask %08x, overlay "
                 "%08x\n",
                 readMesh.layers, readMesh.castShadows ? 1 : 0,
                 readCamera.cullingMask, readCamera.overlayMask);
    return 5;
  }
  static SceneBuffer second{};
  std::size_t secondSize = 0U;
  if (!save(*loaded, &second, &secondSize)) {
    return 6;
  }
  if ((firstSize != secondSize) ||
      (std::memcmp(first.data(), second.data(), firstSize) != 0)) {
    return 7;
  }
  return 0;
}

/// Defaults write none of the keys and load back as the defaults.
int check_defaults_are_omitted() noexcept {
  std::unique_ptr<World> source = make_world();
  std::unique_ptr<World> loaded = make_world();
  if ((source == nullptr) || (loaded == nullptr)) {
    return 20;
  }
  if (!author(*source, MeshComponent{}, CameraComponent{})) {
    return 21;
  }
  static SceneBuffer buffer{};
  std::size_t size = 0U;
  if (!save(*source, &buffer, &size)) {
    return 22;
  }
  if (contains(buffer, size, "\"layers\"") ||
      contains(buffer, size, "\"castShadows\"") ||
      contains(buffer, size, "\"cullingMask\"") ||
      contains(buffer, size, "\"overlayMask\"")) {
    std::fprintf(stderr, "FAIL: a default was written\n");
    return 23;
  }
  MeshComponent readMesh{};
  CameraComponent readCamera{};
  readMesh.layers = 0U;
  readCamera.cullingMask = 0U;
  readCamera.overlayMask = 1U;
  if (!engine::runtime::load_scene(*loaded, buffer.data(), size) ||
      !first_components(*loaded, &readMesh, &readCamera)) {
    return 24;
  }
  if ((readMesh.layers != engine::math::kRenderLayerDefault) ||
      !readMesh.castShadows ||
      (readCamera.cullingMask != engine::math::kRenderLayersAll) ||
      (readCamera.overlayMask != 0U)) {
    return 25;
  }
  return 0;
}

/// Each malformed value refuses the load, and a World that already held an
/// entity keeps exactly it.
int check_malformed_values_refuse() noexcept {
  static constexpr const char *kScenes[] = {
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"MeshComponent\":{\"layers\":\"two\"}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"MeshComponent\":{\"layers\":-1}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"MeshComponent\":{\"castShadows\":0}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"CameraComponent\":{\"cullingMask\":1.5}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"CameraComponent\":{\"cullingMask\":null}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"CameraComponent\":{\"overlayMask\":\"ui\"}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"CameraComponent\":{\"overlayMask\":4294967296}}}]}",
  };
  int code = 40;
  for (const char *scene : kScenes) {
    ++code;
    std::unique_ptr<World> world = make_world();
    if (world == nullptr) {
      return code;
    }
    const engine::runtime::Entity survivor = world->create_scene_object();
    if (engine::runtime::load_scene(*world, scene, std::strlen(scene)) ||
        !world->is_alive(survivor) || (world->alive_entity_count() != 1U)) {
      std::fprintf(stderr, "FAIL: loaded %s\n", scene);
      return code;
    }
  }
  return 0;
}

/// A reflection probe's and a scene capture's culling masks round-trip,
/// are written only when they leave out a layer, and refuse a malformed
/// value (#1492).
int check_offscreen_view_masks() noexcept {
  std::unique_ptr<World> source = make_world();
  std::unique_ptr<World> loaded = make_world();
  if ((source == nullptr) || (loaded == nullptr)) {
    return 60;
  }
  const engine::runtime::Entity masked = source->create_scene_object();
  const engine::runtime::Entity plain = source->create_scene_object();
  engine::runtime::ReflectionProbeComponent probe{};
  probe.cullingMask = 0x00000003U;
  engine::runtime::SceneCaptureComponent capture{};
  capture.cullingMask = 0x80000001U;
  if (!source->add_reflection_probe_component(masked, probe) ||
      !source->add_scene_capture_component(masked, capture) ||
      !source->add_reflection_probe_component(
          plain, engine::runtime::ReflectionProbeComponent{}) ||
      !source->add_scene_capture_component(
          plain, engine::runtime::SceneCaptureComponent{})) {
    return 61;
  }
  static SceneBuffer buffer{};
  std::size_t size = 0U;
  if (!save(*source, &buffer, &size) ||
      !engine::runtime::load_scene(*loaded, buffer.data(), size)) {
    return 62;
  }
  int written = 0;
  for (std::size_t i = 0U; (i + 13U) <= size; ++i) {
    written +=
        (std::memcmp(buffer.data() + i, "\"cullingMask\"", 13U) == 0) ? 1 : 0;
  }
  std::uint32_t probeMasks = 0U;
  std::uint32_t captureMasks = 0U;
  loaded->for_each<engine::runtime::ReflectionProbeComponent>(
      [&](engine::runtime::Entity,
          const engine::runtime::ReflectionProbeComponent &c) {
        probeMasks ^= c.cullingMask;
      });
  loaded->for_each<engine::runtime::SceneCaptureComponent>(
      [&](engine::runtime::Entity,
          const engine::runtime::SceneCaptureComponent &c) {
        captureMasks ^= c.cullingMask;
      });
  // Each set holds the authored mask and the default every-layer one.
  if ((written != 2) || (probeMasks != (0x00000003U ^ 0xFFFFFFFFU)) ||
      (captureMasks != (0x80000001U ^ 0xFFFFFFFFU))) {
    std::fprintf(stderr, "FAIL: %d masks written, probe %08x, capture %08x\n",
                 written, probeMasks, captureMasks);
    return 63;
  }
  static constexpr const char *kRefused[] = {
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"ReflectionProbeComponent\":{\"cullingMask\":\"all\"}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"SceneCaptureComponent\":{\"cullingMask\":-2}}}]}",
  };
  int code = 63;
  for (const char *scene : kRefused) {
    ++code;
    std::unique_ptr<World> world = make_world();
    if ((world == nullptr) ||
        engine::runtime::load_scene(*world, scene, std::strlen(scene))) {
      return code;
    }
  }
  return 0;
}

/// Counts the "cullingMask" keys in the first `size` bytes of `buffer`.
int count_masks(const SceneBuffer &buffer, std::size_t size) noexcept {
  int written = 0;
  for (std::size_t i = 0U; (i + 13U) <= size; ++i) {
    written +=
        (std::memcmp(buffer.data() + i, "\"cullingMask\"", 13U) == 0) ? 1 : 0;
  }
  return written;
}

/// The XOR of the culling masks of every light of `world`, by kind.
struct LightMasks final {
  std::uint32_t light = 0U;
  std::uint32_t point = 0U;
  std::uint32_t spot = 0U;
};

LightMasks light_masks(World &world) noexcept {
  LightMasks masks{};
  world.for_each<engine::runtime::LightComponent>(
      [&](engine::runtime::Entity, const engine::runtime::LightComponent &c) {
        masks.light ^= c.cullingMask;
      });
  world.for_each<engine::runtime::PointLightComponent>(
      [&](engine::runtime::Entity,
          const engine::runtime::PointLightComponent &c) {
        masks.point ^= c.cullingMask;
      });
  world.for_each<engine::runtime::SpotLightComponent>(
      [&](engine::runtime::Entity,
          const engine::runtime::SpotLightComponent &c) {
        masks.spot ^= c.cullingMask;
      });
  return masks;
}

/// Adds a light of every kind to `entity`, each with `mask`.
bool add_lights(World &world, engine::runtime::Entity entity,
                std::uint32_t mask) noexcept {
  engine::runtime::LightComponent light{};
  light.cullingMask = mask;
  engine::runtime::PointLightComponent point{};
  point.cullingMask = mask;
  engine::runtime::SpotLightComponent spot{};
  spot.cullingMask = mask;
  return world.add_light_component(entity, light) &&
         world.add_point_light_component(entity, point) &&
         world.add_spot_light_component(entity, spot);
}

/// A light's culling mask, of every kind, round-trips, is written only
/// when it leaves out a layer, saves byte-identically twice, and refuses a
/// malformed value (#1492).
int check_light_masks() noexcept {
  std::unique_ptr<World> source = make_world();
  std::unique_ptr<World> loaded = make_world();
  if ((source == nullptr) || (loaded == nullptr)) {
    return 70;
  }
  const engine::runtime::Entity masked = source->create_scene_object();
  const engine::runtime::Entity plain = source->create_scene_object();
  if (!add_lights(*source, masked, 0x40000002U) ||
      !add_lights(*source, plain, 0xFFFFFFFFU)) {
    return 71;
  }
  static SceneBuffer first{};
  static SceneBuffer second{};
  std::size_t firstSize = 0U;
  std::size_t secondSize = 0U;
  if (!save(*source, &first, &firstSize) ||
      !engine::runtime::load_scene(*loaded, first.data(), firstSize) ||
      !save(*loaded, &second, &secondSize)) {
    return 72;
  }
  // Each kind's set holds the authored mask and the default one.
  constexpr std::uint32_t kBoth = 0x40000002U ^ 0xFFFFFFFFU;
  const LightMasks masks = light_masks(*loaded);
  if ((count_masks(first, firstSize) != 3) || (masks.light != kBoth) ||
      (masks.point != kBoth) || (masks.spot != kBoth)) {
    std::fprintf(stderr,
                 "FAIL: %d masks written, light %08x point %08x "
                 "spot %08x\n",
                 count_masks(first, firstSize), masks.light, masks.point,
                 masks.spot);
    return 73;
  }
  if ((firstSize != secondSize) ||
      (std::memcmp(first.data(), second.data(), firstSize) != 0)) {
    return 74;
  }
  static constexpr const char *kRefused[] = {
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"LightComponent\":{\"cullingMask\":true}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"PointLightComponent\":{\"cullingMask\":\"2\"}}}]}",
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"SpotLightComponent\":{\"cullingMask\":4294967296}}}]}",
  };
  // The same shape with a valid mask loads, so each refusal is the mask's.
  static constexpr const char *kAccepted =
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"LightComponent\":{\"cullingMask\":3},"
      "\"PointLightComponent\":{\"cullingMask\":2},"
      "\"SpotLightComponent\":{\"cullingMask\":4294967295}}}]}";
  std::unique_ptr<World> control = make_world();
  if ((control == nullptr) ||
      !engine::runtime::load_scene(*control, kAccepted,
                                   std::strlen(kAccepted))) {
    return 79;
  }
  int code = 74;
  for (const char *scene : kRefused) {
    ++code;
    std::unique_ptr<World> world = make_world();
    if ((world == nullptr) ||
        engine::runtime::load_scene(*world, scene, std::strlen(scene))) {
      return code;
    }
  }
  return 0;
}

/// A mesh's Receive Shadows round-trips when off, is written only then,
/// and refuses a value that is not a boolean (#1492).
int check_receive_shadows() noexcept {
  std::unique_ptr<World> source = make_world();
  std::unique_ptr<World> loaded = make_world();
  if ((source == nullptr) || (loaded == nullptr)) {
    return 90;
  }
  const engine::runtime::Entity off = source->create_scene_object();
  const engine::runtime::Entity on = source->create_scene_object();
  MeshComponent mesh{};
  mesh.receiveShadows = false;
  if (!source->add_mesh_component(off, mesh) ||
      !source->add_mesh_component(on, MeshComponent{})) {
    return 91;
  }
  static SceneBuffer buffer{};
  std::size_t size = 0U;
  if (!save(*source, &buffer, &size) ||
      !engine::runtime::load_scene(*loaded, buffer.data(), size)) {
    return 92;
  }
  int written = 0;
  for (std::size_t i = 0U; (i + 16U) <= size; ++i) {
    written += (std::memcmp(buffer.data() + i, "\"receiveShadows\"", 16U) == 0)
                   ? 1
                   : 0;
  }
  int receiving = 0;
  int total = 0;
  loaded->for_each<MeshComponent>(
      [&](engine::runtime::Entity, const MeshComponent &component) {
        receiving += component.receiveShadows ? 1 : 0;
        ++total;
      });
  if ((written != 1) || (total != 2) || (receiving != 1)) {
    std::fprintf(stderr, "FAIL: %d written, %d of %d receiving\n", written,
                 receiving, total);
    return 93;
  }
  static constexpr const char *kRefused =
      "{\"version\":6,\"entities\":[{\"components\":{"
      "\"MeshComponent\":{\"receiveShadows\":0}}}]}";
  std::unique_ptr<World> world = make_world();
  if ((world == nullptr) ||
      engine::runtime::load_scene(*world, kRefused, std::strlen(kRefused))) {
    return 94;
  }
  return 0;
}

} // namespace

int main() {
  int result = check_round_trip();
  if (result == 0) {
    result = check_defaults_are_omitted();
  }
  if (result == 0) {
    result = check_malformed_values_refuse();
  }
  if (result == 0) {
    result = check_offscreen_view_masks();
  }
  if (result == 0) {
    result = check_light_masks();
  }
  if (result == 0) {
    result = check_receive_shadows();
  }
  if (result != 0) {
    std::fprintf(stderr, "render_layer_serialization_test failed: %d\n",
                 result);
    return result;
  }
  std::puts("render_layer_serialization_test passed");
  return 0;
}
