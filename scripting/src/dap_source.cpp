// Implements the debug server's translation between a script's path on
// disk and its chunk's name.

#include "dap_source.h"

#include "script_chunk.h"

#include "engine/core/json.h"
#include "engine/core/logging.h"

namespace engine::scripting {

bool read_client_source(const core::JsonParser &parser,
                        const core::JsonValue &args, char *out,
                        std::size_t capacity) noexcept {
  out[0] = '\0';
  const core::JsonValue *source = parser.get_object_field(args, "source");
  const core::JsonValue *path =
      (source != nullptr) ? parser.get_object_field(*source, "path") : nullptr;
  if (path == nullptr) {
    return false;
  }
  if (!parser.copy_string_strict(*path, out, capacity)) {
    core::log_message(core::LogLevel::Warning, "dap",
                      "breakpoints refused: their file's path is not text "
                      "that fits");
    return false;
  }
  return true;
}

void write_client_source(core::JsonWriter &writer,
                         const char *chunkName) noexcept {
  const char *name = (chunkName != nullptr) ? chunkName : "?";
  char osPath[kMaxScriptOsPath] = {};
  const bool fromFile =
      (name[0] == '@') &&
      resolve_script_os_path(name + 1, osPath, sizeof(osPath));
  writer.write_key("source");
  writer.begin_object();
  writer.write_string("path", fromFile ? osPath : name);
  writer.end_object();
}

} // namespace engine::scripting
