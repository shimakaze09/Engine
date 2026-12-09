// The engine's input vocabulary: the key, gamepad button and gamepad axis
// codes that device state, the action mapper, persisted bindings and
// scripts name inputs by. It depends on nothing, so the platform layer,
// whose native codes are pinned to it, does not depend on input.

#pragma once

namespace engine::core {

// A physical key, named by its USB HID keyboard usage ID (HID Usage Tables,
// Keyboard/Keypad page 0x07): the engine's own key vocabulary, defined by
// that standard rather than by whichever platform library is underneath.
// It is what input_bindings.json persists and what Lua's engine.KEY_*
// carries. The platform translates native key codes into it; a native key
// with no usage ID on the page never reaches input as a key.
using KeyScancode = int;
/// The highest usage ID on the keyboard page (Right GUI).
inline constexpr KeyScancode kMaxKeyCode = 0xE7;

// Gamepad button and axis codes: the engine's own vocabulary for scripts
// and persisted bindings. Their values match SDL_GAMEPAD_BUTTON_* and
// SDL_GAMEPAD_AXIS_* (pinned by static_asserts in the platform layer) so a
// binding written before the names existed keeps its meaning.
// clang-format off
inline constexpr int kGamepadButton_South         =  0;
inline constexpr int kGamepadButton_East          =  1;
inline constexpr int kGamepadButton_West          =  2;
inline constexpr int kGamepadButton_North         =  3;
inline constexpr int kGamepadButton_Back          =  4;
inline constexpr int kGamepadButton_Guide         =  5;
inline constexpr int kGamepadButton_Start         =  6;
inline constexpr int kGamepadButton_LeftStick     =  7;
inline constexpr int kGamepadButton_RightStick    =  8;
inline constexpr int kGamepadButton_LeftShoulder  =  9;
inline constexpr int kGamepadButton_RightShoulder = 10;
inline constexpr int kGamepadButton_DpadUp        = 11;
inline constexpr int kGamepadButton_DpadDown      = 12;
inline constexpr int kGamepadButton_DpadLeft      = 13;
inline constexpr int kGamepadButton_DpadRight     = 14;
inline constexpr int kGamepadAxis_LeftX           =  0;
inline constexpr int kGamepadAxis_LeftY           =  1;
inline constexpr int kGamepadAxis_RightX          =  2;
inline constexpr int kGamepadAxis_RightY          =  3;
inline constexpr int kGamepadAxis_LeftTrigger     =  4;
inline constexpr int kGamepadAxis_RightTrigger    =  5;
// clang-format on

// ----- Key Constants -------------------------------------------------------
// clang-format off
inline constexpr KeyScancode kKey_A         =   4;
inline constexpr KeyScancode kKey_B         =   5;
inline constexpr KeyScancode kKey_C         =   6;
inline constexpr KeyScancode kKey_D         =   7;
inline constexpr KeyScancode kKey_E         =   8;
inline constexpr KeyScancode kKey_F         =   9;
inline constexpr KeyScancode kKey_G         =  10;
inline constexpr KeyScancode kKey_H         =  11;
inline constexpr KeyScancode kKey_I         =  12;
inline constexpr KeyScancode kKey_J         =  13;
inline constexpr KeyScancode kKey_K         =  14;
inline constexpr KeyScancode kKey_L         =  15;
inline constexpr KeyScancode kKey_M         =  16;
inline constexpr KeyScancode kKey_N         =  17;
inline constexpr KeyScancode kKey_O         =  18;
inline constexpr KeyScancode kKey_P         =  19;
inline constexpr KeyScancode kKey_Q         =  20;
inline constexpr KeyScancode kKey_R         =  21;
inline constexpr KeyScancode kKey_S         =  22;
inline constexpr KeyScancode kKey_T         =  23;
inline constexpr KeyScancode kKey_U         =  24;
inline constexpr KeyScancode kKey_V         =  25;
inline constexpr KeyScancode kKey_W         =  26;
inline constexpr KeyScancode kKey_X         =  27;
inline constexpr KeyScancode kKey_Y         =  28;
inline constexpr KeyScancode kKey_Z         =  29;
inline constexpr KeyScancode kKey_1         =  30;
inline constexpr KeyScancode kKey_2         =  31;
inline constexpr KeyScancode kKey_3         =  32;
inline constexpr KeyScancode kKey_4         =  33;
inline constexpr KeyScancode kKey_5         =  34;
inline constexpr KeyScancode kKey_6         =  35;
inline constexpr KeyScancode kKey_7         =  36;
inline constexpr KeyScancode kKey_8         =  37;
inline constexpr KeyScancode kKey_9         =  38;
inline constexpr KeyScancode kKey_0         =  39;
inline constexpr KeyScancode kKey_Return    =  40;
inline constexpr KeyScancode kKey_Escape    =  41;
inline constexpr KeyScancode kKey_Backspace =  42;
inline constexpr KeyScancode kKey_Tab       =  43;
inline constexpr KeyScancode kKey_Space     =  44;
inline constexpr KeyScancode kKey_F1        =  58;
inline constexpr KeyScancode kKey_F2        =  59;
inline constexpr KeyScancode kKey_F3        =  60;
inline constexpr KeyScancode kKey_F4        =  61;
inline constexpr KeyScancode kKey_F5        =  62;
inline constexpr KeyScancode kKey_F6        =  63;
inline constexpr KeyScancode kKey_F7        =  64;
inline constexpr KeyScancode kKey_F8        =  65;
inline constexpr KeyScancode kKey_F9        =  66;
inline constexpr KeyScancode kKey_F10       =  67;
inline constexpr KeyScancode kKey_F11       =  68;
inline constexpr KeyScancode kKey_F12       =  69;
inline constexpr KeyScancode kKey_Delete    =  76;
inline constexpr KeyScancode kKey_Right     =  79;
inline constexpr KeyScancode kKey_Left      =  80;
inline constexpr KeyScancode kKey_Down      =  81;
inline constexpr KeyScancode kKey_Up        =  82;
inline constexpr KeyScancode kKey_LCtrl     = 224;
inline constexpr KeyScancode kKey_LShift    = 225;
inline constexpr KeyScancode kKey_LAlt      = 226;
// clang-format on

} // namespace engine::core
