// Declares how the editor finds the asset packer and builds its command
// line. A reimport, a move and a rename all run it through here, so each
// gives it the same tools: the packer shipped beside the editor, the
// shader compiler shipped beside that packer, and the engine's shader
// sources, which the cook of a surface compiles its fragment into.

#pragma once

#include <cstddef>
#include <initializer_list>

#include "engine/core/process.h"

namespace engine::editor {

/// Longest path of a tool or of a folder it reads, terminator included.
inline constexpr std::size_t kPackerPathBytes = 512U;

/// The asset packer, and what it compiles a surface's shaders with.
struct PackerTools final {
  char packer[kPackerPathBytes] = {};
  /// bgfx's shader compiler. It and the two folders below are all set or,
  /// when any is missing, all empty.
  char shaderCompiler[kPackerPathBytes] = {};
  /// The folder of the bgfx headers a shader includes.
  char shaderIncludes[kPackerPathBytes] = {};
  /// The folder of the engine's shader sources.
  char engineShaders[kPackerPathBytes] = {};

  /// Whether the packer can cook a source that compiles shaders.
  bool can_compile_shaders() const noexcept {
    return shaderCompiler[0] != '\0';
  }
};

/// What an author reads when there is no packer to run.
inline constexpr const char *kNoPackerText =
    "no asset packer beside the editor, nor where ENGINE_ASSET_PACKER names "
    "one";
/// What an author reads when a surface has no shader compiler to cook it.
inline constexpr const char *kNoShaderCompilerText =
    "a surface needs the shader compiler, and there is none beside the asset "
    "packer; build the engine with ENGINE_BGFX_SHADERC=ON";

/// Finds the packer: the file the ENGINE_ASSET_PACKER environment variable
/// names when it is set, else the one shipped beside the editor
/// (core::find_app_content_file). Then its toolchain: shader_tools/ in the
/// packer's own folder, where the build puts the compiler and the bgfx
/// headers, and bgfx/ under EngineConfig::shaderRootPath. False, `out`
/// empty, when there is no packer; an engine built without the shader
/// compiler has a packer and no toolchain. Reads the filesystem.
bool find_packer_tools(PackerTools *out) noexcept;

/// Whether cooking the source at `sourcePath` compiles shaders, and so
/// needs PackerTools::can_compile_shaders: a surface's does.
bool cook_compiles_shaders(const char *sourcePath) noexcept;

/// The command line of one packer run. It points into the tools and the
/// words given, which must outlive the process's start.
class PackerCommand final {
public:
  /// `tools`' packer given `words` in order, then the toolchain when there
  /// is one: the packer uses it for a surface and ignores it for any other
  /// source. At most kMaxWords words.
  PackerCommand(const PackerTools &tools,
                std::initializer_list<const char *> words) noexcept;

  /// The process to start, with both output streams captured and the end
  /// of them kept, where the packer says why it failed: a shader compiler
  /// can print more than the capture holds first.
  core::ProcessSpec process() const noexcept;

  static constexpr std::size_t kMaxWords = 5U;

private:
  /// The packer, the words, three toolchain flags with their values and
  /// the terminating null.
  const char *argv_[1U + kMaxWords + 6U + 1U] = {};
};

/// Copies the last bytes of `text`, what the packer printed, that fit
/// `out`, from a line start when it is cut and without the trailing
/// newline: where the packer says why it failed.
void keep_output_tail(const char *text, std::size_t length, char *out,
                      std::size_t size) noexcept;

/// Writes to `out`, for a line that already names the source at `sourcePath`,
/// what a run of the packer that failed printed, `output`: first the reason,
/// which is the last line the packer marks as an error, without the mark and
/// without the source's path at its end; then the other lines in their order,
/// such as a shader compiler's. `output` as it is when no line is marked. What
/// does not fit `size` is cut.
void packer_failure_text(const char *output, const char *sourcePath, char *out,
                         std::size_t size) noexcept;

/// How many warnings of one packer run are logged each by itself, those
/// about a file its author wrote aside.
inline constexpr std::size_t kLoggedPackerWarnings = 16U;

/// Logs, on `channel`, each line of the `length` bytes at `text`, what a
/// run that did its work printed, that the packer marks as a warning: what
/// it did other than the author may expect, such as keeping a material
/// they changed or leaving out a mesh it could not read. Each about a file
/// its author wrote is logged, however many there are, since the packer
/// gives it only once; past kLoggedPackerWarnings of the others, the log
/// says how many more there are.
void log_packer_warnings(const char *text, std::size_t length,
                         const char *channel) noexcept;

} // namespace engine::editor
