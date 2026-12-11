// Implements the selection console commands declared in
// editor_selection_commands.h. Entities are named by persistent id, as the
// agent's entity commands name them, since a handle's index and generation
// mean nothing outside this process.

#include "editor_selection_commands.h"

#include "editor_session.h"
#include "engine/core/console.h"
#include "engine/runtime/world.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>

namespace engine::editor {

namespace {

using core::ConsoleArg;
using core::ConsoleCommandSpec;
using core::ConsoleValueType;

constexpr ConsoleArg kSelectArgs[] = {
    {"ids", ConsoleValueType::Text, false,
     "Persistent ids, as entities lists them, separated by spaces or "
     "commas; the last is the primary, and none clears the selection",
     false, 0.0, 0.0},
};

constexpr ConsoleCommandSpec kSelectionSpec{
    "selection",
    "List the selected entities, a line each: id and name, in pick order "
    "with the primary last",
    nullptr,
    0U,
    ConsoleValueType::Integer,
    "How many entities are selected",
    false};

constexpr ConsoleCommandSpec kSelectSpec{
    "select",
    "Select entities by persistent id in place of the selection; all or "
    "none",
    kSelectArgs,
    1U,
    ConsoleValueType::Integer,
    "How many entities are selected",
    false};

bool is_separator(char c) noexcept {
  return (c == ' ') || (c == ',') || (c == '\t');
}

/// Reads the persistent id at `*cursor`, a run of decimal digits that fits
/// a PersistentId and is not 0, and moves the cursor past it.
bool read_id(const char **cursor, runtime::PersistentId *out) noexcept {
  const char *at = *cursor;
  std::uint64_t value = 0U;
  std::size_t digits = 0U;
  while ((*at >= '0') && (*at <= '9')) {
    value = (value * 10U) + static_cast<std::uint64_t>(*at - '0');
    ++digits;
    if (value > UINT32_MAX) {
      return false;
    }
    ++at;
  }
  if ((digits == 0U) || (value == 0U) || ((*at != '\0') && !is_separator(*at))) {
    return false;
  }
  *cursor = at;
  *out = static_cast<runtime::PersistentId>(value);
  return true;
}

/// The entities `select` resolved, in the order given, and which entity
/// indices are already among them.
struct ResolvedSelection final {
  std::array<runtime::Entity, runtime::World::kMaxEntities> entities =
      std::array<runtime::Entity, runtime::World::kMaxEntities>();
  std::array<bool, runtime::World::kMaxEntities> taken =
      std::array<bool, runtime::World::kMaxEntities>();
  std::size_t count = 0U;
};

void fail_with(const char *format, const char *token) noexcept {
  char text[160] = {};
  std::snprintf(text, sizeof(text), format, token);
  core::console_fail(text);
}

/// Resolves every id in `text` against `world` into `out`, or fails naming
/// the first token that is not an id or names no live entity. An id given
/// twice is selected once, where it first appears.
bool resolve_ids(const runtime::World &world, const char *text,
                 ResolvedSelection *out) noexcept {
  const char *cursor = text;
  while (*cursor != '\0') {
    if (is_separator(*cursor)) {
      ++cursor;
      continue;
    }
    const char *token = cursor;
    runtime::PersistentId id = 0U;
    if (!read_id(&cursor, &id)) {
      fail_with("select: '%.40s' is not a persistent id", token);
      return false;
    }
    const runtime::Entity entity = world.find_entity_by_persistent_id(id);
    if (entity == runtime::kInvalidEntity) {
      char number[16] = {};
      std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(id));
      fail_with("select: no entity has id %s", number);
      return false;
    }
    // A live entity's index is below the World's capacity, and distinct
    // live entities never outnumber it.
    if (!out->taken[entity.index]) {
      out->taken[entity.index] = true;
      out->entities[out->count++] = entity;
    }
  }
  return true;
}

void cmd_selection(const char *const *, int, void *) noexcept {
  prune_entity_selection();
  const EditorSession &session = editor_session();
  const std::size_t count =
      (session.world != nullptr) ? session.selectedEntityCount : 0U;
  for (std::size_t i = 0U; i < count; ++i) {
    const runtime::Entity entity = session.selectedEntities[i];
    const runtime::NameComponent *name =
        session.world->get_name_component_ptr(entity);
    char line[160] = {};
    std::snprintf(line, sizeof(line), "%u %s",
                  static_cast<unsigned>(session.world->persistent_id(entity)),
                  (name != nullptr) ? name->name : "");
    core::console_print(line);
  }
  core::console_return_integer(static_cast<std::int64_t>(count));
}

void cmd_select(const char *const *args, int argCount, void *) noexcept {
  const runtime::World *world = editor_session().world;
  if (world == nullptr) {
    core::console_fail("select: no World is attached");
    return;
  }
  // As large as the World's capacity, so it lives on the heap for the
  // command's length rather than on the stack.
  std::unique_ptr<ResolvedSelection> resolved(new (std::nothrow)
                                                  ResolvedSelection());
  if (resolved == nullptr) {
    core::console_fail("select: out of memory");
    return;
  }
  // The console splits the list at spaces, and a quoted list keeps them;
  // either way each argument is read as a list of its own.
  for (int i = 1; i < argCount; ++i) {
    if (!resolve_ids(*world, args[i], resolved.get())) {
      return;
    }
  }
  clear_entity_selection();
  for (std::size_t i = 0U; i < resolved->count; ++i) {
    select_entity(resolved->entities[i], i > 0U);
  }
  core::console_return_integer(
      static_cast<std::int64_t>(editor_session().selectedEntityCount));
}

} // namespace

bool register_selection_commands() noexcept {
  const bool selection =
      core::console_register(kSelectionSpec, &cmd_selection, nullptr);
  const bool select = core::console_register(kSelectSpec, &cmd_select, nullptr);
  return selection && select;
}

} // namespace engine::editor
