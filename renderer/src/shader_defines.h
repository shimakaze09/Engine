// Names the defines the engine's shader variants are made of, once for
// every pass that asks for one, with the stages each of them changes: the
// stages whose sources read it, or that have a source of their own for it.
// The cook manifest lists the variants per source
// (engine_assets/shaders/bgfx/shaders.manifest), and
// tools/check_shader_variants.py holds the two to each other.

#pragma once

#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// Model matrices from the per-instance stream.
inline constexpr ShaderDefine kInstancedDefine{"INSTANCED", "1",
                                               ShaderStages::Vertex};
/// Instances a cull listed, read from the set's storage buffer.
inline constexpr ShaderDefine kInstanceListDefine{"INSTANCE_LIST", "1",
                                                  ShaderStages::Vertex};
/// Vertices posed by a bone palette.
inline constexpr ShaderDefine kSkinnedDefine{"SKINNED", "1",
                                             ShaderStages::Vertex};
/// Texels under the material's alpha cutoff discarded: the vertex stage
/// passes the coordinate on, and the fragment stage samples the mask.
inline constexpr ShaderDefine kMaskedDefine{"MASKED", "1", ShaderStages::Both};
/// Shadows and image-based light, on a device with the samplers for them.
inline constexpr ShaderDefine kPbrFullDefine{"PBR_FULL", "1",
                                             ShaderStages::Fragment};
/// The surface fragment of a shading model past the physically based one.
inline constexpr ShaderDefine kToonDefine{"ENGINE_SHADING_TOON", "1",
                                          ShaderStages::Fragment};
inline constexpr ShaderDefine kUnlitDefine{"ENGINE_SHADING_UNLIT", "1",
                                           ShaderStages::Fragment};

} // namespace engine::renderer
