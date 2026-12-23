// Declares console types and APIs for the Engine core engine.

#pragma once

#include <cstddef>
#include <cstdint>

// Developer console command system.
// Commands are registered by name with a callback.  `console_execute` parses
// an input line, looks up the command, and dispatches it.
// Output from commands, the echoed command line included, is logged at Info
// on the "console" channel, so it shows wherever the log does (the editor's
// Log panel), and is also kept in a fixed-size ring buffer readable via
// `console_get_output_line`.  Safe to call from any thread after
// initialize_console().

namespace engine::core {

// Signature: receives a null-terminated argv-style array of `argCount` tokens.
// args[0] is always the command name.
// NOLINTNEXTLINE(modernize-use-using)
typedef void (*ConsoleCommandFn)(const char *const *args, int argCount,
                                 void *userData) noexcept;

/// Registered command: name, help text, and handler.
struct ConsoleCommandInfo final {
  const char *name = nullptr;
  const char *description = nullptr;
};

/// The kind of value a command argument or result holds. An agent's tool
/// schema names each with its JSON type (decision 0027).
enum class ConsoleValueType : std::uint8_t {
  None,    ///< No value: a result only, for a command that only acts.
  Boolean, ///< true, false, 1 or 0.
  Integer, ///< A whole number, written in decimal.
  Number,  ///< A finite number.
  String,  ///< One token; quote it to include spaces.
  Text,    ///< An argument only, and only the last: the rest of the line.
  Any,     ///< A result only, whose type depends on the arguments (`get`).
};

/// One argument a command takes, in order. The strings must outlive the
/// registration (static storage).
struct ConsoleArg final {
  const char *name = nullptr;        ///< Shown in usage, e.g. "path".
  ConsoleValueType type = ConsoleValueType::String;
  bool required = true;              ///< Required arguments come first.
  const char *description = nullptr; ///< One line.
  bool hasRange = false;             ///< Integer and Number only.
  double minimum = 0.0;              ///< Inclusive, when hasRange.
  double maximum = 0.0;              ///< Inclusive, when hasRange.
};

/// What a command does, takes and returns, enough for a person reading
/// `help` or an agent building a tool call (decision 0027). Everything it
/// points to must outlive the registration: register static tables.
struct ConsoleCommandSpec final {
  const char *name = nullptr;
  const char *summary = nullptr; ///< One line: what the command does.
  const ConsoleArg *args = nullptr;
  std::size_t argCount = 0U;
  ConsoleValueType result = ConsoleValueType::None;
  const char *resultDescription = nullptr; ///< Null for a None result.
  /// As console_register_world_command: the editor runs it in Play only.
  bool changesWorld = false;
};

/// A command's outcome besides its text. A handler sets the value with the
/// console_return_* calls and reports failure with console_fail.
struct ConsoleResult final {
  bool ran = false; ///< Found, arguments valid, and the handler ran.
  bool ok = false;  ///< Ran and did not fail.
  ConsoleValueType type = ConsoleValueType::None;
  bool boolean = false;
  std::int64_t integer = 0;
  double number = 0.0;
  char text[256] = {};  ///< A String result, cut to fit.
  char error[256] = {}; ///< Why it failed or was refused.
};

/// Initializes the owning system for console.
bool initialize_console() noexcept;
/// Shuts down the owning system for console.
void shutdown_console() noexcept;

// Register a command.  Returns false on duplicate name or capacity exceeded.
bool console_register_command(const char *name, ConsoleCommandFn fn,
                              void *userData, const char *description) noexcept;

// Register a command that changes the running World (spawning, say), as
// console_register_command does. A host that also edits an authored scene
// -- the editor -- runs such a command only in a play session, where the
// change is thrown away at Stop, since it bypasses the host's undo and
// unsaved-change tracking.
bool console_register_world_command(const char *name, ConsoleCommandFn fn,
                                    void *userData,
                                    const char *description) noexcept;

/// Registers a described command: its arguments are checked against the
/// spec before `fn` runs, and `help` and console_get_specs show the spec.
/// False on a duplicate name, a full table (128 commands), a null `fn`, or
/// an incomplete spec (console_spec_is_complete). The spec's strings and
/// argument table are referenced, not copied. Any thread.
bool console_register(const ConsoleCommandSpec &spec, ConsoleCommandFn fn,
                      void *userData) noexcept;

/// Registers a described command as console_register does, except that a
/// command of the same name registered with the same `fn` is handed
/// `userData` in place of its own: the last registration wins. A host that
/// registers a command on state it owns per run hands it to each newer run
/// this way, and takes it back with console_unregister, which leaves a
/// newer run's registration alone. False as console_register is otherwise,
/// and for a name another `fn` holds. Any thread.
bool console_register_replacing(const ConsoleCommandSpec &spec,
                                ConsoleCommandFn fn, void *userData) noexcept;

/// Removes the command named `name` that was registered with `userData`,
/// so a host that registered a command on an object it owns takes it back
/// before the object goes, and can register it again later. False, changing
/// nothing, when no command of that name holds that `userData`. A command
/// already running finishes with what it was given. Any thread.
bool console_unregister(const char *name, const void *userData) noexcept;

/// True when `spec` describes its command completely: a name and summary,
/// every argument named, typed and described, a required argument never
/// after an optional one, Text only last, a range only on Integer and
/// Number with minimum <= maximum, and a result description unless the
/// result is None.
bool console_spec_is_complete(const ConsoleCommandSpec &spec) noexcept;

/// Writes up to `maxEntries` registered commands' specs to `out`, in
/// registration order (a command registered again after console_unregister
/// takes the place of the first one removed), and returns how many were
/// written. A command
/// registered with console_register_command has no arguments, an Any
/// result and a null resultDescription, so console_spec_is_complete
/// refuses it. Names and
/// summaries point into a per-thread snapshot that the next call on this
/// thread replaces.
std::size_t console_get_specs(ConsoleCommandSpec *out,
                              std::size_t maxEntries) noexcept;

/// Writes `args` from `first` on into `out` with a space between each: the
/// rest of a line as its author wrote it, for a command whose Text argument
/// was not quoted. False, with `out` emptied, when it does not fit
/// `capacity` whole or there is nothing to write.
bool console_join_args(const char *const *args, int argCount, int first,
                       char *out, std::size_t capacity) noexcept;

/// Runs `line` as console_execute does and fills `result` with its typed
/// outcome. Returns what console_execute returns: false for a refused line
/// or an unknown command. A described command whose arguments do not fit
/// its spec prints its usage and returns true with `result->ran` false.
bool console_execute(const char *line, ConsoleResult *result) noexcept;

/// Sets the running command's result to a boolean. Inside a handler only;
/// elsewhere it does nothing.
void console_return_boolean(bool value) noexcept;
/// Sets the running command's result to a whole number.
void console_return_integer(std::int64_t value) noexcept;
/// Sets the running command's result to a number.
void console_return_number(double value) noexcept;
/// Sets the running command's result to a string, cut to
/// ConsoleResult::text.
void console_return_string(const char *value) noexcept;
/// Marks the running command failed, prints `reason` as console_print
/// does, and records it as the result's error.
void console_fail(const char *reason) noexcept;

// True when the first word of `line` names a command registered with
// console_register_world_command.
bool console_line_changes_world(const char *line) noexcept;

// Parse `line`, find the command, check its arguments against its spec when
// it has one (console_register), and invoke its callback. Tokens are
// separated by whitespace, and "a quoted run" is one token (a backslash
// escapes a quote or a backslash inside it), as in Unreal's and Source's
// consoles. A line longer
// than 511 characters, with more than 32 tokens or with an unclosed quote is
// refused whole with a message, never run on the part that fit. Returns
// false when the line is refused or the command is not found. The built-in
// `set` gives a text cvar the rest of the line (`set r_fog_color 0.2 0.3
// 0.4`); any other cvar takes exactly one value.
bool console_execute(const char *line) noexcept;

// Append a string to the output ring buffer and log it on the "console"
// channel (used internally and by C++ code).
void console_print(const char *text) noexcept;

// Returns the number of lines currently in the output buffer.
std::size_t console_output_line_count() noexcept;

// Copy line `index` (0 = oldest) into `outBuf` (null-terminated).
// Returns false if index is out of range or outBuf is null.
bool console_get_output_line(std::size_t index, char *outBuf,
                             std::size_t bufCapacity) noexcept;

// Enumerate registered commands.  Returns number of entries written.
std::size_t console_get_commands(ConsoleCommandInfo *out,
                                 std::size_t maxEntries) noexcept;

} // namespace engine::core
