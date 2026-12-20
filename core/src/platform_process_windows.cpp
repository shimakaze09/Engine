// Implements the child-process backend (platform_process_backend.h) over
// Win32. Each argument is quoted for the child's C runtime parser
// (quote_command_line_argument), so it arrives as the one argument it was,
// with no shell between. The child inherits only its own three standard
// handles, named in a handle list, so one child's pipe never leaks into a
// sibling started at the same time and holds its end open. A process with
// no console of its own -- the GUI editor -- starts a console child with
// no console window, so a cook does not flash one on screen.

#include "platform_process_backend.h"

#include "engine/core/command_line.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>
#include <new>

namespace engine::core::process_backend {

namespace {

/// The longest command line CreateProcess accepts, terminator included.
constexpr std::size_t kCommandLineChars = 32767U;

/// A started child: its process and the read end of its capture pipe.
struct WindowsChild final {
  HANDLE process = nullptr;
  HANDLE output = nullptr;
};

/// The handles a child is started with, all inheritable, and the parent's
/// end of the capture pipe; every one is this process's to close.
struct ChildHandles final {
  HANDLE input = nullptr;
  HANDLE output = nullptr;
  HANDLE error = nullptr;
  HANDLE captureRead = nullptr;
  HANDLE captureWrite = nullptr;
  HANDLE nullDevice = nullptr;

  ~ChildHandles() noexcept {
    for (HANDLE handle : {input, output, error, captureWrite, nullDevice}) {
      close(handle);
    }
    close(captureRead);
  }
  static void close(HANDLE handle) noexcept {
    if ((handle != nullptr) && (handle != INVALID_HANDLE_VALUE)) {
      static_cast<void>(CloseHandle(handle));
    }
  }
};

/// An inheritable duplicate of `handle`, or null.
HANDLE inheritable(HANDLE handle) noexcept {
  if ((handle == nullptr) || (handle == INVALID_HANDLE_VALUE)) {
    return nullptr;
  }
  HANDLE copy = nullptr;
  const HANDLE self = GetCurrentProcess();
  return DuplicateHandle(self, handle, self, &copy, 0, TRUE,
                         DUPLICATE_SAME_ACCESS)
             ? copy
             : nullptr;
}

/// The handle one of the child's output streams is given.
HANDLE stream_handle(ProcessStream stream, DWORD stdId,
                     const ChildHandles &handles) noexcept {
  switch (stream) {
  case ProcessStream::Capture:
    return inheritable(handles.captureWrite);
  case ProcessStream::Discard:
    return inheritable(handles.nullDevice);
  case ProcessStream::Inherit:
    break;
  }
  // A GUI process has no standard streams to hand over; the null device
  // stands in for them.
  HANDLE own = inheritable(GetStdHandle(stdId));
  return (own != nullptr) ? own : inheritable(handles.nullDevice);
}

/// Opens the null device and, when a stream is captured, the pipe, then
/// the three handles the child gets. False when any cannot be made.
bool open_handles(const ProcessSpec &spec, ChildHandles *handles) noexcept {
  SECURITY_ATTRIBUTES plain{};
  plain.nLength = sizeof(plain);
  handles->nullDevice =
      CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                  FILE_SHARE_READ | FILE_SHARE_WRITE, &plain, OPEN_EXISTING,
                  FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handles->nullDevice == INVALID_HANDLE_VALUE) {
    handles->nullDevice = nullptr;
    return false;
  }
  const bool captures = (spec.standardOutput == ProcessStream::Capture) ||
                        (spec.standardError == ProcessStream::Capture);
  if (captures &&
      !CreatePipe(&handles->captureRead, &handles->captureWrite, &plain, 0)) {
    return false;
  }
  handles->input = inheritable(handles->nullDevice);
  handles->output =
      stream_handle(spec.standardOutput, STD_OUTPUT_HANDLE, *handles);
  handles->error = stream_handle(spec.standardError, STD_ERROR_HANDLE, *handles);
  return (handles->input != nullptr) && (handles->output != nullptr) &&
         (handles->error != nullptr);
}

/// `argv` as one UTF-16 command line in `out`, each argument quoted.
bool build_command_line(const char *const *argv, wchar_t *out) noexcept {
  char *line = new (std::nothrow) char[kCommandLineChars];
  if (line == nullptr) {
    return false;
  }
  std::size_t used = 0U;
  bool ok = true;
  for (std::size_t i = 0U; ok && (argv[i] != nullptr); ++i) {
    if (i > 0U) {
      ok = (used + 1U) < kCommandLineChars;
      line[used++] = ok ? ' ' : '\0';
    }
    ok = ok && quote_command_line_argument(argv[i], line + used,
                                           kCommandLineChars - used);
    used += ok ? std::strlen(line + used) : 0U;
  }
  ok = ok && (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line, -1,
                                  out, static_cast<int>(kCommandLineChars)) >
              0);
  delete[] line;
  return ok;
}

/// A started process for `commandLine` with exactly `handles`' three
/// standard handles inheritable by it, or null.
HANDLE create(wchar_t *commandLine, const ChildHandles &handles) noexcept {
  HANDLE list[3] = {handles.input, handles.output, handles.error};
  SIZE_T bytes = 0U;
  static_cast<void>(InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes));
  auto *attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
      new (std::nothrow) unsigned char[bytes]);
  if ((attributes == nullptr) ||
      !InitializeProcThreadAttributeList(attributes, 1, 0, &bytes)) {
    delete[] reinterpret_cast<unsigned char *>(attributes);
    return nullptr;
  }
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = handles.input;
  startup.StartupInfo.hStdOutput = handles.output;
  startup.StartupInfo.hStdError = handles.error;
  startup.lpAttributeList = attributes;
  DWORD flags = CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT;
  if (GetConsoleWindow() == nullptr) {
    flags |= CREATE_NO_WINDOW;
  }
  PROCESS_INFORMATION started{};
  const bool ok =
      UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                list, sizeof(list), nullptr, nullptr) &&
      CreateProcessW(nullptr, commandLine, nullptr, nullptr, TRUE, flags,
                     nullptr, nullptr, &startup.StartupInfo, &started);
  DeleteProcThreadAttributeList(attributes);
  delete[] reinterpret_cast<unsigned char *>(attributes);
  if (!ok) {
    return nullptr;
  }
  static_cast<void>(CloseHandle(started.hThread));
  return started.hProcess;
}

} // namespace

void *spawn(const ProcessSpec &spec) noexcept {
  ChildHandles handles{};
  wchar_t *commandLine = new (std::nothrow) wchar_t[kCommandLineChars];
  auto *child = new (std::nothrow) WindowsChild{};
  HANDLE process = nullptr;
  if ((commandLine != nullptr) && (child != nullptr) &&
      open_handles(spec, &handles) &&
      build_command_line(spec.argv, commandLine)) {
    process = create(commandLine, handles);
  }
  delete[] commandLine;
  if (process == nullptr) {
    delete child;
    return nullptr;
  }
  child->process = process;
  child->output = handles.captureRead;
  handles.captureRead = nullptr;
  return child;
}

std::size_t read(void *child, char *out, std::size_t capacity) noexcept {
  const HANDLE pipe = static_cast<WindowsChild *>(child)->output;
  DWORD waiting = 0U;
  if ((pipe == nullptr) ||
      !PeekNamedPipe(pipe, nullptr, 0U, nullptr, &waiting, nullptr) ||
      (waiting == 0U)) {
    return 0U;
  }
  const DWORD want =
      static_cast<DWORD>((capacity < waiting) ? capacity : waiting);
  DWORD got = 0U;
  return ReadFile(pipe, out, want, &got, nullptr) ? got : 0U;
}

bool reap(void *child, bool block, int *exitCode) noexcept {
  const HANDLE process = static_cast<WindowsChild *>(child)->process;
  if (WaitForSingleObject(process, block ? INFINITE : 0U) != WAIT_OBJECT_0) {
    return false;
  }
  DWORD code = 1U;
  static_cast<void>(GetExitCodeProcess(process, &code));
  *exitCode = static_cast<int>(code);
  return true;
}

void terminate(void *child) noexcept {
  static_cast<void>(
      TerminateProcess(static_cast<WindowsChild *>(child)->process, 1U));
}

void release(void *child) noexcept {
  auto *owned = static_cast<WindowsChild *>(child);
  if (owned == nullptr) {
    return;
  }
  ChildHandles::close(owned->process);
  ChildHandles::close(owned->output);
  delete owned;
}

} // namespace engine::core::process_backend
