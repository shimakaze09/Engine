// Declares platform types and APIs for the Engine core engine.

#pragma once

#include <cstddef>
#include <cstdio>
#include <cstdint>

namespace engine::core {

/// Gamepads the platform keeps open and the input layer tracks at once;
/// a controller announced past this many is logged and ignored.
inline constexpr int kMaxGamepads = 4;

// Configuration for window creation.
struct PlatformConfig final {
  int width = 1280;
  int height = 720;
  const char *title = "engine";
  // Hidden window on SDL's dummy video driver, so bootstrap completes on a
  // machine with no display; the render device then stays on the null
  // backend. A visible window is created without an OpenGL context: the
  // render backend owns its device and swapchain and reads the native
  // handles below.
  bool headless = false;
};

/// The platform a build targets.
enum class PlatformId : std::uint8_t {
  Windows,
  Linux,
  MacOS,
  Web,
  IOS,
  Android
};

/// What the running platform offers. Callers read this rather than test
/// build macros or infer a capability from a null handle. Every field but
/// hasWindow is fixed per platform (platform_caps_for); hasWindow is the
/// running state.
struct PlatformCaps final {
  PlatformId id = PlatformId::Linux;
  /// A native window a GPU backend can present to. False before the
  /// platform initializes, after it shuts down, and when headless.
  bool hasWindow = false;
  /// The OS drives frames through a callback (the browser's animation
  /// frame, iOS's display link), so the engine must not run its own loop.
  bool ownsMainLoop = false;
  /// Worker threads can be created (on the web, from the page's prewarmed
  /// pool, whose size the build fixes).
  bool hasThreads = true;
  /// Audio stays silent until the user's first gesture (browser
  /// autoplay policy), so the audio device starts or resumes then.
  bool needsAudioUnlock = false;
  /// The main thread may wait: false where blocking it freezes the page
  /// or gets the app killed by a watchdog.
  bool mainThreadMayBlock = true;
  /// Touch is the primary pointer, so UI and input default to it.
  bool touchPrimary = false;
};

/// The fixed capabilities of `id`, with hasWindow false. Pure, so every
/// platform's row is testable on any host.
PlatformCaps platform_caps_for(PlatformId id) noexcept;

/// The running platform's capabilities; valid at any time.
PlatformCaps platform_caps() noexcept;

/// What kind of native window a NativeWindow describes.
enum class NativeWindowKind : std::uint8_t {
  None,
  Win32,
  Cocoa,
  X11,
  Wayland,
  WebCanvas,
  UIKit,
  Android,
};

/// The OS handles behind the platform window, tagged with their kind so a
/// render backend never guesses how to read them (the shape of Rust's
/// raw-window-handle).
struct NativeWindow final {
  NativeWindowKind kind = NativeWindowKind::None;
  /// HWND, NSWindow*, wl_surface*, UIWindow*, ANativeWindow*, or the
  /// canvas's CSS selector string; null for X11 and None.
  void *window = nullptr;
  /// The X11 window id; 0 for every other kind.
  std::uint64_t x11Window = 0U;
  /// The display connection: X11 Display* or wl_display*; null elsewhere.
  void *display = nullptr;
};

/// Nanoseconds on the monotonic clock PlatformEvent::timestampNs is read
/// from, so a caller can place an event in time relative to now.
std::uint64_t platform_ticks_ns() noexcept;

/// Initializes the owning system for platform.
bool initialize_platform() noexcept;
/// Initializes the owning system for platform.
bool initialize_platform(const PlatformConfig &config) noexcept;
/// Shuts down the owning system for platform.
void shutdown_platform() noexcept;
/// One frame of a run loop; false ends the loop.
using PlatformFrameFn = bool (*)(void *context) noexcept;
/// Called once, after the last frame.
using PlatformLoopEndFn = void (*)(void *context) noexcept;

/// Runs `frame` until it returns false, then calls `end` once. Where the
/// OS owns the main loop (PlatformCaps::ownsMainLoop) the frames run from
/// its callback and this call never returns, so everything `frame` and
/// `end` touch must outlive the caller's stack. Elsewhere the loop runs
/// here and the call returns after `end`.
void platform_run_loop(PlatformFrameFn frame, PlatformLoopEndFn end,
                       void *context) noexcept;

/// What a non-blocking read of standard input found.
enum class StdinRead : std::uint8_t {
  Data,   ///< Bytes were read.
  Empty,  ///< Nothing is waiting now; the writer is still connected.
  Closed, ///< The writer closed it, or there is no standard input to read.
};

/// Reads what standard input holds now, up to `capacity` bytes, into
/// `out`, without waiting, and sets `*outSize` to the bytes read (0 unless
/// Data). Standard input is a pipe or a file when an agent harness drives
/// the engine (decision 0027). A console, or no standard input at all,
/// reads as Closed. Main thread; allocates nothing.
StdinRead platform_read_stdin(char *out, std::size_t capacity,
                              std::size_t *outSize) noexcept;

/// Sets standard output aside for a protocol: returns a stream writing
/// where stdout went, and points stdout -- the C stream, the descriptor
/// and, on Windows, the process's handle -- at stderr. Every later write to
/// stdout, the engine's or a library's (bgfx's debug output writes there),
/// then lands on stderr and cannot corrupt the protocol. The caller owns
/// the stream and closes it. Null, with nothing changed, where there is no
/// stdout to set aside or the platform cannot redirect it (the web). Main
/// thread, before anything else runs.
std::FILE *platform_claim_stdout() noexcept;

/// Runs the program at `path` with `argv` (null-terminated, argv[0]
/// first) in this process's place, with this process's standard input,
/// output and error. On POSIX the program replaces this one, so the call
/// returns only when it could not start. On Windows this process waits for
/// it and sets `*exitCode` to its exit code, which a crash makes negative.
/// False when it could not start, or on Windows when the quoted command
/// line is longer than Windows accepts. For a launcher, such as the MCP
/// relay starting a headless player.
bool platform_run_in_place(const char *path, const char *const *argv,
                           int *exitCode) noexcept;

/// Returns whether is platform running.
bool is_platform_running() noexcept;
/// Requests the platform loop to exit after the current frame.
void request_platform_quit() noexcept;
/// Queues a key going down or up as if the keyboard sent it, so the next
/// frame's input stage reads it as it reads a real press: how an agent or
/// a test plays the game through its production input path. `scancode`
/// is a KeyScancode (input.h). False when the scancode is outside the
/// keyboard's range or the event queue refuses the event. Main thread,
/// with the platform initialized.
bool platform_push_key(int scancode, bool down) noexcept;

/// What one simulated pointer step does at its point.
enum class PointerAction : std::uint8_t {
  Move,       ///< Goes there and nothing else.
  ButtonDown, ///< Goes there and presses `button`.
  ButtonUp,   ///< Goes there and releases `button`.
  Wheel,      ///< Goes there and turns the wheel by `wheel`.
};

/// One step of a simulated pointer.
struct PointerStep final {
  PointerAction action = PointerAction::Move;
  /// The point, in pixels of the presented frame from its top left, as a
  /// screenshot of the window shows it.
  float x = 0.0F;
  float y = 0.0F;
  /// 0 left, 1 middle, 2 right, as PlatformEvent numbers them.
  int button = 0;
  /// Notches; positive scrolls up.
  float wheel = 0.0F;
};

/// Most pointer steps that can wait at once.
inline constexpr std::size_t kMaxPointerSteps = 64U;

/// Queues `count` pointer steps to reach the engine as a mouse's events,
/// one step each time the event queue is drained, which a run does once a
/// frame: a press and its release land on frames of their own, as a
/// person's do. The mouse itself stays where it is, and moving it takes the
/// pointer back. False, with nothing queued, without a window, when the
/// steps do not all fit, or when one names a point that is not finite or a
/// button a mouse does not have. Main thread, with the platform
/// initialized; allocates nothing.
bool platform_push_pointer(const PointerStep *steps,
                           std::size_t count) noexcept;

/// How many queued pointer steps have not reached the engine yet. Main
/// thread.
std::size_t platform_pointer_steps_left() noexcept;

/// Most keys one simulated chord holds at once.
inline constexpr std::size_t kMaxChordKeys = 8U;

/// Queues the `count` keys `scancodes` names (KeyScancode, input.h) going
/// down in order, then coming up in reverse, as a person presses a shortcut
/// with the window in front: a modifier counts as held for the keys after
/// it. platform_push_key's events name no window, so only the game's input
/// reads them; these reach the editor's controls as well. False, with
/// nothing queued, without a window, for no keys or more than
/// kMaxChordKeys, or for a scancode outside the keyboard's range; false too
/// when the event queue is full. Main thread, with the platform
/// initialized; allocates nothing.
bool platform_press_keys(const int *scancodes, std::size_t count) noexcept;

/// Most bytes of UTF-8 one platform_type_text takes.
inline constexpr std::size_t kMaxTypedBytes = 511U;

/// Hands `text` (UTF-8) to the window as typed, all of it the next time the
/// event queue is drained; the field that has the keyboard takes it. False,
/// with nothing queued, without a window, while earlier text waits, or for
/// text that is empty, not UTF-8 or longer than kMaxTypedBytes. Main
/// thread, with the platform initialized; allocates nothing.
bool platform_type_text(const char *text) noexcept;

/// Drawable size in pixels (may differ from window size on HiDPI).
void render_drawable_size(int *outWidth, int *outHeight) noexcept;
/// Copies the environment variable's value into `out`; false, with `out`
/// emptied, when the variable is unset or empty, or the value does not
/// fit `capacity` whole. The caller owns the bytes, so two lookups on
/// one thread never alias (the Windows path reads through the Win32
/// API, avoiding the CRT getenv deprecation).
bool non_empty_env(const char *name, char *out, std::size_t capacity) noexcept;

/// Fills `out` with `size` bytes from the OS entropy source; false with
/// `out` untouched when the platform refuses. Cold path only — it may
/// open a device file — and intended for generating a persistent
/// identity in an explicit transaction, never per frame and never on a
/// deterministic read or cook path.
bool platform_random_bytes(void *out, std::size_t size) noexcept;

// ----- Gamepad devices -------------------------------------------------------
// The platform owns the OS-level gamepad subsystem and the open device
// handles: SDL announces a controller and delivers its button and axis
// events only for devices that were opened, so the input layer asks the
// platform to open a device on its hotplug arrival and to close it on
// removal. Device identity is the instance id the arrival event carries.

/// True when the gamepad subsystem initialized with the platform; false
/// when it is unavailable (then no device is ever opened and the input
/// layer sees only synthetic events).
bool platform_gamepads_available() noexcept;
/// Opens the device behind an instance id so its events are delivered;
/// a failure (subsystem unavailable, table full, device refused) is logged
/// and leaves the device closed. Idempotent for an already open id.
void platform_open_gamepad(std::uint32_t instanceId) noexcept;
/// Closes the device behind an instance id; a no-op for an unknown id.
void platform_close_gamepad(std::uint32_t instanceId) noexcept;

// ----- Window ----------------------------------------------------------------

/// The window's content scale, for sizing UI to the display: 1.0 at the
/// platform's reference density, 2.0 on a typical HiDPI laptop. 1.0 when
/// there is no window or the platform cannot tell, so a caller can
/// multiply by it unconditionally.
float platform_display_scale() noexcept;

/// The display scale with the window's pixel density divided out: what a
/// UI laid out in window units should scale by. On a Retina Mac the
/// display scale is 2 because the backbuffer has two pixels per window
/// unit, and a renderer drawing at framebuffer size already applies that;
/// the content scale is 1. On Windows at 150% the window units are
/// pixels, so both are 1.5. 1.0 when there is no window.
float platform_content_scale() noexcept;

/// content scale = display scale / pixel density, with 1.0 for either
/// factor when it is not positive. The arithmetic behind
/// platform_content_scale, so every platform's case is testable anywhere.
float content_scale_for(float displayScale, float pixelDensity) noexcept;
/// Sets the window's title. False when there is no window or the platform
/// refuses; the title is copied, so the caller's buffer need not outlive
/// the call.
bool platform_set_window_title(const char *title) noexcept;

/// Presented frames after which the window is shown. The window is created
/// hidden: before its second present it is still being resized to the
/// stored layout and its swapchain holds images nothing has drawn, which a
/// visible window shows as a flash of garbage. The first frame is
/// not enough, because ImGui hides windows created that frame and the
/// swapchain is reset to the final size only after it.
inline constexpr int kPresentsBeforeWindowShown = 2;

/// Counts one presented frame and shows the window once
/// kPresentsBeforeWindowShown have been presented. Idempotent past that; a
/// headless window stays hidden but is counted the same way. A frame
/// presented to the splash (platform_begin_splash) is not counted; the
/// first shows the splash.
void platform_note_frame_presented() noexcept;

/// Makes the window a splash while a run opens, as Unity's and Unreal's
/// editors show one before their main window: borderless, not resizable,
/// `width` x `height` in the display's own scale and centred. Its first
/// presented frame shows it (platform_note_frame_presented), so it is never
/// on screen empty, and its frames do not count toward revealing the
/// window. False, and nothing changes, once the window has been revealed or
/// is a splash already, without a window, or for a size that is not
/// positive. A headless window becomes a splash without showing. Main
/// thread.
bool platform_begin_splash(int width, int height) noexcept;

/// Whether the window is a splash now. Main thread.
bool platform_splash_shown() noexcept;

/// Ends the splash: hides the window and gives it back the size (applied
/// as platform_apply_window_geometry applies one), the border and the
/// resizing it had, for the next kPresentsBeforeWindowShown presents to
/// reveal as the main window, or for a stored geometry to be applied to
/// first. A frame the app took over while the splash was shown
/// (platform_set_custom_frame) stays the app's. Resize events the splash
/// queued are dropped, so they never read as the window's size. Nothing
/// when no splash is shown. Main thread.
void platform_end_splash() noexcept;

/// True once the window has been shown (or, headless, would have been).
/// Reset when the platform shuts down.
bool platform_window_revealed() noexcept;

// ----- Mouse capture ---------------------------------------------------------

/// Holds the mouse for a drag that turns or moves a camera, as Unreal's
/// and Godot's viewports do: the cursor is hidden and motion keeps
/// arriving as relative deltas (PlatformEvent::deltaX/deltaY) at the
/// screen edge, where an uncaptured cursor stops. True when the mouse is
/// held; false, with the drag left to work uncaptured, when the platform
/// refuses -- a browser that denies pointer lock, a window without focus.
/// The first refusal is logged, the rest are not. Headless there is no
/// cursor, so the capture is only recorded. Main thread only.
bool platform_begin_mouse_capture() noexcept;

/// Lets the mouse go and puts the cursor at (x, y) in window units, where
/// the drag began, so it reappears where the author left it. Harmless
/// when nothing is held. The platform also lets go by itself when the
/// window loses focus and when it shuts down, so a capture never
/// outlives the window's attention. Main thread only.
void platform_end_mouse_capture(float x, float y) noexcept;

/// True while platform_begin_mouse_capture holds the mouse.
bool platform_mouse_captured() noexcept;

/// How a game wants the cursor, as Unity's CursorLockMode with
/// Cursor.visible and Godot's Input.MouseMode have it.
enum class CursorMode : std::uint8_t {
  Visible,  ///< Shown and free to leave the window.
  Hidden,   ///< Free, but not drawn over the window.
  Confined, ///< Shown, and kept inside the window.
  Captured, ///< Hidden and held, motion arriving as relative deltas.
};

/// Puts the cursor in the main window into `mode`. The platform returns it
/// to Visible by itself when the window loses focus and when it shuts
/// down; whoever set the mode applies it again when focus returns. False,
/// with the cursor left Visible and the first refusal logged, when the
/// platform refuses (a browser that denies pointer lock) or there is no
/// window. Headless there is no cursor, so the mode is only recorded. A
/// camera-drag capture keeps relative motion on whatever the mode. Main
/// thread only.
bool platform_set_cursor_mode(CursorMode mode) noexcept;

/// The mode the cursor is in: the last one platform_set_cursor_mode
/// applied, or Visible once focus loss or shutdown let it go.
CursorMode platform_cursor_mode() noexcept;

/// True while the main window has input focus, followed through the focus
/// events the pump delivers. False with no window.
bool platform_window_focused() noexcept;

/// The main window's size in window units and whether it is maximized.
/// While maximized the size is the one it restores to, so a layout saved
/// maximized still knows its normal size.
struct WindowGeometry final {
  int width = 0;
  int height = 0;
  bool maximized = false;
};

/// Smallest window a restored geometry opens at, in window units.
inline constexpr int kMinRestoredWindowWidth = 640;
inline constexpr int kMinRestoredWindowHeight = 360;

/// The window's current geometry. False when there is no window.
bool platform_window_geometry(WindowGeometry *outGeometry) noexcept;

/// Reopens the window at a stored geometry: the size fitted to the usable
/// area of the display the window is on (fit_window_geometry), the window
/// centred, then maximized if it was. Returns once the window system has
/// applied the geometry, or when SDL's bounded wait on an asynchronous one
/// (X11, Wayland) runs out, which is logged. The next frame then begins at
/// the new size. False when there is no window, the geometry has no size,
/// or the platform refuses.
bool platform_apply_window_geometry(const WindowGeometry &geometry) noexcept;

/// A stored geometry fitted to a display's usable area: each side at least
/// the minimum restored size and at most the usable size, so a layout
/// saved on a larger monitor never opens past the edges of a smaller one.
/// A non-positive usable side leaves that side unbounded above.
WindowGeometry fit_window_geometry(const WindowGeometry &stored,
                                   int usableWidth, int usableHeight) noexcept;

// ----- File dialogs ----------------------------------------------------------

/// Open and Save pick a file; Folder picks a directory and takes no
/// filters.
enum class FileDialogKind : std::uint8_t { Open, Save, Folder };

/// One entry in a dialog's file-type list: a display name and a
/// semicolon-separated list of extensions without dots ("scene",
/// "png;jpg"). Read after the call returns, until the dialog closes, so
/// both strings must outlive it -- in practice, string literals.
struct FileDialogFilter final {
  const char *name = nullptr;
  const char *pattern = nullptr;
};

/// Filters one dialog can carry.
inline constexpr int kMaxFileDialogFilters = 4;

/// Names one dialog request. Zero is never a live ticket.
using FileDialogTicket = std::uint32_t;
inline constexpr FileDialogTicket kNoFileDialog = 0U;

/// Dialogs that can be outstanding at once. A dialog stays outstanding
/// until the OS closes it, even when its requester has abandoned it, so
/// the table has room for a few such stragglers.
inline constexpr int kMaxPendingFileDialogs = 4;
/// Longest path, terminator included, a dialog result carries.
inline constexpr std::size_t kMaxFileDialogPathLength = 1024U;

enum class FileDialogOutcome : std::uint8_t {
  Chosen,
  Cancelled,
  /// The native dialog failed; the platform logged why.
  Failed,
  /// The user chose a path longer than kMaxFileDialogPathLength. It is
  /// refused rather than cut, because a cut path names a different file.
  PathTooLong,
};

/// One dialog's result, owned by the caller once taken.
struct FileDialogResult final {
  FileDialogTicket ticket = kNoFileDialog;
  FileDialogOutcome outcome = FileDialogOutcome::Cancelled;
  /// The chosen path when outcome is Chosen, otherwise empty. Separators
  /// are '/' on every platform and a trailing one is dropped, as in
  /// platform_get_app_dir.
  char path[kMaxFileDialogPathLength] = {};
};

enum class FileDialogPoll : std::uint8_t {
  /// The dialog is still open.
  Pending,
  /// The result was copied out and the ticket is spent.
  Ready,
  /// Not a live ticket: never issued, already taken, or abandoned.
  Unknown,
};

/// Shows a native open, save or folder dialog parented to the platform
/// window, starting at `defaultLocation` (may be null), and returns its
/// ticket. kNoFileDialog means no dialog was shown: no window, a bad filter
/// list (a folder dialog takes none), or every slot is held by a dialog
/// that has not closed. The refusal is logged. Main thread only.
///
/// The OS answers on a thread of its choosing (a portal worker on Linux).
/// The platform keeps the answer until the requester takes it with
/// platform_take_file_dialog_result, so the requester only ever sees a
/// result on the main thread.
FileDialogTicket
platform_request_file_dialog(FileDialogKind kind,
                             const FileDialogFilter *filters, int filterCount,
                             const char *defaultLocation) noexcept;

/// Copies out and spends the ticket's result once the dialog has closed.
/// Main thread only.
FileDialogPoll platform_take_file_dialog_result(FileDialogTicket ticket,
                                                FileDialogResult *out) noexcept;

/// Gives up a ticket: its result, whenever it arrives, is dropped, and
/// its slot is freed once the OS has closed the dialog. No platform
/// promises a synchronous cancel, so the dialog itself stays open.
/// Harmless on a ticket that is not live. Main thread only.
void platform_abandon_file_dialog(FileDialogTicket ticket) noexcept;

/// Headless automation and tests: while enabled, requests take a slot and
/// a ticket but show nothing and need no window. Each is then answered
/// with platform_answer_scripted_file_dialog. Main thread only.
void platform_set_scripted_file_dialogs(bool enabled) noexcept;

/// Answers a scripted request as the OS would: a path is the user's
/// choice, null is a cancel. It goes through the same delivery as a
/// native answer, so it may be called from any thread. False when the
/// ticket is not an unanswered scripted request.
bool platform_answer_scripted_file_dialog(FileDialogTicket ticket,
                                          const char *path) noexcept;

/// The platform window's native handles for a render backend; kind None
/// when headless, before initialization and after shutdown.
NativeWindow platform_native_window() noexcept;
/// Resident memory of the process in bytes (0 when unsupported).
std::size_t process_memory_bytes() noexcept;

/// Windows: a windowed (GUI-subsystem) build has no console of its own.
/// When the process was started from a terminal, attaches to it and points
/// stdout and stderr there, so a run from a shell still prints, as Godot
/// does; started from Explorer, there is no terminal and nothing changes.
/// A stream the parent redirected to a pipe or a file is left where it
/// goes, so a test or a script capturing the output still gets it. True
/// when a terminal was attached. Everywhere else a no-op returning
/// false: the process already writes to whatever started it.
bool platform_attach_parent_console() noexcept;

/// Shows a modal error box with `title` and `message`: how a windowed
/// application that failed to start says why when it has no console.
/// Callable before or without the platform being initialized; a platform
/// with no way to show one (headless, no display) does nothing, and an
/// unattended run shows nothing, since no one is there to click it away.
/// Callers print the same text to the terminal first.
void platform_show_error_box(const char *title, const char *message) noexcept;

/// Marks the run unattended: no one is there to answer a dialog, as in CI,
/// a test, a server or an AI agent's run, so nothing the engine does may
/// wait for a click. Set by the executables for --headless and
/// --max-frames, and on whenever the ENGINE_UNATTENDED environment
/// variable is set to anything but "0". Any thread, before or without the
/// platform being initialized.
void platform_set_unattended(bool unattended) noexcept;

/// Whether the run is unattended (platform_set_unattended or
/// ENGINE_UNATTENDED).
bool platform_unattended() noexcept;

/// Per-user save directory using the engine's default org/app names. On
/// the web it sits under the page's IndexedDB-backed mount, so what is
/// written there survives a reload (see platform_persist_after_write).
bool platform_get_save_dir(char *outBuffer,
                           std::size_t bufferCapacity) noexcept;
/// Per-user save directory for an explicit org/app pair.
bool platform_get_save_dir(const char *organizationName,
                           const char *applicationName, char *outBuffer,
                           std::size_t bufferCapacity) noexcept;
/// Called once a file at `path` has been committed. On the web, where the
/// save base is an IndexedDB-backed mount the page reads in before main()
/// (core/web/persistent_storage.js), a path under that mount schedules the
/// flush that makes the file outlive the page and returns true; the flush
/// is asynchronous and reports its own failure. Everywhere else, and for
/// any other path, returns false: the file system already persists.
bool platform_persist_after_write(const char *path) noexcept;
/// Directory containing the running executable.
bool platform_get_app_dir(char *outBuffer,
                          std::size_t bufferCapacity) noexcept;
/// OS temp directory.
bool platform_get_temp_dir(char *outBuffer,
                           std::size_t bufferCapacity) noexcept;
/// The folder the user keeps documents in, as the system names it, where an
/// app offers to put new work. False, with the buffer emptied, when the
/// system names none or it does not fit. Main thread.
bool platform_get_documents_dir(char *outBuffer,
                                std::size_t bufferCapacity) noexcept;

/// Shows the folder at `path`, an absolute path, in the system's file
/// manager. False, logged, when no folder is there or the system refuses;
/// false in an unattended run, where the window it opens would be left on
/// screen. Main thread.
bool platform_show_folder(const char *path) noexcept;

} // namespace engine::core
