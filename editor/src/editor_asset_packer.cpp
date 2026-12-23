// Implements finding the asset packer and its shader toolchain and
// building its command line, declared in editor_asset_packer.h.

#include "editor_asset_packer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "engine/content/asset_type_table.h"
#include "engine/core/app_content.h"
#include "engine/core/assertion.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/vfs.h"
#include "engine/engine_config.h"

namespace engine::editor {

namespace {

#if defined(_WIN32)
constexpr const char *kPackerName = "asset_packer.exe";
constexpr const char *kShaderCompilerName = "shaderc.exe";
#else
constexpr const char *kPackerName = "asset_packer";
constexpr const char *kShaderCompilerName = "shaderc";
#endif

/// The folder beside the packer that holds the shader compiler and the
/// bgfx headers a shader includes; the root CMakeLists.txt fills it.
constexpr const char *kShaderToolsFolder = "shader_tools";
/// The header every bgfx shader includes, so a folder without it is not
/// the one the compiler needs.
constexpr const char *kShaderHeaderName = "bgfx_shader.sh";

/// Writes "<folder>/<name>" to `out`. False when it does not fit whole.
bool join_path(const char *folder, const char *name, char *out,
               std::size_t size) noexcept {
  const int written = std::snprintf(out, size, "%s/%s", folder, name);
  return (written > 0) && (static_cast<std::size_t>(written) < size);
}

/// Writes the asset packer's path to `out`; "" and false when there is
/// none.
bool find_packer(char *out, std::size_t size) noexcept {
  if (!core::non_empty_env("ENGINE_ASSET_PACKER", out, size)) {
    return core::find_app_content_file(kPackerName, out, size);
  }
  if (core::os_file_exists(out)) {
    return true;
  }
  out[0] = '\0';
  return false;
}

/// Fills the toolchain of `tools`, whose packer is set. False when a part
/// of it is missing or a path to one does not fit.
bool find_toolchain(PackerTools *tools) noexcept {
  const std::string_view packer(tools->packer);
  // Up to and including the last separator; empty for a bare name, which
  // is a file in the working directory.
  const std::string_view folder =
      packer.substr(0U, packer.find_last_of("/\\") + 1U);
  const int written = std::snprintf(
      tools->shaderIncludes, sizeof(tools->shaderIncludes), "%.*s%s",
      static_cast<int>(folder.size()), folder.data(), kShaderToolsFolder);
  char header[kPackerPathBytes] = {};
  char sources[kPackerPathBytes] = {};
  return (written > 0) &&
         (static_cast<std::size_t>(written) < sizeof(tools->shaderIncludes)) &&
         join_path(tools->shaderIncludes, kShaderHeaderName, header,
                   sizeof(header)) &&
         core::os_file_exists(header) &&
         join_path(tools->shaderIncludes, kShaderCompilerName,
                   tools->shaderCompiler, sizeof(tools->shaderCompiler)) &&
         core::os_file_exists(tools->shaderCompiler) &&
         join_path(active_config().shaderRootPath, "bgfx", sources,
                   sizeof(sources)) &&
         core::vfs_resolve_os_path(sources, tools->engineShaders,
                                   sizeof(tools->engineShaders)) &&
         core::os_directory_exists(tools->engineShaders);
}

/// Whether `line`, a warning of the packer's, says what became of a file
/// its author wrote. A later run gives it no second time.
bool is_said_once(std::string_view line) noexcept {
  return line.starts_with("kept ") ||
         (line.find(" is the source's again: ") != std::string_view::npos);
}

} // namespace

bool find_packer_tools(PackerTools *out) noexcept {
  if (out == nullptr) {
    return false;
  }
  *out = PackerTools{};
  if (!find_packer(out->packer, sizeof(out->packer))) {
    return false;
  }
  if (!find_toolchain(out)) {
    out->shaderCompiler[0] = '\0';
    out->shaderIncludes[0] = '\0';
    out->engineShaders[0] = '\0';
  }
  return true;
}

bool cook_compiles_shaders(const char *sourcePath) noexcept {
  const content::AssetClassification classification =
      content::classify_asset_path(sourcePath);
  return classification.source &&
         (classification.tag == content::AssetTypeTag::Surface);
}

PackerCommand::PackerCommand(
    const PackerTools &tools,
    std::initializer_list<const char *> words) noexcept {
  ENGINE_ASSERT(words.size() <= kMaxWords);
  std::size_t count = 0U;
  argv_[count++] = tools.packer;
  for (const char *word : words) {
    argv_[count++] = word;
  }
  if (tools.can_compile_shaders()) {
    argv_[count++] = "--shaderc";
    argv_[count++] = tools.shaderCompiler;
    argv_[count++] = "--shader-include";
    argv_[count++] = tools.shaderIncludes;
    argv_[count++] = "--engine-shaders";
    argv_[count++] = tools.engineShaders;
  }
}

core::ProcessSpec PackerCommand::process() const noexcept {
  core::ProcessSpec spec{};
  spec.argv = argv_;
  spec.standardOutput = core::ProcessStream::Capture;
  spec.standardError = core::ProcessStream::Capture;
  spec.capture = core::ProcessCapture::End;
  return spec;
}

void keep_output_tail(const char *text, std::size_t length, char *out,
                      std::size_t size) noexcept {
  if ((text == nullptr) || (out == nullptr) || (size == 0U)) {
    return;
  }
  // The trailing newline goes first, so the search below for the start of
  // a line never settles on the end of the text.
  std::size_t end = length;
  while ((end > 0U) && ((text[end - 1U] == '\n') || (text[end - 1U] == '\r') ||
                        (text[end - 1U] == ' '))) {
    --end;
  }
  std::size_t start = (end > (size - 1U)) ? (end - (size - 1U)) : 0U;
  if (start > 0U) {
    const void *newline = std::memchr(text + start, '\n', end - start);
    if (newline != nullptr) {
      start =
          static_cast<std::size_t>(static_cast<const char *>(newline) - text) +
          1U;
    }
  }
  std::memcpy(out, text + start, end - start);
  out[end - start] = '\0';
}

void packer_failure_text(const char *output, const char *sourcePath, char *out,
                         std::size_t size) noexcept {
  constexpr std::string_view kMark = "error: ";
  constexpr std::string_view kBeforePath = ": ";
  const std::string_view text(output);
  // A compiler marks lines of its own the same way; the packer's comes last.
  const std::size_t mark = text.rfind(kMark);
  if (mark == std::string_view::npos) {
    std::snprintf(out, size, "%s", output);
    return;
  }
  const std::size_t start = mark + kMark.size();
  const std::size_t end = std::min(text.find('\n', mark), text.size());
  std::string_view reason = text.substr(start, end - start);
  if (reason.ends_with('\r')) {
    reason.remove_suffix(1U);
  }
  const std::string_view source(sourcePath);
  if (!source.empty() && reason.ends_with(source) &&
      reason.substr(0U, reason.size() - source.size()).ends_with(kBeforePath)) {
    reason.remove_suffix(source.size() + kBeforePath.size());
  }
  std::string_view before = text.substr(0U, mark);
  while (before.ends_with('\n') || before.ends_with('\r')) {
    before.remove_suffix(1U);
  }
  const std::string_view after = text.substr(end);
  std::snprintf(out, size, "%.*s%s%.*s%.*s", static_cast<int>(reason.size()),
                reason.data(), before.empty() ? "" : "\n",
                static_cast<int>(before.size()), before.data(),
                static_cast<int>(after.size()), after.data());
}

void log_packer_warnings(const char *text, std::size_t length,
                         const char *channel) noexcept {
  constexpr std::string_view kMark = "warning: ";
  std::string_view rest(text, length);
  std::size_t warnings = 0U;
  char message[kPackerPathBytes * 2U] = {};
  while (!rest.empty()) {
    const std::size_t end = rest.find('\n');
    std::string_view line = rest.substr(0U, end);
    rest.remove_prefix((end == std::string_view::npos) ? rest.size()
                                                       : (end + 1U));
    // The packer's standard output is buffered and its standard error is
    // not, so the first part of some other line can stand before the mark.
    const std::size_t mark = line.find(kMark);
    if (mark == std::string_view::npos) {
      continue;
    }
    line.remove_prefix(mark + kMark.size());
    if (!is_said_once(line)) {
      ++warnings;
      if (warnings > kLoggedPackerWarnings) {
        continue;
      }
    }
    if (line.ends_with('\r')) {
      line.remove_suffix(1U);
    }
    std::snprintf(message, sizeof(message), "%.*s",
                  static_cast<int>(line.size()), line.data());
    core::log_message(core::LogLevel::Warning, channel, message);
  }
  if (warnings > kLoggedPackerWarnings) {
    const std::size_t more = warnings - kLoggedPackerWarnings;
    std::snprintf(message, sizeof(message),
                  "%zu more warning%s from the asset packer", more,
                  (more == 1U) ? "" : "s");
    core::log_message(core::LogLevel::Warning, channel, message);
  }
}

} // namespace engine::editor
