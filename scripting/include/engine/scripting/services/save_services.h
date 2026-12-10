// The game-save operations scripting's persistence bindings call: slots
// written, read, held, discarded and listed by the runtime.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// A save slot name's capacity, terminator included, and how many slots a
/// listing returns; the runtime asserts both match its own.
constexpr std::size_t kGameSaveSlotNameCapacity = 32U;
constexpr std::size_t kMaxGameSaveSlots = 256U;
/// What reading a save slot found; the runtime's SaveReadResult, asserted
/// value for value.
enum class GameSaveRead : std::uint8_t {
  Ok,
  Absent,
  Unreadable,
  Corrupt,
  Unsupported,
};
/// One save slot as a listing sees it; the runtime's SaveSlotInfo.
struct GameSaveSlotInfo final {
  char slot[kGameSaveSlotNameCapacity] = {};
  GameSaveRead status = GameSaveRead::Ok;
  std::int64_t savedAt = 0;
  std::uint64_t payloadBytes = 0U;
  bool legacy = false;
};

/// Game-save operations the runtime provides to scripting; null until
/// bound.
struct SaveServices {
  /// Writes `payload` as the save slot `slot` (a valid slot name).
  bool (*save_game_data)(const char *slot, const char *payload,
                         std::size_t length) noexcept = nullptr;

  /// Reads the save slot `slot`; on Ok, *outPayload points at its
  /// NUL-terminated payload, valid until the next load_game_data.
  GameSaveRead (*load_game_data)(const char *slot, const char **outPayload,
                                 std::size_t *outLength) noexcept = nullptr;

  /// Holds a slot after a load could not read it or found its document
  /// corrupt or from a newer build: save_game_data refuses that slot until
  /// discard_game_save.
  void (*hold_game_save)(const char *slot) noexcept = nullptr;

  /// Moves a slot aside (never deleting it) and lifts its hold.
  bool (*discard_game_save)(const char *slot) noexcept = nullptr;

  /// Lists the save slots sorted by name into `out`; returns how many
  /// there are, which may exceed `capacity`.
  std::size_t (*list_game_saves)(GameSaveSlotInfo *out,
                                 std::size_t capacity) noexcept = nullptr;

  /// The largest payload save_game_data writes, the project's setting.
  std::size_t (*game_save_limit)() noexcept = nullptr;
};

} // namespace engine::scripting
