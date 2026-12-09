// The camera operations scripting's camera bindings call: the active
// view as the camera manager last evaluated it, and camera shake.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// Camera operations the runtime provides to scripting; null until bound.
struct CameraServices {
  // The camera that renders, as the camera manager last evaluated it.
  bool (*get_active_camera_op)(runtime::World *world, float *outPosX,
                               float *outPosY, float *outPosZ, float *outTgtX,
                               float *outTgtY, float *outTgtZ,
                               float *outFov) noexcept = nullptr;
  bool (*camera_shake_op)(runtime::World *world, float amplitude,
                          float frequency, float duration,
                          float decay) noexcept = nullptr;
};

} // namespace engine::scripting
