// Hands a suite the World a pipeline runs, to place things in it and to
// read what the frames did to it. The editor gets the same World through
// its bridge, which a run without an editor has none of.

#pragma once

#include "engine/runtime/engine_pipeline.h"

namespace engine {

struct EnginePipelineTestAccess final {
  /// The pipeline's own World; null before initialize() and after
  /// teardown().
  static runtime::World *world(const EnginePipeline &pipeline) noexcept;
};

} // namespace engine
