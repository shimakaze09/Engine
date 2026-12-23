// Implements the table of dockable panels (editor_panel_windows.h): their
// console variables, their windows and the default layout.

#include "editor_panel_windows.h"

#include "editor_facet_menus.h"
#include "editor_facet_tooltip.h"
#include "editor_theme.h"
#include "editor_window_frame.h"

#include "engine/core/cvar.h"
#include "engine/core/platform.h"

#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace engine::editor {

namespace {

// In the Window menu's order. The first panel of a place is the tab the
// default layout shows in front there.
constexpr std::array<PanelWindow, kEditorPanelCount> kPanels = {{
    {kSceneViewWindow, "editor.show_scene",
     "Show the Scene view, where the scene is edited (Window menu)",
     Symbol::Scene, PanelPlace::Centre, true, true},
    {kGameViewWindow, "editor.show_game",
     "Show the Game view, what the game's camera sees (Window menu)",
     Symbol::Camera, PanelPlace::Centre, true, true},
    {kEntitiesWindow, "editor.show_entities",
     "Show the Entities panel, the scene's hierarchy (Window menu)",
     Symbol::Entity, PanelPlace::Left},
    {kInspectorWindow, "editor.show_inspector",
     "Show the Inspector, the selection's properties (Window menu)",
     Symbol::Info, PanelPlace::Right},
    {kAssetsWindow, "editor.show_assets",
     "Show the Assets panel, the project's files (Window menu)", Symbol::Folder,
     PanelPlace::Bottom},
    {kLogWindow, "editor.show_log",
     "Show the Log and its command line (Window menu)", Symbol::Terminal,
     PanelPlace::Bottom},
    {"Rendering", "editor.show_rendering",
     "Show the Rendering panel, the renderer's settings (Window menu)",
     Symbol::Sparkle, PanelPlace::Right, false},
    {"Profiler", "editor.show_profiler",
     "Show the Profiler: frame times, CPU and memory (Window menu)",
     Symbol::Stats, PanelPlace::Bottom, false},
}};

/// Opens or closes `panel`; a change is kept with the layout.
void set_shown(EditorPanel panel, bool shown) noexcept {
  if (panel_shown(panel) == shown) {
    return;
  }
  static_cast<void>(core::cvar_set_bool(panel_window(panel).cvar, shown));
  if (ImGui::GetCurrentContext() != nullptr) {
    ImGui::MarkIniSettingsDirty();
  }
}

/// The dock node of an open panel of `panel`'s place, or 0 without one.
ImGuiID neighbour_dock(const PanelWindow &panel) noexcept {
  for (const PanelWindow &other : kPanels) {
    const ImGuiWindow *window =
        ((other.place == panel.place) && (&other != &panel))
            ? ImGui::FindWindowByName(other.name)
            : nullptr;
    if ((window != nullptr) && (window->DockId != 0U)) {
      return window->DockId;
    }
  }
  return 0U;
}

/// Docks a panel the layout does not know beside a neighbour, the first
/// time it opens; without one it floats, at the size the caller set for it
/// or a panel's.
void place_new_panel(const PanelWindow &panel) noexcept {
  if ((ImGui::FindWindowByName(panel.name) != nullptr) ||
      (ImGui::FindWindowSettingsByID(ImHashStr(panel.name)) != nullptr)) {
    return;
  }
  const bool sized =
      (GImGui->NextWindowData.HasFlags & ImGuiNextWindowDataFlags_HasSize) != 0;
  if (const ImGuiID beside = neighbour_dock(panel); beside != 0U) {
    ImGui::SetNextWindowDockID(beside, ImGuiCond_FirstUseEver);
  } else if (!sized) {
    ImGui::SetNextWindowSize(ImVec2(editor_px(400.0F), editor_px(520.0F)),
                             ImGuiCond_FirstUseEver);
  }
}

/// The menu a right-click on the panel's tab, the last item, opens.
void draw_tab_menu(EditorPanel panel) noexcept {
  if (!ImGui::BeginPopupContextItem("##panel_tab_menu")) {
    return;
  }
  if (menu_item(Symbol::Close, "Close")) {
    hide_panel(panel);
  }
  show_item_tooltip("Window > %s opens it again", panel_window(panel).name);
  ImGui::EndPopup();
}

/// The most of the dock space's width, or of its height, that a side takes
/// from the views.
constexpr float kMostSideWidth = 0.34F;
constexpr float kMostSideHeight = 0.40F;

/// The share of a dock space `whole` pixels long that a side takes: `share`
/// of it, widened to `least` pixels as far as `most` of it.
float side_share(float whole, float share, float least, float most) noexcept {
  return (whole <= 0.0F) ? share : std::clamp(least / whole, share, most);
}

/// The nodes the default layout docks panels into, one per PanelPlace.
struct PlaceNodes final {
  ImGuiID left = 0U;
  ImGuiID centre = 0U;
  ImGuiID right = 0U;
  ImGuiID bottom = 0U;

  ImGuiID at(PanelPlace place) const noexcept {
    switch (place) {
    case PanelPlace::Left:
      return left;
    case PanelPlace::Right:
      return right;
    case PanelPlace::Bottom:
      return bottom;
    case PanelPlace::Centre:
    default:
      return centre;
    }
  }
};

/// The ratio that splits `wanted` pixels off a dock node `whole` pixels long,
/// which ImGui divides without the separator.
float split_ratio(float wanted, float whole) noexcept {
  const float shared = whole - ImGui::GetStyle().DockingSeparatorSize;
  return std::clamp(wanted / std::max(shared, 1.0F), 0.0F, 1.0F);
}

/// Empties `dockspace` and splits it, at `size`, into the default places.
/// A share at the sides keeps a wide window's proportions; the pixels it is
/// widened to keep a small window's, or a large UI scale's, usable: an
/// Inspector row needs its label and three numbers side by side.
PlaceNodes split_default_places(ImGuiID dockspace, ImVec2 size) noexcept {
  ImGui::DockBuilderRemoveNode(dockspace);
  ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockspace, size);
  const float left =
      size.x * side_share(size.x, 0.20F, editor_px(180.0F), 0.25F);
  const float right =
      size.x * side_share(size.x, 0.22F, editor_px(340.0F), kMostSideWidth);
  const float bottom =
      size.y * side_share(size.y, 0.25F, editor_px(200.0F), kMostSideHeight);
  PlaceNodes nodes{};
  nodes.centre = dockspace;
  nodes.left = ImGui::DockBuilderSplitNode(nodes.centre, ImGuiDir_Left,
                                           split_ratio(left, size.x), nullptr,
                                           &nodes.centre);
  const float beside = size.x - ImGui::GetStyle().DockingSeparatorSize - left;
  nodes.right = ImGui::DockBuilderSplitNode(nodes.centre, ImGuiDir_Right,
                                            split_ratio(right, beside), nullptr,
                                            &nodes.centre);
  nodes.bottom = ImGui::DockBuilderSplitNode(nodes.centre, ImGuiDir_Down,
                                             split_ratio(bottom, size.y),
                                             nullptr, &nodes.centre);
  return nodes;
}

/// The id ImGui gives the tab of a window of `panel`'s name.
ImGuiID tab_id(const PanelWindow &panel) noexcept {
  return ImHashStr("#TAB", 0U, ImHashStr(panel.name));
}

/// The first open panel of the table that no tab hides where the layout
/// file has it, which is a view wherever one is open.
const PanelWindow &stored_front_panel() noexcept {
  for (std::size_t i = 0U; i < kPanels.size(); ++i) {
    const PanelWindow &panel = kPanels[i];
    const ImGuiWindowSettings *stored =
        ImGui::FindWindowSettingsByID(ImHashStr(panel.name));
    const ImGuiDockNode *node = (stored != nullptr)
                                    ? ImGui::DockBuilderGetNode(stored->DockId)
                                    : nullptr;
    if (panel_shown(static_cast<EditorPanel>(i)) &&
        ((node == nullptr) || (node->SelectedTabId == tab_id(panel)))) {
      return panel;
    }
  }
  return kPanels.front();
}

void build_default_layout(ImGuiID dockspace) noexcept {
  const PlaceNodes nodes =
      split_default_places(dockspace, ImGui::GetContentRegionAvail());
  // ImGui shows the tab docked first in each of these nodes, which are new.
  for (const PanelWindow &panel : kPanels) {
    ImGui::DockBuilderDockWindow(panel.name, nodes.at(panel.place));
  }
  ImGui::DockBuilderFinish(dockspace);
  // A running game keeps its view in front, and the keyboard with it. The
  // focus, which brings a tab to the front, goes to the view now when it
  // exists, else once the frame has drawn it.
  const EditorPanel view = (editor_session().playState == PlayState::Stopped)
                               ? EditorPanel::Scene
                               : EditorPanel::Game;
  ImGui::SetWindowFocus(panel_window(view).name);
  editor_session().pendingViewFocus = panel_window(view).name;
}

/// Builds the default layout into `dockspace`, in its host window, when it
/// needs one; on the first frame of a stored layout asks for its view's
/// focus.
void ensure_panel_layout(ImGuiID dockspace) noexcept {
  ImGuiStorage *storage = ImGui::GetStateStorage();
  const ImGuiID builtOnSplash = ImGui::GetID("DefaultLayoutBuiltOnSplash");
  const bool onSplash = core::platform_splash_shown();
  if (editor_session().layoutResetRequested) {
    editor_session().layoutResetRequested = false;
    for (std::size_t i = 0U; i < kPanels.size(); ++i) {
      set_shown(static_cast<EditorPanel>(i), kPanels[i].shownByDefault);
    }
  } else if ((ImGui::DockBuilderGetNode(dockspace) != nullptr) &&
             (onSplash || !storage->GetBool(builtOnSplash))) {
    // A docked panel keeps its width as the window grows, so only a layout
    // built at the splash's size is built again.
    if (ImGui::IsWindowAppearing() &&
        (editor_session().pendingViewFocus == nullptr)) {
      // Every panel takes the focus as it appears, so the one drawn last
      // would keep it, and ImGui then brings its tab to the front.
      editor_session().pendingViewFocus = stored_front_panel().name;
    }
    return;
  }
  build_default_layout(dockspace);
  storage->SetBool(builtOnSplash, onSplash);
}

/// Whether the author can size `window` by its edges, open now or not: a
/// window of its own, neither docked, nor a popup, nor one that sizes
/// itself.
bool is_floating_window(const ImGuiWindow &window) noexcept {
  constexpr ImGuiWindowFlags kNotFloating =
      ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup |
      ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoResize |
      ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_DockNodeHost;
  return ((window.Flags & kNotFloating) == 0) && (window.DockId == 0U);
}

/// The largest window that leaves a margin in the main viewport's work area.
ImVec2 most_window_size() noexcept {
  const ImVec2 work = ImGui::GetMainViewport()->WorkSize;
  const float margin = editor_px(24.0F) * 2.0F;
  return ImVec2(std::max(1.0F, work.x - margin),
                std::max(1.0F, work.y - margin));
}

/// `size`, cut to leave that margin.
ImVec2 fit_work_area(ImVec2 size) noexcept {
  const ImVec2 most = most_window_size();
  return ImVec2(std::min(size.x, most.x), std::min(size.y, most.y));
}

/// Gives the next window, on its first use, `size` and a place with `pivot`
/// of it at `at`, each unless whoever draws it has asked for one already.
void place_first_window(ImVec2 size, ImVec2 at, ImVec2 pivot) noexcept {
  const ImGuiNextWindowDataFlags asked = GImGui->NextWindowData.HasFlags;
  if ((asked & ImGuiNextWindowDataFlags_HasSize) == 0) {
    ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
  }
  if ((asked & ImGuiNextWindowDataFlags_HasPos) == 0) {
    ImGui::SetNextWindowPos(at, ImGuiCond_FirstUseEver, pivot);
  }
}

/// The UI scale the layout's sizes are for, and the one they are taken to.
struct ScaleChange final {
  float from = 1.0F;
  float to = 1.0F;
};

bool same_point(ImVec2 a, ImVec2 b) noexcept {
  return (a.x == b.x) && (a.y == b.y);
}

/// What is kept of the size of `id`, a window or a dock node; good until the
/// next call.
LayoutSize *kept_size(ImGuiID id) noexcept {
  ImVector<LayoutSize> &sizes = editor_session().layoutScale.sizes;
  LayoutSize *const kept = std::find_if(
      sizes.begin(), sizes.end(),
      [id](const LayoutSize &size) noexcept { return size.id == id; });
  if (kept != sizes.end()) {
    return kept;
  }
  LayoutSize fresh{};
  fresh.id = id;
  sizes.push_back(fresh);
  return &sizes.back();
}

/// What `size`, now `now`, becomes at the new scale, `most` at the most. What
/// it wants is worked out from its size at a scale of 1, which is kept until
/// the author sizes it: a size cut to the room it had is then its own again
/// when the scale comes back, and going to and fro adds up no rounding.
ImVec2 rescaled(LayoutSize *size, ImVec2 now, ScaleChange change,
                ImVec2 most) noexcept {
  if (!same_point(size->given, now)) {
    size->atOne = ImVec2(now.x / change.from, now.y / change.from);
  }
  // Whole pixels, as ImGui keeps a window's size.
  size->given = ImVec2(
      std::min(std::round(size->atOne.x * change.to), std::floor(most.x)),
      std::min(std::round(size->atOne.y * change.to), std::floor(most.y)));
  return size->given;
}

/// Where something floating stands.
struct FloatingPlace final {
  ImVec2 at{};
  ImVec2 size{};
};

/// Where `id`, which floats at `now`, stands at the new scale: about the same
/// middle, moved as far as it takes to lie whole in the main viewport's work
/// area. The middle is kept like the size, so what had to move comes back.
FloatingPlace rescaled_place(ImGuiID id, FloatingPlace now,
                             ScaleChange change) noexcept {
  LayoutSize *const kept = kept_size(id);
  if (!same_point(kept->put, now.at) || !same_point(kept->given, now.size)) {
    kept->middle =
        ImVec2(now.at.x + (now.size.x * 0.5F), now.at.y + (now.size.y * 0.5F));
  }
  const ImVec2 size = rescaled(kept, now.size, change, most_window_size());
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  const ImVec2 first = viewport->WorkPos;
  const ImVec2 last(first.x + std::max(0.0F, viewport->WorkSize.x - size.x),
                    first.y + std::max(0.0F, viewport->WorkSize.y - size.y));
  // Whole pixels, as ImGui keeps a window's place.
  kept->put = ImVec2(
      std::floor(std::clamp(kept->middle.x - (size.x * 0.5F), first.x, last.x)),
      std::floor(
          std::clamp(kept->middle.y - (size.y * 0.5F), first.y, last.y)));
  return FloatingPlace{kept->put, size};
}

/// Rescales the sides docked around the centre, in a dock space `room`
/// large. ImGui keeps their sizes and gives the centre what they leave, so
/// one grows no larger than the most the default layout gives it, unless it
/// is larger already.
void rescale_sides(ScaleChange change, ImVec2 room) noexcept {
  const ImGuiDockNode *inner = nullptr;
  for (const ImGuiStoragePair &entry : GImGui->DockContext.Nodes.Data) {
    const auto *node = static_cast<const ImGuiDockNode *>(entry.val_p);
    if ((node != nullptr) && node->IsCentralNode()) {
      inner = node;
    }
  }
  // Every split over the centre has the centre on one hand and a side on the
  // other.
  for (; (inner != nullptr) && (inner->ParentNode != nullptr);
       inner = inner->ParentNode) {
    const ImGuiDockNode &split = *inner->ParentNode;
    ImGuiDockNode *side =
        split.ChildNodes[(split.ChildNodes[0] == inner) ? 1 : 0];
    if (side == nullptr) {
      continue;
    }
    const ImGuiAxis axis = split.SplitAxis;
    const float now = side->SizeRef[axis];
    const float most =
        room[axis] * ((axis == ImGuiAxis_X) ? kMostSideWidth : kMostSideHeight);
    side->SizeRef[axis] = rescaled(kept_size(side->ID), ImVec2(now, 0.0F),
                                   change, ImVec2(std::max(now, most), 0.0F))
                              .x;
  }
}

/// Rescales `window`, which floats.
void rescale_window(ImGuiWindow &window, ScaleChange change) noexcept {
  const FloatingPlace place = rescaled_place(
      window.ID, FloatingPlace{window.Pos, window.SizeFull}, change);
  ImGui::SetWindowSize(&window, place.size);
  ImGui::SetWindowPos(&window, place.at);
}

/// Rescales the groups of panels docked to each other and floating. Their
/// panels share the group's size, so they keep their shares of it.
void rescale_floating_groups(ScaleChange change) noexcept {
  for (const ImGuiStoragePair &entry : GImGui->DockContext.Nodes.Data) {
    const auto *node = static_cast<const ImGuiDockNode *>(entry.val_p);
    if ((node == nullptr) || !node->IsFloatingNode()) {
      continue;
    }
    if (node->IsLeafNode() && (node->Windows.Size == 1)) {
      // ImGui shows the last window of a group as itself and sizes the group
      // by it.
      rescale_window(*node->Windows[0], change);
      continue;
    }
    if ((node->Size.x <= 0.0F) || (node->Size.y <= 0.0F)) {
      continue;
    }
    const FloatingPlace place =
        rescaled_place(node->ID, FloatingPlace{node->Pos, node->Size}, change);
    ImGui::DockBuilderSetNodePos(node->ID, place.at);
    ImGui::DockBuilderSetNodeSize(node->ID, place.size);
  }
}

/// Rescales the windows the layout file holds that no one has opened since
/// the editor started, which ImGui knows by their settings alone.
void rescale_stored_windows(ScaleChange change) noexcept {
  ImGuiContext &g = *GImGui;
  const ImVec2 origin = ImGui::GetMainViewport()->Pos;
  for (ImGuiWindowSettings *stored = g.SettingsWindows.begin();
       stored != nullptr; stored = g.SettingsWindows.next_chunk(stored)) {
    if (stored->WantDelete || stored->IsChild || (stored->DockId != 0U) ||
        (stored->Size.x <= 0) || (stored->Size.y <= 0) ||
        (ImGui::FindWindowByID(stored->ID) != nullptr)) {
      continue;
    }
    const FloatingPlace now{
        ImVec2(origin.x + static_cast<float>(stored->Pos.x),
               origin.y + static_cast<float>(stored->Pos.y)),
        ImVec2(static_cast<float>(stored->Size.x),
               static_cast<float>(stored->Size.y))};
    const FloatingPlace place = rescaled_place(stored->ID, now, change);
    stored->Size = ImVec2ih(place.size);
    stored->Pos =
        ImVec2ih(ImVec2(place.at.x - origin.x, place.at.y - origin.y));
  }
}

/// Takes the layout's sizes to the UI scale of this frame, in a dock space
/// `room` large, when they are for another. Not behind the splash, whose
/// window is smaller than the one they have to fit.
void match_layout_to_scale(ImVec2 room) noexcept {
  if (core::platform_splash_shown()) {
    return;
  }
  LayoutScaleState &layout = editor_session().layoutScale;
  const ScaleChange change{layout.scale, editor_session().uiScale};
  layout.scale = change.to;
  if ((change.from <= 0.0F) || (change.from == change.to)) {
    return;
  }
  rescale_sides(change, room);
  rescale_floating_groups(change);
  for (ImGuiWindow *window : GImGui->Windows) {
    if (is_floating_window(*window)) {
      rescale_window(*window, change);
    }
  }
  rescale_stored_windows(change);
  ImGui::MarkIniSettingsDirty();
}

} // namespace

const PanelWindow &panel_window(EditorPanel panel) noexcept {
  const auto index = static_cast<std::size_t>(panel);
  return kPanels[(index < kPanels.size()) ? index : 0U];
}

void register_panel_cvars() noexcept {
  for (const PanelWindow &panel : kPanels) {
    static_cast<void>(
        core::cvar_register_bool(panel.cvar, panel.shownByDefault, panel.help));
  }
}

bool panel_shown(EditorPanel panel) noexcept {
  const PanelWindow &row = panel_window(panel);
  return core::cvar_get_bool(row.cvar, row.shownByDefault);
}

bool panel_on_screen(EditorPanel panel) noexcept {
  const ImGuiWindow *window =
      panel_shown(panel) ? ImGui::FindWindowByName(panel_window(panel).name)
                         : nullptr;
  return (window != nullptr) && window->WasActive &&
         (!window->DockIsActive || window->DockTabIsVisible);
}

void show_panel(EditorPanel panel) noexcept {
  set_shown(panel, true);
  editor_session().pendingViewFocus = panel_window(panel).name;
}

void hide_panel(EditorPanel panel) noexcept { set_shown(panel, false); }

bool begin_panel(EditorPanel panel, ImGuiWindowFlags flags) noexcept {
  if (!panel_shown(panel)) {
    return false;
  }
  const PanelWindow &row = panel_window(panel);
  place_new_panel(row);
  if (row.reachesEdges) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
  }
  bool open = true;
  const bool visible =
      ImGui::Begin(row.name, row.shownByDefault ? nullptr : &open, flags);
  if (row.reachesEdges) {
    ImGui::PopStyleVar();
  }
  if (!open) {
    hide_panel(panel);
  }
  if (!visible) {
    ImGui::End();
    return false;
  }
  draw_tab_menu(panel);
  return true;
}

ImGuiID draw_dock_space() noexcept {
  const WindowRoom room = room_under_bars();
  ImGui::SetNextWindowPos(room.pos);
  ImGui::SetNextWindowSize(room.size);
  ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

  const float gap = ImGui::GetStyle().DockingSeparatorSize;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(gap, gap));
  // The canvas fills the host and shows through the splitters between
  // panels at rest, which ImGui paints in the border colour.
  ImGui::PushStyleColor(ImGuiCol_WindowBg,
                        theme_color_vec4(current_theme_tokens().canvas));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0F, 0.0F, 0.0F, 0.0F));
  ImGui::Begin("##DockSpaceHost", nullptr, kFlags);
  ImGui::PopStyleVar(3);

  const ImGuiID dockspace = ImGui::GetID("EditorDockSpace");
  match_layout_to_scale(ImGui::GetContentRegionAvail());
  ensure_panel_layout(dockspace);
  ImGui::DockSpace(dockspace, ImVec2(0.0F, 0.0F), ImGuiDockNodeFlags_None);
  ImGui::PopStyleColor(2);
  ImGui::End();
  return dockspace;
}

void apply_panel_focus() noexcept {
  if (editor_session().pendingViewFocus == nullptr) {
    return;
  }
  ImGui::SetWindowFocus(editor_session().pendingViewFocus);
  editor_session().pendingViewFocus = nullptr;
}

void request_layout_reset() noexcept {
  editor_session().layoutResetRequested = true;
}

void place_window_centred(ImVec2 size) noexcept {
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  place_first_window(
      fit_work_area(size),
      ImVec2(viewport->WorkPos.x + (viewport->WorkSize.x * 0.5F),
             viewport->WorkPos.y + (viewport->WorkSize.y * 0.5F)),
      ImVec2(0.5F, 0.5F));
}

void place_window_beside_inspector(ImVec2 size) noexcept {
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  const ImVec2 fitted = fit_work_area(size);
  const float gap = editor_px(16.0F);
  float right = viewport->WorkPos.x + viewport->WorkSize.x - gap;
  const ImGuiWindow *inspector = ImGui::FindWindowByName(kInspectorWindow);
  if ((inspector != nullptr) && inspector->WasActive &&
      (inspector->Pos.x - gap - fitted.x >= viewport->WorkPos.x)) {
    right = inspector->Pos.x - gap;
  }
  // Below the view's tab and toolbar, which stay in reach.
  const float top =
      std::min(viewport->WorkPos.y + editor_px(80.0F),
               viewport->WorkPos.y + viewport->WorkSize.y - gap - fitted.y);
  place_first_window(fitted, ImVec2(right, top), ImVec2(1.0F, 0.0F));
}

} // namespace engine::editor
