// Declares shader system types and APIs for the Engine renderer system.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/renderer/render_device.h"

namespace engine::renderer {

/// Opaque id of a linked shader program (0 = invalid).
struct ShaderProgramHandle final {
  std::uint32_t id = 0U;
  std::uint32_t generation = 0U;

  friend constexpr bool operator==(const ShaderProgramHandle &,
                                   const ShaderProgramHandle &) = default;
};

inline constexpr ShaderProgramHandle kInvalidShaderProgram{};

/// The stages of a program a define changes. A stage is cooked in, and
/// looked up by, only the defines that change it, so a define that names a
/// stage its source does not read asks for a binary no cook writes.
enum class ShaderStages : std::uint8_t {
  Vertex = 1U,
  Fragment = 2U,
  Both = 3U,
};

/// One preprocessor definition a shader variant is asked for with.
struct ShaderDefine final {
  const char *name = nullptr;
  const char *value = nullptr;
  ShaderStages stages = ShaderStages::Both;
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

/// Initializes the owning system for shader system.
bool initialize_shader_system() noexcept;
/// Shuts down the owning system for shader system.
void shutdown_shader_system() noexcept;

// Load and compile a shader program from VFS paths.  Returns
// kInvalidShaderProgram on failure (logs errors, keeps old program if
// reloading).
ShaderProgramHandle load_shader_program(const char *vertPath,
                                        const char *fragPath) noexcept;

/// Loads the compute program cooked from the source at VFS path
/// `computePath` (caps.compute), a program only dispatch runs; it reloads
/// with a recook as a draw program does. kInvalidShaderProgram, with the
/// reason logged, when the device has no compute or the cooked binary is
/// missing. Main thread.
ShaderProgramHandle load_compute_program(const char *computePath) noexcept;

/// Computes a stable key for a shader path pair and unordered define set.
ShaderVariantKey shader_variant_key(const ShaderVariantDesc &desc) noexcept;

/// Loads a shader variant and caches it under its key; the same variant
/// asked for again is the same program. Each stage loads the binary cooked
/// for the defines that change it. kInvalidShaderProgram, with an Error
/// naming the stage and where it was looked for, when that is missing: no
/// other variant stands in for it. Main thread.
ShaderProgramHandle load_shader_variant(
    const ShaderVariantDesc &desc) noexcept;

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

/// Follows the shader source at VFS path `from` to `to`, where it and its
/// cooked files were moved: every program loaded from it keeps its handle
/// and what it draws with, and check_shader_reload watches the files at
/// `to` from then on, so it links them once when they are not the ones it
/// linked (a rename cooked them again) and not when they only moved, their
/// modification times kept. A load of `to` is then that program. False,
/// with an Error logged and nothing changed, when a program was loaded
/// from `from` and `to` is longer than the shader system holds: it draws
/// as it did and follows no recook. Main thread; allocates nothing.
bool relocate_shader_source(const char *from, const char *to) noexcept;

/// Where one shader source moved, by VFS path. Neither may be null.
struct ShaderSourceMove final {
  const char *from = nullptr;
  const char *to = nullptr;
};

/// relocate_shader_source for `count` sources that all moved at once: each
/// program's sources are looked up once, so the programs of two that took one
/// another's names each follow their own. False when any was refused.
bool relocate_shader_sources(const ShaderSourceMove *moves,
                             std::size_t count) noexcept;

/// The folder beside a shader source that holds its cooked files.
inline constexpr const char *kCookedShaderFolder = "bgfx/cooked";
/// What follows a cooked surface's stem in the name of its index.
inline constexpr const char *kCookedSurfaceIndexSuffix = ".index";

/// Writes "<dir>/bgfx/cooked/<file>" for the source at `sourcePath`, a VFS
/// path or an OS one with either separator: the stem every cooked file of
/// that source shares, its binaries ("<stem>.<variant>.<profile>.bin")
/// and, for an authored surface, the cook's index. False when it does not
/// fit `capacity`. Cannot fail otherwise; allocates nothing.
bool cooked_shader_base_path(const char *sourcePath, char *out,
                             std::size_t capacity) noexcept;

/// Whether the shader source at VFS path `sourcePath` is cooked for the open
/// device: its binary without defines is there for the device's profile.
/// False with no device open, or one that names no profile. Logs nothing;
/// allocates nothing.
bool shader_is_cooked(const char *sourcePath) noexcept;

/// Writes the path of the index the cook of the authored surface at
/// `surfacePath` writes after every binary: the cook's primary output,
/// which its stamp sits beside. Fails as cooked_shader_base_path does.
bool cooked_surface_index_path(const char *surfacePath, char *out,
                               std::size_t capacity) noexcept;

/// Monotonic count of successful program (re)links. Caches that store
/// device program handles or resolved ShaderParams snapshot this and
/// re-resolve when it changes — a relink replaces the device program, so
/// every derived handle and parameter is stale afterwards.
std::uint64_t shader_reload_epoch() noexcept;

} // namespace engine::renderer
