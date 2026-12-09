// Windows implementation of the platform layer's OS services that do not
// use SDL: environment lookup, OS random bytes, process memory, parent
// console attach, the temp and save-base directories, and the no-op persist
// hook. CMake selects this file for Windows targets and platform_os_posix.cpp
// for every other target.

// rand_s (platform_random_bytes) is only declared when this is defined
// before the CRT headers.
#if !defined(_CRT_RAND_S)
#define _CRT_RAND_S
#endif

#include "engine/core/platform.h"

#include "engine/core/command_line.h"

#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <cstdlib>
#include <cstring>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// After windows.h, whose types it uses.
#include <psapi.h>

#include "platform_internal.h"

namespace engine::core {

namespace platform_detail {

/// Builds the requested runtime data for save base.
bool build_save_base(char *outBuffer, std::size_t bufferCapacity) noexcept {
  char value[kPlatformPathMax] = {};
  if (non_empty_env("APPDATA", value, sizeof(value))) {
    return copy_normalized_path(value, outBuffer, bufferCapacity);
  }
  if (non_empty_env("USERPROFILE", value, sizeof(value))) {
    if (!copy_normalized_path(value, outBuffer, bufferCapacity)) {
      return false;
    }
    return append_path_segment(outBuffer, bufferCapacity, "AppData") &&
           append_path_segment(outBuffer, bufferCapacity, "Roaming");
  }
  return false;
}

} // namespace platform_detail

using platform_detail::copy_normalized_path;
using platform_detail::kPlatformPathMax;
using platform_detail::validate_path_output;

namespace {

/// Arguments platform_run_in_place passes on, and the room for each once
/// quoted: a launcher passes a handful of flags and one path.
constexpr std::size_t kRunArgsMax = 16U;
constexpr std::size_t kRunArgBytes = kPlatformPathMax * 2U;

} // namespace

bool non_empty_env(const char *name, char *out, std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if ((name == nullptr) || (name[0] == '\0')) {
    return false;
  }
  // The API reports the length the value needs when the buffer is too
  // small, and 0 when the variable is unset; an empty value fits and
  // returns 0 too, which is the same answer here.
  const DWORD length =
      GetEnvironmentVariableA(name, out, static_cast<DWORD>(capacity));
  if ((length == 0U) || (length >= capacity)) {
    out[0] = '\0';
    return false;
  }
  return true;
}

bool platform_random_bytes(void *out, std::size_t size) noexcept {
  if (out == nullptr) {
    return false;
  }
  if (size == 0U) {
    return true;
  }
  auto *bytes = static_cast<unsigned char *>(out);

  // rand_s draws from the OS CSPRNG and needs no extra import library,
  // unlike BCryptGenRandom. It yields four bytes at a time.
  std::size_t written = 0U;
  while (written < size) {
    unsigned int value = 0U;
    if (rand_s(&value) != 0) {
      return false;
    }
    const std::size_t chunk =
        ((size - written) < sizeof(value)) ? (size - written) : sizeof(value);
    std::memcpy(bytes + written, &value, chunk);
    written += chunk;
  }
  return true;
}

std::size_t process_memory_bytes() noexcept {
  PROCESS_MEMORY_COUNTERS_EX pmc{};
  if (GetProcessMemoryInfo(GetCurrentProcess(),
                           reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pmc),
                           sizeof(pmc)) == 0) {
    return 0U;
  }
  return static_cast<std::size_t>(pmc.WorkingSetSize);
}

bool platform_attach_parent_console() noexcept {
  // A console-subsystem build already has one; only a GUI one attaches.
  if (GetConsoleWindow() != nullptr) {
    return false;
  }
  // A stream the parent redirected (a pipe, a file) already goes where the
  // parent wants it; pointing it at the console would lose it.
  const auto redirected = [](DWORD which) noexcept {
    const HANDLE handle = GetStdHandle(which);
    return (handle != nullptr) && (handle != INVALID_HANDLE_VALUE) &&
           (GetFileType(handle) != FILE_TYPE_UNKNOWN);
  };
  const bool outRedirected = redirected(STD_OUTPUT_HANDLE);
  const bool errRedirected = redirected(STD_ERROR_HANDLE);
  if (outRedirected && errRedirected) {
    return false;
  }
  if (AttachConsole(ATTACH_PARENT_PROCESS) == 0) {
    return false;
  }
  std::FILE *stream = nullptr;
  if (!outRedirected) {
    static_cast<void>(freopen_s(&stream, "CONOUT$", "w", stdout));
  }
  if (!errRedirected) {
    static_cast<void>(freopen_s(&stream, "CONOUT$", "w", stderr));
  }
  return true;
}

bool platform_persist_after_write(const char *path) noexcept {
  static_cast<void>(path);
  return false;
}

bool platform_get_temp_dir(char *outBuffer,
                           std::size_t bufferCapacity) noexcept {
  if (!validate_path_output(outBuffer, bufferCapacity)) {
    return false;
  }

  char tempPath[kPlatformPathMax] = {};
  const DWORD length =
      GetTempPathA(static_cast<DWORD>(sizeof(tempPath)), tempPath);
  if ((length == 0U) || (length >= sizeof(tempPath))) {
    return false;
  }
  return copy_normalized_path(tempPath, outBuffer, bufferCapacity);
}

std::FILE *platform_claim_stdout() noexcept {
  const int out = _fileno(stdout);
  const int err = _fileno(stderr);
  // A GUI-subsystem process started with no redirection has no stdout.
  if ((out < 0) || (err < 0)) {
    return nullptr;
  }
  static_cast<void>(std::fflush(stdout));
  const int protocol = _dup(out);
  if (protocol < 0) {
    return nullptr;
  }
  if (_dup2(err, out) != 0) {
    static_cast<void>(_close(protocol));
    return nullptr;
  }
  // Binary: a protocol line ends in \n alone, as MCP's stdio transport
  // expects, not in the \r\n a text-mode stream would write.
  static_cast<void>(_setmode(protocol, _O_BINARY));
  std::FILE *stream = _fdopen(protocol, "wb");
  if (stream == nullptr) {
    static_cast<void>(_dup2(protocol, out));
    static_cast<void>(_close(protocol));
    return nullptr;
  }
  // Code that writes through the Win32 handle rather than the C runtime
  // follows stdout to stderr too.
  static_cast<void>(
      SetStdHandle(STD_OUTPUT_HANDLE, GetStdHandle(STD_ERROR_HANDLE)));
  return stream;
}

int platform_run_in_place(const char *path,
                          const char *const *argv) noexcept {
  if ((path == nullptr) || (argv == nullptr)) {
    return -1;
  }
  // _spawnv joins its arguments with spaces and quotes none of them, so a
  // path with a space in it would reach the child split in two.
  static char quoted[kRunArgsMax][kRunArgBytes];
  const char *args[kRunArgsMax + 1U] = {};
  std::size_t count = 0U;
  for (; argv[count] != nullptr; ++count) {
    if ((count == kRunArgsMax) ||
        !quote_command_line_argument(argv[count], quoted[count],
                                     kRunArgBytes)) {
      return -1;
    }
    args[count] = quoted[count];
  }
  static_cast<void>(std::fflush(stdout));
  // The child inherits this process's standard handles; waiting for it
  // keeps the launcher's exit code the child's, as an exec would.
  const intptr_t code = _spawnv(_P_WAIT, path, args);
  return (code < 0) ? -1 : static_cast<int>(code);
}

StdinRead platform_read_stdin(char *out, std::size_t capacity,
                              std::size_t *outSize) noexcept {
  if (outSize != nullptr) {
    *outSize = 0U;
  }
  if ((out == nullptr) || (capacity == 0U) || (outSize == nullptr)) {
    return StdinRead::Closed;
  }
  const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
  if ((input == nullptr) || (input == INVALID_HANDLE_VALUE)) {
    return StdinRead::Closed;
  }
  DWORD toRead = (capacity > 0xFFFFFFFFULL) ? 0xFFFFFFFFUL
                                            : static_cast<DWORD>(capacity);
  const DWORD type = GetFileType(input);
  if (type == FILE_TYPE_PIPE) {
    // A pipe would block ReadFile until the harness writes, so read only
    // what is already there. PeekNamedPipe fails once the writer closed.
    DWORD available = 0U;
    if (!PeekNamedPipe(input, nullptr, 0U, nullptr, &available, nullptr)) {
      return StdinRead::Closed;
    }
    if (available == 0U) {
      return StdinRead::Empty;
    }
    toRead = (available < toRead) ? available : toRead;
  } else if (type != FILE_TYPE_DISK) {
    return StdinRead::Closed;
  }
  DWORD got = 0U;
  if (!ReadFile(input, out, toRead, &got, nullptr) || (got == 0U)) {
    return StdinRead::Closed;
  }
  *outSize = static_cast<std::size_t>(got);
  return StdinRead::Data;
}

} // namespace engine::core
