// Implements the developer console: the command registry with each
// command's spec, the tokenizer, argument checking against the spec, the
// typed result a handler returns, and the built-in help, set and get.

#include "engine/core/console.h"

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/text_parse.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace engine::core {

namespace {

// ---- capacity constants ----
constexpr std::size_t kMaxCommands = 128U;
constexpr std::size_t kMaxArgs = 32U;
constexpr std::size_t kMaxOutputLines = 256U;
constexpr std::size_t kMaxLineLen = 256U;
constexpr std::size_t kMaxNameLen = 64U;
constexpr std::size_t kMaxDescLen = 128U;
constexpr std::size_t kMaxInputLen = 512U;

// ---- command registry ----
struct CommandEntry final {
  char name[kMaxNameLen] = {};
  char desc[kMaxDescLen] = {};
  ConsoleCommandFn fn = nullptr;
  void *userData = nullptr;
  bool used = false;
  bool changesWorld = false;
  /// From console_register; false for console_register_command, whose
  /// arguments nothing describes or checks.
  bool described = false;
  const ConsoleArg *args = nullptr;
  std::size_t argCount = 0U;
  ConsoleValueType result = ConsoleValueType::None;
  const char *resultDescription = nullptr;
};

// ---- ring buffer for output ----
struct OutputLine final {
  char text[kMaxLineLen] = {};
};

bool g_initialized = false;
std::array<CommandEntry, kMaxCommands> g_commands{};
std::size_t g_commandCount = 0U;

std::array<OutputLine, kMaxOutputLines> g_outputBuf =
    std::array<OutputLine, kMaxOutputLines>();
std::size_t g_outputHead = 0U; // oldest entry
std::size_t g_outputCount = 0U;
std::mutex g_mutex{};

struct CommandInfoSnapshot final {
  char names[kMaxCommands][kMaxNameLen] = {};
  char descriptions[kMaxCommands][kMaxDescLen] = {};
};

thread_local CommandInfoSnapshot g_commandInfoSnapshot{};

/// The result the command running on this thread writes, or nullptr
/// outside a handler. Saved and restored around each handler, so a handler
/// that runs another command gets its own result back.
thread_local ConsoleResult *t_runningResult = nullptr;

bool register_command_unlocked(const char *name, ConsoleCommandFn fn,
                               void *userData, const char *description,
                               bool changesWorld = false,
                               const ConsoleCommandSpec *spec = nullptr) noexcept {
  if ((name == nullptr) || (fn == nullptr) || (description == nullptr)) {
    return false;
  }
  // A slot console_unregister freed is taken before the table grows, so
  // a host that registers and unregisters per run never fills it.
  CommandEntry *slot = nullptr;
  for (std::size_t i = 0U; i < g_commandCount; ++i) {
    if (!g_commands[i].used) {
      slot = (slot == nullptr) ? &g_commands[i] : slot;
    } else if (std::strcmp(g_commands[i].name, name) == 0) {
      return false;
    }
  }
  if ((slot == nullptr) && (g_commandCount >= kMaxCommands)) {
    return false;
  }
  CommandEntry &entry =
      (slot != nullptr) ? *slot : g_commands[g_commandCount++];
  entry = CommandEntry{};
  std::snprintf(entry.name, kMaxNameLen - 1U + 1U, "%s", name);
  std::snprintf(entry.desc, kMaxDescLen - 1U + 1U, "%s", description);
  entry.fn = fn;
  entry.userData = userData;
  entry.used = true;
  entry.changesWorld = changesWorld;
  if (spec != nullptr) {
    entry.described = true;
    entry.args = spec->args;
    entry.argCount = spec->argCount;
    entry.result = spec->result;
    entry.resultDescription = spec->resultDescription;
  }
  return true;
}

/// Writes "name <required> [optional]" for a described command.
void format_usage(const CommandEntry &entry, char *out,
                  std::size_t capacity) noexcept {
  int used = std::snprintf(out, capacity, "%s", entry.name);
  for (std::size_t i = 0U; (i < entry.argCount) && (used >= 0) &&
                           (static_cast<std::size_t>(used) < capacity);
       ++i) {
    const ConsoleArg &arg = entry.args[i];
    used += std::snprintf(out + used, capacity - static_cast<std::size_t>(used),
                          arg.required ? " <%s>" : " [%s]", arg.name);
  }
}

/// Reads `token` as an Integer or Number argument, as strictly as a cvar's
/// value is read (text_parse.h); false when it is not one.
bool parse_numeric_token(ConsoleValueType type, const char *token,
                         double *out) noexcept {
  if (type == ConsoleValueType::Integer) {
    // Wide, so that the argument's own range decides: an entity's id takes
    // all 32 bits of an unsigned integer.
    std::int64_t parsed = 0;
    const bool ok = parse_int64_token(token, &parsed);
    *out = static_cast<double>(parsed);
    return ok;
  }
  float parsed = 0.0F;
  const bool ok = parse_float_token(token, &parsed);
  *out = static_cast<double>(parsed);
  return ok;
}

/// True when `token` reads as a value of `type`, within the argument's
/// range when it has one.
bool token_fits(const ConsoleArg &arg, const char *token) noexcept {
  switch (arg.type) {
  case ConsoleValueType::Boolean: {
    bool parsed = false;
    return parse_bool_token(token, &parsed);
  }
  case ConsoleValueType::Integer:
  case ConsoleValueType::Number: {
    double value = 0.0;
    return parse_numeric_token(arg.type, token, &value) &&
           (!arg.hasRange ||
            ((value >= arg.minimum) && (value <= arg.maximum)));
  }
  default:
    return true;
  }
}

/// The reason `args` does not fit a described command's spec, written to
/// `reason`; false when they fit.
bool argument_error(const CommandEntry &entry, const char *const *args,
                    int argCount, char *reason, std::size_t capacity) noexcept {
  char usage[kMaxLineLen] = {};
  format_usage(entry, usage, sizeof(usage));
  const std::size_t given = static_cast<std::size_t>(argCount - 1);
  const bool takesRest =
      (entry.argCount > 0U) &&
      (entry.args[entry.argCount - 1U].type == ConsoleValueType::Text);
  std::size_t required = 0U;
  while ((required < entry.argCount) && entry.args[required].required) {
    ++required;
  }
  if ((given < required) || ((given > entry.argCount) && !takesRest)) {
    std::snprintf(reason, capacity, "Usage: %s", usage);
    return true;
  }
  for (std::size_t i = 0U; (i < given) && (i < entry.argCount); ++i) {
    if (!token_fits(entry.args[i], args[i + 1U])) {
      std::snprintf(reason, capacity, "%s: '%.64s' is not a valid %s. Usage: %s",
                    entry.name, args[i + 1U], entry.args[i].name, usage);
      return true;
    }
  }
  return false;
}

void print_unlocked(const char *text) noexcept {
  const std::size_t slot = (g_outputHead + g_outputCount) % kMaxOutputLines;
  std::snprintf(g_outputBuf[slot].text, kMaxLineLen - 1U + 1U, "%s", text);
  g_outputBuf[slot].text[kMaxLineLen - 1U] = '\0';

  if (g_outputCount < kMaxOutputLines) {
    ++g_outputCount;
  } else {
    g_outputHead = (g_outputHead + 1U) % kMaxOutputLines;
  }
}

// ---- built-in command handlers ----

void builtin_help(const char *const * /*args*/, int /*argCount*/,
                  void * /*userData*/) noexcept {
  CommandEntry commands[kMaxCommands] = {};
  std::size_t commandCount = 0U;

  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (std::size_t i = 0U; i < g_commandCount; ++i) {
      if (!g_commands[i].used) {
        continue;
      }
      commands[commandCount++] = g_commands[i];
    }
  }

  console_print("Registered commands:");
  for (std::size_t i = 0U; i < commandCount; ++i) {
    char usage[kMaxLineLen] = {};
    if (commands[i].described) {
      format_usage(commands[i], usage, sizeof(usage));
    } else {
      std::snprintf(usage, sizeof(usage), "%.*s",
                    static_cast<int>(kMaxNameLen - 1U), commands[i].name);
    }
    char buf[kMaxLineLen] = {};
    std::snprintf(buf, sizeof(buf), "  %-28.80s  %.127s", usage,
                  commands[i].desc);
    console_print(buf);
  }
  console_return_integer(static_cast<std::int64_t>(commandCount));
}

/// The registered type of a cvar; false when no cvar has that name.
bool find_cvar_type(const char *name, CVarType *outType) noexcept {
  constexpr std::size_t kMaxInfos = 256U;
  CVarInfo infos[kMaxInfos] = {};
  const std::size_t total = cvar_get_all(infos, kMaxInfos);
  for (std::size_t i = 0U; i < total; ++i) {
    if (std::strcmp(infos[i].name, name) == 0) {
      *outType = infos[i].type;
      return true;
    }
  }
  return false;
}

void builtin_set(const char *const *args, int argCount,
                 void * /*userData*/) noexcept {
  constexpr const char *kUsage =
      "Usage: set <cvar_name> <value> (quote a value that holds spaces)";
  if (argCount < 3) {
    console_fail(kUsage);
    return;
  }
  // A text cvar takes the rest of the line, so `set r_fog_color 0.2 0.3 0.4`
  // stores all three numbers; any other cvar takes exactly one value, and
  // more than one changes nothing rather than keeping the first.
  const char *value = args[2];
  char joined[kMaxInputLen] = {};
  if (argCount > 3) {
    CVarType type = CVarType::Bool;
    if (!find_cvar_type(args[1], &type) || (type != CVarType::String)) {
      console_fail(kUsage);
      return;
    }
    if (!console_join_args(args, argCount, 2, joined, sizeof(joined))) {
      console_fail("set: the value is too long; nothing was changed.");
      return;
    }
    value = joined;
  }
  if (!cvar_set_from_string(args[1], value)) {
    char buf[kMaxLineLen] = {};
    std::snprintf(buf, sizeof(buf), "CVar '%s' not found or type error.",
                  args[1]);
    console_fail(buf);
    return;
  }
  char buf[kMaxLineLen] = {};
  std::snprintf(buf, sizeof(buf), "set %.63s = %.180s", args[1], value);
  console_print(buf);
  console_return_string(value);
}

/// Prints and returns one cvar's value, typed by the cvar.
void report_cvar(const char *name, CVarType type) noexcept {
  char buf[kMaxLineLen] = {};
  switch (type) {
  case CVarType::Bool:
    std::snprintf(buf, sizeof(buf), "%s = %s (bool)", name,
                  cvar_get_bool(name) ? "true" : "false");
    console_return_boolean(cvar_get_bool(name));
    break;
  case CVarType::Int:
    std::snprintf(buf, sizeof(buf), "%s = %d (int)", name, cvar_get_int(name));
    console_return_integer(cvar_get_int(name));
    break;
  case CVarType::Float:
    std::snprintf(buf, sizeof(buf), "%s = %g (float)", name,
                  static_cast<double>(cvar_get_float(name)));
    console_return_number(static_cast<double>(cvar_get_float(name)));
    break;
  case CVarType::String:
    std::snprintf(buf, sizeof(buf), "%s = \"%s\" (string)", name,
                  cvar_get_string(name));
    console_return_string(cvar_get_string(name));
    break;
  default:
    std::snprintf(buf, sizeof(buf), "%s = (unknown type)", name);
    break;
  }
  console_print(buf);
}

void builtin_get(const char *const *args, int argCount,
                 void * /*userData*/) noexcept {
  if (argCount < 2) {
    console_fail("Usage: get <cvar_name>");
    return;
  }
  CVarType type = CVarType::Bool;
  if (!find_cvar_type(args[1], &type)) {
    char buf[kMaxLineLen] = {};
    std::snprintf(buf, sizeof(buf), "CVar '%s' not found.", args[1]);
    console_fail(buf);
    return;
  }
  report_cvar(args[1], type);
}

/// The built-in commands' specs, static so registration can point at them.
constexpr ConsoleArg kSetArgs[] = {
    {"name", ConsoleValueType::String, true, "The cvar to set", false, 0.0,
     0.0},
    {"value", ConsoleValueType::Text, true,
     "Its new value; a text cvar takes the rest of the line", false, 0.0, 0.0},
};
constexpr ConsoleArg kGetArgs[] = {
    {"name", ConsoleValueType::String, true, "The cvar to read", false, 0.0,
     0.0},
};
constexpr ConsoleCommandSpec kHelpSpec{
    "help",  "List all registered commands", nullptr, 0U,
    ConsoleValueType::Integer, "How many commands are registered", false};
constexpr ConsoleCommandSpec kSetSpec{
    "set",
    "Set a cvar (quote a value with spaces)",
    kSetArgs,
    2U,
    ConsoleValueType::String,
    "The value stored",
    false};
constexpr ConsoleCommandSpec kGetSpec{
    "get", "Read a cvar",          kGetArgs, 1U,
    ConsoleValueType::Any, "The cvar's value, typed as the cvar is", false};

// ---- tokenizer ----

enum class TokenizeError : std::uint8_t {
  None,
  TooManyArgs,
  UnterminatedQuote
};

struct Tokenized final {
  int count = 0;
  TokenizeError error = TokenizeError::None;
};

// Splits `lineBuf` in place into argPtrs[], as Unreal's and Source's
// consoles do: whitespace separates tokens, and "a quoted run" is one token
// with \" and \\ as escapes. A line with more than `maxArgs` tokens or an
// unclosed quote is refused whole, so nothing runs on part of it.
Tokenized tokenize(char *lineBuf, const char **argPtrs, int maxArgs) noexcept {
  Tokenized result{};
  const char *r = lineBuf;
  char *w = lineBuf;
  while (true) {
    while ((*r == ' ') || (*r == '\t')) {
      ++r;
    }
    if (*r == '\0') {
      break;
    }
    if (result.count == maxArgs) {
      result.error = TokenizeError::TooManyArgs;
      return result;
    }
    argPtrs[result.count++] = w;
    if (*r == '"') {
      ++r;
      while ((*r != '"') && (*r != '\0')) {
        if ((*r == '\\') && ((r[1] == '"') || (r[1] == '\\'))) {
          ++r;
        }
        *w++ = *r++;
      }
      if (*r == '\0') {
        result.error = TokenizeError::UnterminatedQuote;
        return result;
      }
      ++r; // the closing quote
    } else {
      while ((*r != ' ') && (*r != '\t') && (*r != '\0')) {
        *w++ = *r++;
      }
    }
    // The writer trails the reader by at least the separator or quotes it
    // dropped, so ending the token here never overwrites unread input.
    const bool atEnd = (*r == '\0');
    if (!atEnd) {
      ++r;
    }
    *w++ = '\0';
    if (atEnd) {
      break;
    }
  }
  return result;
}

} // namespace

// ---- public API ----

bool initialize_console() noexcept {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_initialized) {
    return true;
  }
  g_commands = {};
  g_commandCount = 0U;
  g_outputBuf = {};
  g_outputHead = 0U;
  g_outputCount = 0U;
  g_initialized = true;

  static_cast<void>(register_command_unlocked(
      kHelpSpec.name, builtin_help, nullptr, kHelpSpec.summary, false,
      &kHelpSpec));
  static_cast<void>(register_command_unlocked(kSetSpec.name, builtin_set,
                                              nullptr, kSetSpec.summary, false,
                                              &kSetSpec));
  static_cast<void>(register_command_unlocked(kGetSpec.name, builtin_get,
                                              nullptr, kGetSpec.summary, false,
                                              &kGetSpec));
  return true;
}

/// Shuts down the owning system for console.
void shutdown_console() noexcept {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_commands = {};
  g_commandCount = 0U;
  g_outputBuf = {};
  g_outputHead = 0U;
  g_outputCount = 0U;
  g_initialized = false;
}

bool console_register_command(const char *name, ConsoleCommandFn fn,
                              void *userData,
                              const char *description) noexcept {
  std::lock_guard<std::mutex> lock(g_mutex);
  return register_command_unlocked(name, fn, userData, description);
}

bool console_register_world_command(const char *name, ConsoleCommandFn fn,
                                    void *userData,
                                    const char *description) noexcept {
  std::lock_guard<std::mutex> lock(g_mutex);
  return register_command_unlocked(name, fn, userData, description, true);
}

bool console_line_changes_world(const char *line) noexcept {
  if (line == nullptr) {
    return false;
  }
  if (std::strlen(line) >= kMaxInputLen) {
    return false;
  }
  char lineBuf[kMaxInputLen] = {};
  std::snprintf(lineBuf, sizeof(lineBuf), "%s", line);
  const char *argPtrs[kMaxArgs] = {};
  const Tokenized tokens =
      tokenize(lineBuf, argPtrs, static_cast<int>(kMaxArgs));
  if ((tokens.error != TokenizeError::None) || (tokens.count == 0)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  for (std::size_t i = 0U; i < g_commandCount; ++i) {
    if (g_commands[i].used &&
        (std::strcmp(g_commands[i].name, argPtrs[0]) == 0)) {
      return g_commands[i].changesWorld;
    }
  }
  return false;
}

namespace {

/// Records `reason` as the refusal of a line that never reached a handler.
void refuse(ConsoleResult *result, const char *reason) noexcept {
  console_print(reason);
  std::snprintf(result->error, sizeof(result->error), "%s", reason);
}

/// Copies the registered command named `name` into `out`; false when none.
bool find_command(const char *name, CommandEntry *out) noexcept {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (std::size_t i = 0U; i < g_commandCount; ++i) {
    if (g_commands[i].used && (std::strcmp(g_commands[i].name, name) == 0)) {
      *out = g_commands[i];
      return true;
    }
  }
  return false;
}

/// Checks a found command's arguments, then runs it with `result` as the
/// result its handler writes.
void run_command(const CommandEntry &entry, const char *const *args,
                 int argCount, ConsoleResult *result) noexcept {
  char reason[kMaxLineLen] = {};
  if (entry.described &&
      argument_error(entry, args, argCount, reason, sizeof(reason))) {
    refuse(result, reason);
    return;
  }
  result->ran = true;
  result->ok = true;
  ConsoleResult *const outer = t_runningResult;
  t_runningResult = result;
  entry.fn(args, argCount, entry.userData);
  t_runningResult = outer;
}

} // namespace

bool console_join_args(const char *const *args, int argCount, int first,
                       char *out, std::size_t capacity) noexcept {
  if ((args == nullptr) || (out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  std::size_t used = 0U;
  for (int i = first; i < argCount; ++i) {
    const int written = std::snprintf(out + used, capacity - used, "%s%s",
                                      (i > first) ? " " : "", args[i]);
    if ((written < 0) ||
        (static_cast<std::size_t>(written) >= (capacity - used))) {
      out[0] = '\0';
      return false;
    }
    used += static_cast<std::size_t>(written);
  }
  return used > 0U;
}

bool console_execute(const char *line) noexcept {
  ConsoleResult result{};
  return console_execute(line, &result);
}

bool console_execute(const char *line, ConsoleResult *result) noexcept {
  ConsoleResult scratch{};
  ConsoleResult *const out = (result != nullptr) ? result : &scratch;
  *out = ConsoleResult{};
  if (line == nullptr) {
    return false;
  }
  char echo[kMaxLineLen] = {};
  std::snprintf(echo, sizeof(echo), "> %s", line);
  // An over-long line or argument list is refused whole: running a command
  // on the part that fit would act on input the author did not write.
  char reason[kMaxLineLen] = {};
  if (std::strlen(line) >= kMaxInputLen) {
    console_print(echo);
    std::snprintf(reason, sizeof(reason),
                  "The command line is longer than %zu characters; nothing "
                  "was run.",
                  kMaxInputLen - 1U);
    refuse(out, reason);
    return false;
  }
  char lineBuf[kMaxInputLen] = {};
  std::snprintf(lineBuf, sizeof(lineBuf), "%s", line);
  const char *argPtrs[kMaxArgs] = {};
  const Tokenized tokens =
      tokenize(lineBuf, argPtrs, static_cast<int>(kMaxArgs));
  if ((tokens.error == TokenizeError::None) && (tokens.count == 0)) {
    return false;
  }
  console_print(echo);
  if (tokens.error == TokenizeError::TooManyArgs) {
    std::snprintf(reason, sizeof(reason),
                  "The command has more than %zu arguments; nothing was run.",
                  kMaxArgs);
    refuse(out, reason);
    return false;
  }
  if (tokens.error == TokenizeError::UnterminatedQuote) {
    refuse(out, "The command line has an unclosed quote; nothing was run.");
    return false;
  }
  CommandEntry entry{};
  if (!find_command(argPtrs[0], &entry)) {
    std::snprintf(reason, sizeof(reason), "Unknown command: '%s'", argPtrs[0]);
    refuse(out, reason);
    return false;
  }
  // Found is what the return value has always meant: a command whose
  // arguments do not fit its spec printed its usage, as its handler did
  // before specs existed. Whether it ran is in the result.
  run_command(entry, argPtrs, tokens.count, out);
  return true;
}

bool console_register(const ConsoleCommandSpec &spec, ConsoleCommandFn fn,
                      void *userData) noexcept {
  if (!console_spec_is_complete(spec)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  return register_command_unlocked(spec.name, fn, userData, spec.summary,
                                   spec.changesWorld, &spec);
}

bool console_register_replacing(const ConsoleCommandSpec &spec,
                                ConsoleCommandFn fn, void *userData) noexcept {
  if (!console_spec_is_complete(spec)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  for (std::size_t i = 0U; i < g_commandCount; ++i) {
    CommandEntry &entry = g_commands[i];
    if (entry.used && (std::strcmp(entry.name, spec.name) == 0)) {
      if (entry.fn != fn) {
        return false;
      }
      entry.userData = userData;
      return true;
    }
  }
  return register_command_unlocked(spec.name, fn, userData, spec.summary,
                                   spec.changesWorld, &spec);
}

bool console_unregister(const char *name, const void *userData) noexcept {
  if (name == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  for (std::size_t i = 0U; i < g_commandCount; ++i) {
    CommandEntry &entry = g_commands[i];
    if (entry.used && (entry.userData == userData) &&
        (std::strcmp(entry.name, name) == 0)) {
      entry = CommandEntry{};
      return true;
    }
  }
  return false;
}

bool console_spec_is_complete(const ConsoleCommandSpec &spec) noexcept {
  const auto filled = [](const char *text) noexcept {
    return (text != nullptr) && (text[0] != '\0');
  };
  if (!filled(spec.name) || !filled(spec.summary) ||
      ((spec.argCount > 0U) && (spec.args == nullptr)) ||
      (spec.result == ConsoleValueType::Text) ||
      ((spec.result != ConsoleValueType::None) &&
       !filled(spec.resultDescription))) {
    return false;
  }
  bool optionalSeen = false;
  for (std::size_t i = 0U; i < spec.argCount; ++i) {
    const ConsoleArg &arg = spec.args[i];
    const bool numeric = (arg.type == ConsoleValueType::Integer) ||
                         (arg.type == ConsoleValueType::Number);
    if (!filled(arg.name) || !filled(arg.description) ||
        (arg.type == ConsoleValueType::None) ||
        (arg.type == ConsoleValueType::Any) ||
        ((arg.type == ConsoleValueType::Text) && (i + 1U != spec.argCount)) ||
        (arg.required && optionalSeen) ||
        (arg.hasRange && (!numeric || (arg.minimum > arg.maximum)))) {
      return false;
    }
    optionalSeen = optionalSeen || !arg.required;
  }
  return true;
}

std::size_t console_get_specs(ConsoleCommandSpec *out,
                              std::size_t maxEntries) noexcept {
  if (out == nullptr) {
    return 0U;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  std::size_t written = 0U;
  for (std::size_t i = 0U; (i < g_commandCount) && (written < maxEntries);
       ++i) {
    const CommandEntry &entry = g_commands[i];
    if (!entry.used) {
      continue;
    }
    std::snprintf(g_commandInfoSnapshot.names[written],
                  sizeof(g_commandInfoSnapshot.names[written]), "%s",
                  entry.name);
    std::snprintf(g_commandInfoSnapshot.descriptions[written],
                  sizeof(g_commandInfoSnapshot.descriptions[written]), "%s",
                  entry.desc);
    ConsoleCommandSpec spec{};
    spec.name = g_commandInfoSnapshot.names[written];
    spec.summary = g_commandInfoSnapshot.descriptions[written];
    spec.args = entry.args;
    spec.argCount = entry.argCount;
    // An undescribed command's result is unknown, and with no description
    // the completeness check refuses it: nothing says what it takes.
    spec.result = entry.described ? entry.result : ConsoleValueType::Any;
    spec.resultDescription = entry.resultDescription;
    spec.changesWorld = entry.changesWorld;
    out[written++] = spec;
  }
  return written;
}

void console_return_boolean(bool value) noexcept {
  if (t_runningResult != nullptr) {
    t_runningResult->type = ConsoleValueType::Boolean;
    t_runningResult->boolean = value;
  }
}

void console_return_integer(std::int64_t value) noexcept {
  if (t_runningResult != nullptr) {
    t_runningResult->type = ConsoleValueType::Integer;
    t_runningResult->integer = value;
  }
}

void console_return_number(double value) noexcept {
  if (t_runningResult != nullptr) {
    t_runningResult->type = ConsoleValueType::Number;
    t_runningResult->number = value;
  }
}

void console_return_string(const char *value) noexcept {
  if (t_runningResult != nullptr) {
    t_runningResult->type = ConsoleValueType::String;
    std::snprintf(t_runningResult->text, sizeof(t_runningResult->text), "%s",
                  (value != nullptr) ? value : "");
  }
}

void console_fail(const char *reason) noexcept {
  const char *const text = (reason != nullptr) ? reason : "";
  console_print(text);
  if (t_runningResult != nullptr) {
    t_runningResult->ok = false;
    std::snprintf(t_runningResult->error, sizeof(t_runningResult->error), "%s",
                  text);
  }
}

void console_print(const char *text) noexcept {
  if (text == nullptr) {
    return;
  }

  {
    std::lock_guard<std::mutex> lock(g_mutex);
    print_unlocked(text);
  }
  // Outside the lock: a log sink may itself run a console command.
  log_message(LogLevel::Info, "console", text);
}

std::size_t console_output_line_count() noexcept {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_outputCount;
}

bool console_get_output_line(std::size_t index, char *outBuf,
                             std::size_t bufCapacity) noexcept {
  std::lock_guard<std::mutex> lock(g_mutex);
  if ((outBuf == nullptr) || (bufCapacity == 0U) || (index >= g_outputCount)) {
    return false;
  }
  const std::size_t slot = (g_outputHead + index) % kMaxOutputLines;
  std::snprintf(outBuf, bufCapacity - 1U + 1U, "%s", g_outputBuf[slot].text);
  outBuf[bufCapacity - 1U] = '\0';
  return true;
}

std::size_t console_get_commands(ConsoleCommandInfo *out,
                                 std::size_t maxEntries) noexcept {
  if (out == nullptr) {
    return 0U;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  std::size_t written = 0U;
  for (std::size_t i = 0U; (i < g_commandCount) && (written < maxEntries);
       ++i) {
    if (!g_commands[i].used) {
      continue;
    }
    std::snprintf(g_commandInfoSnapshot.names[written],
                  sizeof(g_commandInfoSnapshot.names[written]), "%s",
                  g_commands[i].name);
    std::snprintf(g_commandInfoSnapshot.descriptions[written],
                  sizeof(g_commandInfoSnapshot.descriptions[written]), "%s",
                  g_commands[i].desc);
    out[written].name = g_commandInfoSnapshot.names[written];
    out[written].description = g_commandInfoSnapshot.descriptions[written];
    ++written;
  }
  return written;
}

} // namespace engine::core
