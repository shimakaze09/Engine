// Names the keys that scripts and tools refer to by name: the same name
// follows "KEY_" in a script's engine.KEY_W and stands alone in an agent
// tool's key list ("W"), so the two can never spell a key differently.

#pragma once

#include "engine/core/input.h"

#include <cstddef>

namespace engine::core {

/// One named key: its name, upper case, and its scancode.
struct KeyName final {
  const char *name = nullptr;
  KeyScancode scancode = 0;
};

/// Every named key: the letters, the digits, SPACE, RETURN, ESCAPE, the
/// arrows and the left modifiers.
inline constexpr KeyName kKeyNames[] = {
    {"A", kKey_A},          {"B", kKey_B},           {"C", kKey_C},
    {"D", kKey_D},          {"E", kKey_E},           {"F", kKey_F},
    {"G", kKey_G},          {"H", kKey_H},           {"I", kKey_I},
    {"J", kKey_J},          {"K", kKey_K},           {"L", kKey_L},
    {"M", kKey_M},          {"N", kKey_N},           {"O", kKey_O},
    {"P", kKey_P},          {"Q", kKey_Q},           {"R", kKey_R},
    {"S", kKey_S},          {"T", kKey_T},           {"U", kKey_U},
    {"V", kKey_V},          {"W", kKey_W},           {"X", kKey_X},
    {"Y", kKey_Y},          {"Z", kKey_Z},           {"0", kKey_0},
    {"1", kKey_1},          {"2", kKey_2},           {"3", kKey_3},
    {"4", kKey_4},          {"5", kKey_5},           {"6", kKey_6},
    {"7", kKey_7},          {"8", kKey_8},           {"9", kKey_9},
    {"SPACE", kKey_Space},  {"RETURN", kKey_Return}, {"ESCAPE", kKey_Escape},
    {"UP", kKey_Up},        {"DOWN", kKey_Down},     {"LEFT", kKey_Left},
    {"RIGHT", kKey_Right},  {"LSHIFT", kKey_LShift}, {"LCTRL", kKey_LCtrl},
    {"LALT", kKey_LAlt},
};

/// The scancode of the key named `name` (kKeyNames, upper case, exact).
/// False, leaving `out` unchanged, for any other name or a null argument.
bool key_from_name(const char *name, KeyScancode *out) noexcept;

} // namespace engine::core
