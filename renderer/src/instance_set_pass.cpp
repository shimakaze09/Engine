// Implements the instance-set pass declared in instance_set_pass.h: the
// set buffers kept by key and uploaded on change, and the camera's culling
// dispatches the G-buffer pass's indirect draws read.

#include "instance_set_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/math/frustum.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"

#include <cstddef>
#include <new>

namespace engine::renderer {

namespace {

void destroy_buffers(const RenderDevice *dev, InstanceSetSlot &slot) noexcept {
  dev->destroy_storage_buffer(slot.instances);
  dev->destroy_storage_buffer(slot.words);
  dev->destroy_storage_buffer(slot.arguments);
}

void release_slot(const RenderDevice *dev, InstanceSetSlot &slot) noexcept {
  if (dev != nullptr) {
    destroy_buffers(dev, slot);
  }
  slot = InstanceSetSlot{};
}

/// Creates `slot`'s buffers for `set`; false when the device refuses any.
bool create_buffers(const RenderDevice *dev, InstanceSetSlot &slot,
                    const InstanceSetDraw &set) noexcept {
  slot.instances =
      dev->create_storage_buffer(set.count * kInstanceElements,
                                 StorageBufferUse::Instances, set.instances);
  slot.words = dev->create_storage_buffer(
      instance_list_elements(kInstanceSetViews, set.count),
      StorageBufferUse::GpuWords, nullptr);
  slot.arguments =
      dev->create_storage_buffer(kInstanceSetViews * kIndirectDrawElements,
                                 StorageBufferUse::IndirectArgs, nullptr);
  slot.countersCleared = false;
  return (slot.instances != kInvalidDeviceStorageBuffer) &&
         (slot.words != kInvalidDeviceStorageBuffer) &&
         (slot.arguments != kInvalidDeviceStorageBuffer);
}

/// The slot holding `key`, else a free one claimed for it; null when every
/// slot is held by another set.
InstanceSetSlot *find_slot(InstanceSetStorage &storage,
                           std::uint64_t key) noexcept {
  InstanceSetSlot *free = nullptr;
  for (InstanceSetSlot &slot : storage.slots) {
    if (slot.used && (slot.key == key)) {
      return &slot;
    }
    if (!slot.used && (free == nullptr)) {
      free = &slot;
    }
  }
  if (free != nullptr) {
    *free = InstanceSetSlot{};
    free->used = true;
    free->key = key;
  }
  return free;
}

/// Gives `slot` room for `set` and uploads its instances when their hash
/// changed; false when the device refuses the buffers, which leaves the
/// slot empty.
bool upload_set(const RenderDevice *dev, InstanceSetSlot &slot,
                const InstanceSetDraw &set) noexcept {
  if (slot.capacity < set.count) {
    destroy_buffers(dev, slot);
    if (!create_buffers(dev, slot, set)) {
      release_slot(dev, slot);
      return false;
    }
    slot.capacity = set.count;
    slot.contentHash = set.contentHash;
    return true;
  }
  if (slot.contentHash != set.contentHash) {
    dev->update_storage_buffer(slot.instances, 0U, set.instances,
                               set.count * kInstanceElements);
    slot.contentHash = set.contentHash;
  }
  return true;
}

/// Whether the view draws `set` at all: on one of its layers and on none
/// of its overlay layers, which render prep draws as commands.
bool view_draws_set(const FrameFlushContext &ctx,
                    const InstanceSetDraw &set) noexcept {
  const CameraState &camera = ctx.viewDesc->camera;
  return ((set.layers & camera.cullingMask) != 0U) &&
         ((set.layers & camera.overlayMask) == 0U);
}

/// Ages the slots no list named in this view and releases those idle long
/// enough, so a removed scatter's buffers do not outlive it.
void age_slots(const RenderDevice *dev, InstanceSetStorage &storage,
               const InstanceSetList &list) noexcept {
  for (InstanceSetSlot &slot : storage.slots) {
    if (!slot.used) {
      continue;
    }
    bool named = false;
    for (std::size_t i = 0U; !named && (i < list.count); ++i) {
      named = (list.sets[i].key == slot.key);
    }
    slot.idleViews = named ? 0U : (slot.idleViews + 1U);
    if (slot.idleViews >= kInstanceSetIdleViews) {
      release_slot(dev, slot);
    }
  }
}

/// The camera's culled draw of `set` in `slot`, its whole index range at
/// once: a set has one material for every section of its mesh.
InstanceCullDraw cull_draw(const InstanceSetSlot &slot,
                           const InstanceSetDraw &set,
                           const GpuMesh &mesh) noexcept {
  InstanceCullDraw draw{};
  draw.instances = slot.instances;
  draw.words = slot.words;
  draw.arguments = slot.arguments;
  draw.instanceCount = set.count;
  draw.capacity = slot.capacity;
  draw.views = kInstanceSetViews;
  draw.view = 0U;
  draw.section.firstIndex = 0U;
  draw.section.indexCount = mesh.indexCount;
  draw.boundsCenter = mesh.boundsCenter;
  draw.boundsHalfExtents = mesh.boundsHalfExtents;
  return draw;
}

/// Warns once a session that a set was not drawn and why.
void warn_skipped(bool *warned, const char *why) noexcept {
  if (!*warned) {
    *warned = true;
    core::log_message(core::LogLevel::Warning, "renderer", why);
  }
}

} // namespace

bool init_instance_set_pass(InstanceSetResources &pass,
                            const RenderDevice *dev) noexcept {
  // Registered whatever the device, so the switch exists where it does
  // nothing too.
  core::cvar_register_bool(
      "r_instance_sets", true,
      "Draw Mesh Scatters as GPU-culled instance sets where the device can "
      "(off draws their first instances as draw commands)");
  // Off by default: culling by the frame before's depth alone shows
  // instances an occluder stops hiding a frame late.
  core::cvar_register_bool(
      "r_instance_occlusion", false,
      "Cull instance sets the camera's last frame of depth hides; what "
      "stops being hidden shows a frame late (off culls them by the view's "
      "frustum only)");
  pass.storage.reset(new (std::nothrow) InstanceSetStorage());
  pass.available = (dev != nullptr) && dev->caps.drawIndirect &&
                   (pass.storage != nullptr) &&
                   init_instance_cull(pass.cull, dev);
  return pass.available;
}

bool resolve_instance_set_pass(InstanceSetResources &pass,
                               const RenderDevice *dev) noexcept {
  pass.available =
      (pass.storage != nullptr) && resolve_instance_cull(pass.cull, dev);
  return pass.available;
}

void release_instance_set_pass(InstanceSetResources &pass,
                               const RenderDevice *dev) noexcept {
  if (pass.storage != nullptr) {
    for (InstanceSetSlot &slot : pass.storage->slots) {
      if (slot.used) {
        release_slot(dev, slot);
      }
    }
  }
  release_instance_cull(pass.cull, dev);
  pass = InstanceSetResources{};
}

bool instance_set_list_draws(const InstanceSetList *list) noexcept {
  return (list != nullptr) && (list->sets != nullptr) && (list->count > 0U);
}

void flush_instance_set_pass(FrameFlushContext &ctx, InstanceSetResources &pass,
                             const InstanceSetList &list,
                             const InstanceOcclusion *occlusion) noexcept {
  if (!pass.available || !instance_set_list_draws(&list)) {
    return;
  }
  InstanceSetStorage &storage = *pass.storage;
  storage.viewCount = 0U;
  age_slots(ctx.dev, storage, list);
  const math::Frustum frustum = math::frustum_from_view_projection(
      ctx.viewProjection, ctx.dev->caps.depthZeroToOne);
  const std::size_t count =
      (list.count < kMaxInstanceSets) ? list.count : kMaxInstanceSets;
  for (std::size_t i = 0U; i < count; ++i) {
    const InstanceSetDraw &set = list.sets[i];
    storage.viewDraws[i] = InstanceCullDraw{};
    const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, set.mesh);
    if ((set.count == 0U) || (set.instances == nullptr) || (mesh == nullptr) ||
        (mesh->indexCount == 0U) || !view_draws_set(ctx, set)) {
      continue;
    }
    InstanceSetSlot *slot = (set.count <= kMaxInstanceSetInstances)
                                ? find_slot(storage, set.key)
                                : nullptr;
    if ((slot == nullptr) || !upload_set(ctx.dev, *slot, set)) {
      warn_skipped(&pass.warnedSkipped,
                   "instance sets: a set's buffers could not be "
                   "kept; it is not drawn");
      continue;
    }
    if (!slot->countersCleared) {
      slot->countersCleared = record_instance_list_clear(
          ctx.dev, pass.cull, slot->words, kInstanceSetViews);
    }
    const InstanceCullDraw draw = cull_draw(*slot, set, *mesh);
    if (slot->countersCleared &&
        record_instance_cull(ctx.dev, pass.cull, draw, frustum, occlusion)) {
      storage.viewDraws[i] = draw;
      ctx.frameStats.instanceSetOccludedCulls +=
          instance_cull_occludes(pass.cull, occlusion) ? 1U : 0U;
    }
  }
  storage.viewCount = count;
}

bool record_instance_set_probe_view(const RenderDevice *dev,
                                    const GpuMeshRegistry *registry,
                                    const InstanceSetResources &pass,
                                    const InstanceSetList &list,
                                    std::uint32_t layers,
                                    const math::Frustum &frustum) noexcept {
  if (!pass.available || (pass.storage == nullptr) ||
      !instance_set_list_draws(&list)) {
    return false;
  }
  InstanceSetStorage &storage = *pass.storage;
  const std::size_t count =
      (list.count < kMaxInstanceSets) ? list.count : kMaxInstanceSets;
  for (std::size_t i = 0U; i < count; ++i) {
    const InstanceSetDraw &set = list.sets[i];
    storage.probeDraws[i] = InstanceCullDraw{};
    const GpuMesh *mesh = lookup_gpu_mesh(registry, set.mesh);
    InstanceSetSlot *slot = ((set.count != 0U) && (set.instances != nullptr) &&
                             (set.count <= kMaxInstanceSetInstances) &&
                             ((set.layers & layers) != 0U) &&
                             (mesh != nullptr) && (mesh->indexCount != 0U))
                                ? find_slot(storage, set.key)
                                : nullptr;
    if ((slot == nullptr) || !upload_set(dev, *slot, set)) {
      continue;
    }
    if (!slot->countersCleared) {
      slot->countersCleared = record_instance_list_clear(
          dev, pass.cull, slot->words, kInstanceSetViews);
    }
    InstanceCullDraw draw = cull_draw(*slot, set, *mesh);
    draw.view = kInstanceSetProbeView;
    if (slot->countersCleared &&
        record_instance_cull(dev, pass.cull, draw, frustum)) {
      storage.probeDraws[i] = draw;
    }
  }
  storage.probeCount = count;
  return true;
}

} // namespace engine::renderer
