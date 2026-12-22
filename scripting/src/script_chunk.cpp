// Implements finding a script's file and loading its text as a chunk named
// by the path the script is asked for.

#include "script_chunk.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <share.h>
#endif

#include "engine/core/string_util.h"
#include "engine/core/vfs.h"
#include "engine/math/script_behaviours.h"

namespace engine::scripting {

namespace {

// Lua describes a chunk in LUA_IDSIZE bytes, its terminator included, and
// cuts the front off a longer name. cmake/patch_lua.cmake sets the size.
static_assert(LUA_IDSIZE > math::ScriptBehaviour::kMaxPathLength,
              "Lua must describe a script by its whole path");

/// A script's text as lua_load asks for it, one block at a time.
struct ScriptText final {
  std::FILE *file = nullptr;
  char block[4096] = {};
};

const char *next_block(lua_State * /*state*/, void *data,
                       std::size_t *size) noexcept {
  auto *text = static_cast<ScriptText *>(data);
  *size = std::fread(text->block, 1U, sizeof(text->block), text->file);
  return text->block;
}

/// Null, with the reason in errno, when the file cannot be opened.
std::FILE *open_script(const char *osPath) noexcept {
#ifdef _WIN32
  // fopen_s refuses a file another program has open to write, which an
  // editor saving the script does.
  return _fsopen(osPath, "rb", _SH_DENYNO);
#else
  return std::fopen(osPath, "rb");
#endif
}

/// Moves `file` past what Lua's own file loader skips: a UTF-8 byte order
/// mark, and a first line that starts with '#', which is there for a shell.
/// That line's end is kept, so the lines after it keep their numbers.
void skip_preamble(std::FILE *file) noexcept {
  constexpr unsigned char kMark[] = {0xEFU, 0xBBU, 0xBFU};
  unsigned char start[sizeof(kMark)] = {};
  if ((std::fread(start, 1U, sizeof(start), file) != sizeof(start)) ||
      (std::memcmp(start, kMark, sizeof(kMark)) != 0)) {
    std::rewind(file);
  }
  int next = std::getc(file);
  if (next == '#') {
    while ((next != '\n') && (next != EOF)) {
      next = std::getc(file);
    }
  }
  if (next != EOF) {
    static_cast<void>(std::ungetc(next, file));
  }
}

/// Raises that `action` on the script at `path` failed, with the reason
/// errno holds, as Lua's own file loader words it.
void raise_file_error(lua_State *state, const char *action,
                      const char *path) noexcept {
  // Pushes a failure value, "<path>: <reason>" and the error number.
  static_cast<void>(luaL_fileresult(state, 0, path));
  luaL_error(state, "cannot %s %s", action, lua_tostring(state, -2));
}

/// A byte of an OS path as script_is_file compares it.
char folded(char c) noexcept {
  return (c == '\\') ? '/' : core::ascii_lower(c);
}

} // namespace

bool resolve_script_os_path(const char *path, char *out,
                            std::size_t outCapacity) noexcept {
  if ((path == nullptr) || (out == nullptr) || (outCapacity == 0U)) {
    return false;
  }
  if (core::vfs_resolve_os_path(path, out, outCapacity)) {
    return true;
  }
  const std::size_t length = std::strlen(path);
  if (length >= outCapacity) {
    return false;
  }
  std::memcpy(out, path, length + 1U);
  return true;
}

bool script_is_file(const char *path, const char *osPath) noexcept {
  char resolved[kMaxScriptOsPath] = {};
  if ((osPath == nullptr) ||
      !resolve_script_os_path(path, resolved, sizeof(resolved))) {
    return false;
  }
  const char *cursor = resolved;
  while ((*cursor != '\0') && (folded(*cursor) == folded(*osPath))) {
    ++cursor;
    ++osPath;
  }
  return (*cursor == '\0') && (*osPath == '\0');
}

void load_script_chunk(lua_State *state, const char *path,
                       const char *osPath) noexcept {
  // '@' tells Lua the name is a file's. On the stack it outlives the load.
  const char *name = lua_pushfstring(state, "@%s", path);
  ScriptText text{};
  text.file = open_script(osPath);
  if (text.file == nullptr) {
    raise_file_error(state, "open", path);
    return;
  }
  // Nothing raises while the file is open: the jump would leave it open.
  skip_preamble(text.file);
  const int status = lua_load(state, &next_block, &text, name, "t");
  const bool readFailed = std::ferror(text.file) != 0;
  static_cast<void>(std::fclose(text.file));
  if (readFailed) {
    raise_file_error(state, "read", path);
    return;
  }
  if (status != LUA_OK) {
    lua_error(state);
    return;
  }
  lua_remove(state, -2);
}

} // namespace engine::scripting
