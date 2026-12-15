// Declares the decal pass's state, which the frame pass set keeps for it:
// the program and its parameters, and the unit box every decal is drawn
// as. The pass itself is decal_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// The decal pass's program, parameters and box.
struct DecalPassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam viewProjection{};
  ShaderParam boxToWorld{};
  ShaderParam invViewProjection{};
  ShaderParam worldToBox{};
  ShaderParam color{};
  ShaderParam params{};
  ShaderParam depthSampler{};
  ShaderParam layersSampler{};
  ShaderParam textureSampler{};
  DeviceBufferHandle boxVertices{};
  DeviceBufferHandle boxIndices{};
  DeviceGeometryHandle box{};
};

} // namespace engine::renderer
