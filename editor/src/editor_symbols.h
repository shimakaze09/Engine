// Facet's symbols: the editor's own icon set, drawn as vector paths
// through ImGui's draw list at whatever size and UI scale is asked, so a
// symbol is crisp at every scale with no image files and no SVG library.
// The drawings live in editor_symbol_paths.h; this is how panels name and
// draw them.

#pragma once

#include <cstddef>
#include <cstdint>

#include "imgui.h"

namespace engine::editor {

/// Every symbol, in the order of editor_symbol_paths.h's table.
enum class Symbol : std::uint8_t {
  Play,
  Pause,
  Step,
  Save,
  Undo,
  Redo,
  Move,
  Rotate,
  Scale,
  Local,
  World,
  Grid,
  Snap,
  Stats,
  Camera,
  Sun,
  Bulb,
  Spot,
  Entity,
  Mesh,
  Prefab,
  Script,
  Audio,
  Physics,
  Folder,
  Scene,
  Material,
  Texture,
  Search,
  Plus,
  Gear,
  Eye,
  Lock,
  Info,
  Warn,
  Error,
  Trash,
  Collapse,
  Follow,
  ChevronRight,
  ChevronDown,
  More,
  Terminal,
  Sidebar,
  Plug,
  Reveal,
  Filter,
  Link,
  Raise,
  Smooth,
  Flatten,
  Paint,
  Foliage,
  Navmesh,
  Keyframe,
  Curve,
  Bone,
  State,
  Loop,
  Template,
  Clock,
  Book,
  Variable,
  Back,
  Collider,
  Brush,
  FolderOpen,
  Person,
  Stop,
  File,
  /// A particle effect: a Particle System asset or emitter.
  Sparkle,
  /// The window's caption buttons.
  Minimize,
  Maximize,
  Restore,
  Close,
  Keyboard,
  Fog,
  /// A ray leaving a mirror: a Reflection Probe.
  Reflection,
  /// A lens in a viewfinder: a Scene Capture.
  Capture,
  /// What tunes the picture: a Post Volume and the profile it blends in.
  Sliders,
  Decal,
  /// The sun over the horizon: a Sky Light.
  Sky,
  Scatter,
  /// A way from one place to another: a Nav Agent.
  Route,
  Tag,
  /// Something between a view's corners: Frame Selected.
  Frame,
  Count,
};

/// Number of symbols.
inline constexpr std::size_t kSymbolCount =
    static_cast<std::size_t>(Symbol::Count);

/// The symbol's lowercase name, such as "play" or "folder-open". Never
/// null; Count and out-of-range values answer "".
const char *symbol_name(Symbol symbol) noexcept;

/// Finds a symbol by its exact name. False, with *out unchanged, for null
/// or an unknown name.
bool find_symbol(const char *name, Symbol *out) noexcept;

/// Draws `symbol` filling the square from `min` with side `size` pixels,
/// strokes 1.4/16 of the side (never under a pixel) and filled masses at
/// their own opacity times `color`'s alpha. Allocates only inside the draw
/// list's own buffers. Draws nothing for Count, a null list or a side
/// under one pixel. Main thread, inside a frame.
void draw_symbol(ImDrawList *list, Symbol symbol, ImVec2 min, float size,
                 ImU32 color) noexcept;

/// Lays out `symbol` as an item `size` pixels square at the cursor, drawn
/// in `color`, like ImGui::Image. Main thread, inside a window.
void symbol_item(Symbol symbol, float size, ImU32 color) noexcept;

/// How many path elements failed to parse when the table was read: zero in
/// a correct build, since every element is checked by
/// engine_unit_editor_symbols. Parses the table on first use.
std::size_t symbol_parse_failures() noexcept;

} // namespace engine::editor
