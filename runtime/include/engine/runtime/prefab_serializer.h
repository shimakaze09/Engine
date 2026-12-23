// Declares prefab serializer types and APIs for the Engine runtime world.

#pragma once

#include <cstddef>
#include <memory>

#include "engine/core/entity.h"

namespace engine::runtime {

using engine::core::Entity;

class World;

/// Saves `entity`, its transform descendants and all their components to
/// a JSON prefab file, one field per line as a scene file is: the entity
/// as the root's "components", and its descendants, parents first, each
/// naming its parent by position, in "descendants" (left out when there
/// are none). No member keeps its parent link to the source scene, and a
/// script's entity property keeps only a reference to another member,
/// written as that member's position (1 for the root); one naming an
/// entity outside the prefab is left empty with a Warning. A path
/// under a mounted virtual prefix names the mounted file wherever the
/// process was started; any other path is an OS path. Refused, before the
/// file is touched, when a member holds a heightfield or custom hull
/// payload the format cannot represent. Returns false and logs on error.
/// Main thread; allocates one entry per live entity while it runs.
bool save_prefab(const World &world, Entity entity, const char *path) noexcept;
/// Saves the prefab into a buffer sized to it, null-terminated, holding
/// exactly the bytes the form above writes; `*outSize` is their count.
/// For a caller that decides what to do with the file, such as the asset
/// packer, which keeps one its author changed. Refused and logged as the
/// form above, with both outputs unchanged.
bool save_prefab(const World &world, Entity entity,
                 std::unique_ptr<char[]> *outText,
                 std::size_t *outSize) noexcept;

/// Instantiates a prefab file (its path resolved as save_prefab resolves
/// it) into `world` as a new root with fresh persistent ids, its
/// descendants under it as the document places them, and each entity
/// property naming a member by position naming that new member. A key no
/// reader looks up is logged as a Warning naming its path, and the instance
/// is still made; the mark a cook signs a model's prefab with
/// (content::kCookedDocumentMarkKey), which a save leaves out, is none.
/// Returns the new root; returns kInvalidEntity, with nothing left in the
/// world, when the document is malformed or a member cannot be made.
Entity instantiate_prefab(World &world, const char *path) noexcept;

} // namespace engine::runtime
