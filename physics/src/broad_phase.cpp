// Implements the broad phase of a collision step (broad_phase.h).

#include "broad_phase.h"

#include "engine/core/profiler.h"
#include "engine/math/aabb.h"
#include "engine/math/vec3.h"

#include <algorithm>
#include <cmath>

namespace engine::physics {

namespace {

// A fixed cell: sized from the largest collider, one big ground box
// put every collider in one cell and made pair testing quadratic. A
// collider too big for its share of cells goes to the overflow list,
// which is lossless.
constexpr float kDefaultCellSize = 4.0F;
constexpr float kInverseCellSize = 1.0F / kDefaultCellSize;
constexpr std::uint32_t kSpatialHashEmpty = 0xFFFFFFFFU;

// Cell-quantization guards: coordinates clamp to +/-1e9 cells (inside
// int32) before the float-to-int cast so large-but-finite positions
// cannot invoke UB or unbounded loops, and any collider whose expanded
// bounds would touch more than kMaxCellsPerCollider cells (or that the
// node pool cannot hold) is diverted to the brute-force overflow list
// instead of silently losing grid coverage. 256 cells covers any body's
// travel -- kMaxLinearSpeed expansion is ~8.3 m per side against a 4 m
// cell, about 6 cells per axis -- and a collider over ~64 m across, such
// as a large ground box, overflows by design: it is tested against every
// collider, each pair costing one bounds comparison before any narrow
// phase.
constexpr float kMaxCellCoordMagnitude = 1.0e9F;
constexpr std::int32_t kMinCellCoord = -1000000000;
constexpr std::int32_t kMaxCellCoord = 1000000000;
constexpr std::int64_t kMaxCellsPerCollider = 256;

std::int32_t cell_coord(float v) noexcept {
  const float scaled = std::floor(v * kInverseCellSize);
  if (!(scaled >= -kMaxCellCoordMagnitude)) {
    return kMinCellCoord;
  }
  if (scaled > kMaxCellCoordMagnitude) {
    return kMaxCellCoord;
  }
  return static_cast<std::int32_t>(scaled);
}

std::uint32_t hash_cell(std::int32_t cx, std::int32_t cy,
                        std::int32_t cz) noexcept {
  const auto u = static_cast<std::uint32_t>(cx) * 73856093U ^
                 static_cast<std::uint32_t>(cy) * 19349663U ^
                 static_cast<std::uint32_t>(cz) * 83492791U;
  return u % static_cast<std::uint32_t>(kSpatialHashBuckets);
}

/// The cells a collider's grown bounds reach, first to last on each axis.
struct CellRange final {
  std::int32_t minX = 0;
  std::int32_t maxX = 0;
  std::int32_t minY = 0;
  std::int32_t maxY = 0;
  std::int32_t minZ = 0;
  std::int32_t maxZ = 0;

  std::int64_t count() const noexcept {
    return (static_cast<std::int64_t>(maxX) - minX + 1) *
           (static_cast<std::int64_t>(maxY) - minY + 1) *
           (static_cast<std::int64_t>(maxZ) - minZ + 1);
  }
};

/// The same for putting a collider in the grid and for looking its
/// neighbours up, so whether a pair is found cannot depend on which of the
/// two has the lower index.
CellRange cells_reached(const ResolveScratch &scratch,
                        std::size_t collider) noexcept {
  const engine::math::AABB &bounds = scratch.geometries[collider].worldAabb;
  const float expandX = scratch.expandX[collider];
  const float expandY = scratch.expandY[collider];
  const float expandZ = scratch.expandZ[collider];
  return {
      cell_coord(bounds.min.x - expandX), cell_coord(bounds.max.x + expandX),
      cell_coord(bounds.min.y - expandY), cell_coord(bounds.max.y + expandY),
      cell_coord(bounds.min.z - expandZ), cell_coord(bounds.max.z + expandZ)};
}

/// Calls `visit` with the bucket of each of the `cells`, for as long as it
/// answers true; false when it stopped short.
template <typename Visit>
bool visit_cells(const CellRange &cells, const Visit &visit) noexcept {
  bool on = true;
  for (std::int32_t cx = cells.minX; on && (cx <= cells.maxX); ++cx) {
    for (std::int32_t cy = cells.minY; on && (cy <= cells.maxY); ++cy) {
      for (std::int32_t cz = cells.minZ; on && (cz <= cells.maxZ); ++cz) {
        on = visit(hash_cell(cx, cy, cz));
      }
    }
  }
  return on;
}

/// Writes how far the collider's center travels over the step on each axis,
/// its body's turning included, so a pair that closes in within the step is
/// found for a speculative contact.
void measure_travel(CollisionStep &step, std::size_t collider) noexcept {
  ResolveScratch &scratch = step.scratch;
  scratch.expandX[collider] = 0.0F;
  scratch.expandY[collider] = 0.0F;
  scratch.expandZ[collider] = 0.0F;
  const Entity owner = scratch.bodyOwners[collider];
  if (!scratch.geometryValid[collider] || (owner == kInvalidEntity)) {
    return;
  }
  const RigidBody *const body = step.world.get_rigid_body_ptr(owner);
  if ((body == nullptr) || !body_moves(*body)) {
    return;
  }
  const engine::math::Vec3 centerOffset = engine::math::sub(
      scratch.geometries[collider].center, scratch.bodyCenters[collider]);
  const engine::math::Vec3 pointVelocity = engine::math::add(
      body->velocity, engine::math::cross(body->angularVelocity, centerOffset));
  scratch.expandX[collider] = std::fabs(pointVelocity.x) * step.deltaSeconds;
  scratch.expandY[collider] = std::fabs(pointVelocity.y) * step.deltaSeconds;
  scratch.expandZ[collider] = std::fabs(pointVelocity.z) * step.deltaSeconds;
}

/// Puts the collider in each cell it reaches; false when it reaches too many
/// or the nodes ran out, and it may then be in some of them.
bool insert_collider(ResolveScratch &scratch, std::size_t collider,
                     std::size_t &nodeCount) noexcept {
  const CellRange cells = cells_reached(scratch, collider);
  const std::int64_t cellTotal = cells.count();
  if ((cellTotal < 1) || (cellTotal > kMaxCellsPerCollider)) {
    return false;
  }
  return visit_cells(cells, [&](std::uint32_t cell) noexcept {
    if (nodeCount >= kMaxNodes) {
      return false;
    }
    std::uint32_t &bucket = scratch.buckets[cell];
    scratch.nodes[nodeCount] = {static_cast<std::uint32_t>(collider), bucket};
    bucket = static_cast<std::uint32_t>(nodeCount);
    ++nodeCount;
    return true;
  });
}

} // namespace

BroadPhase build_broad_phase(CollisionStep &step,
                             PhysicsShapeStore &store) noexcept {
  PROFILE_SCOPE("broad-phase");
  ResolveScratch &scratch = step.scratch;
  scratch.buckets.fill(kSpatialHashEmpty);
  BroadPhase broadPhase{};
  broadPhase.foundStamps = store.testedStamps;
  std::size_t nodeCount = 0U;
  for (std::size_t i = 0U; i < step.colliderCount; ++i) {
    measure_travel(step, i);
    scratch.isOverflow[i] =
        scratch.geometryValid[i] && !insert_collider(scratch, i, nodeCount);
    if (scratch.isOverflow[i]) {
      scratch.overflowList[broadPhase.overflowCount] =
          static_cast<std::uint32_t>(i);
      ++broadPhase.overflowCount;
    }
  }
  return broadPhase;
}

std::span<const std::uint32_t> find_candidates(CollisionStep &step,
                                               const BroadPhase &broadPhase,
                                               std::size_t collider) noexcept {
  ResolveScratch &scratch = step.scratch;
  std::uint32_t &generation = step.context.testedGeneration;
  std::uint32_t *const stamps = broadPhase.foundStamps.data();
  begin_generation(&generation, stamps, broadPhase.foundStamps.size());

  std::size_t count = 0U;
  const auto found = [&](std::uint32_t other) noexcept {
    if ((other > collider) && (stamps[other] != generation)) {
      stamps[other] = generation;
      scratch.candidates[count] = other;
      ++count;
    }
  };

  const auto search = [&](std::uint32_t cell) noexcept {
    for (std::uint32_t node = scratch.buckets[cell]; node != kSpatialHashEmpty;
         node = scratch.nodes[node].next) {
      found(scratch.nodes[node].colliderIdx);
    }
    return true;
  };
  static_cast<void>(visit_cells(cells_reached(scratch, collider), search));
  for (std::size_t o = 0U; o < broadPhase.overflowCount; ++o) {
    found(scratch.overflowList[o]);
  }

  std::uint32_t *const candidates = scratch.candidates.data();
  std::sort(candidates, candidates + count);
  return {candidates, count};
}

} // namespace engine::physics
