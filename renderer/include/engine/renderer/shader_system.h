// Declares shader system types and APIs for the Engine renderer system.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct Material;

/// Opaque id of a linked shader program (0 = invalid).
struct ShaderProgramHandle final {
  std::uint32_t id = 0U;
  std::uint32_t generation = 0U;

  friend constexpr bool operator==(const ShaderProgramHandle &,
                                   const ShaderProgramHandle &) = default;
};

inline constexpr ShaderProgramHandle kInvalidShaderProgram{};

/// Stores one preprocessor definition requested by a shader variant.
struct ShaderDefine final {
  const char *name = nullptr;
  const char *value = nullptr;
};

/// Stores the deterministic cache key for a shader source and define set.
struct ShaderVariantKey final {
  std::uint64_t value = 0U;

  friend constexpr bool operator==(const ShaderVariantKey &,
                                   const ShaderVariantKey &) = default;
};

/// Stores all source paths and macro definitions needed for one variant.
struct ShaderVariantDesc final {
  const char *vertPath = nullptr;
  const char *fragPath = nullptr;
  const ShaderDefine *defines = nullptr;
  std::size_t defineCount = 0U;
};

inline constexpr std::size_t kMaxMaterialShaderDefines = 5U;

/// Stores shader defines selected from material properties.
struct MaterialShaderVariantSelection final {
  ShaderDefine defines[kMaxMaterialShaderDefines] = {};
  std::size_t defineCount = 0U;
};

/// Initializes the owning system for shader system.
bool initialize_shader_system() noexcept;
/// Shuts down the owning system for shader system.
void shutdown_shader_system() noexcept;

// Load and compile a shader program from VFS paths.  Returns
// kInvalidShaderProgram on failure (logs errors, keeps old program if
// reloading).
ShaderProgramHandle load_shader_program(const char *vertPath,
                                        const char *fragPath) noexcept;

/// Computes a stable key for a shader path pair and unordered define set.
ShaderVariantKey shader_variant_key(const ShaderVariantDesc &desc) noexcept;

/// Loads a shader variant, compiling and caching it when the key is absent.
ShaderProgramHandle load_shader_variant(
    const ShaderVariantDesc &desc) noexcept;

/// Selects shader defines required by a material and mesh skinning state.
MaterialShaderVariantSelection select_material_shader_defines(
    const Material &material, bool skinned) noexcept;

/// Destroys or releases the requested object, handle, or resource for shader program.
void destroy_shader_program(ShaderProgramHandle handle) noexcept;

// Return the device program behind a loaded shader program. Returns
// kInvalidDeviceProgram on invalid handle.
DeviceProgramHandle shader_device_program(ShaderProgramHandle handle) noexcept;

/// How many programs the shader system holds now. Main thread.
std::size_t loaded_shader_program_count() noexcept;

/// How many programs the shader system can hold: the engine's own plus
/// every shading program kMaxShadingPrograms admits, in each variant a draw
/// can need. A load past it is refused with a logged reason.
std::size_t shader_program_capacity() noexcept;

// Check all loaded programs for source-file changes and recompile as needed.
// Call once per frame.
void check_shader_reload() noexcept;

/// The modification time (core::vfs_file_mtime) of the cooked binary a
/// load of the stage whose source is `sourcePath`, with `defines`, would
/// read in the live device's profile: its flagged cook, else its default
/// one, as a load falls back. 0 when neither exists, or with no device
/// that loads cooked programs. A watcher of a program that has not loaded
/// compares it to learn when a cook wrote what it needs. Main thread.
std::int64_t cooked_shader_stamp(const char *sourcePath,
                                 const ShaderDefine *defines,
                                 std::size_t defineCount) noexcept;

/// Monotonic count of successful program (re)links. Caches that store
/// device program handles or resolved ShaderParams snapshot this and
/// re-resolve when it changes — a relink replaces the device program, so
/// every derived handle and parameter is stale afterwards.
std::uint64_t shader_reload_epoch() noexcept;

} // namespace engine::renderer
