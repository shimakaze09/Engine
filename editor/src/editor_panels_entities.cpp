// Implements the Entities panel (editor_panels_entities.h): its search and
// creation button, the scene's row, and the entity tree with its renaming,
// menus and drag and drop.

#include "editor_panels_entities.h"

#include "editor_asset_place.h"
#include "editor_commands.h"
#include "editor_entity_menus.h"
#include "editor_entity_rename.h"
#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_hierarchy_walk.h"
#include "editor_panel_windows.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"

#include "engine/core/string_util.h"
#include "engine/runtime/world.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace engine::editor {

/// Hard bound on hierarchy tree nesting drawn per frame; deeper nodes
/// render as leaves so corrupted or absurdly deep parent chains cannot
/// grow the render call stack without limit.
constexpr std::size_t kMaxHierarchyDrawDepth = 64U;

/// The popup that offers what can be created.
constexpr const char *kCreateMenu = "entities_create_menu";

/// An edit a hierarchy row asked for. It is applied once the walk ends:
/// the walk follows the world's child links, which an edit made mid-walk
/// would rewrite under it.
struct PendingHierarchyEdit final {
  enum class Kind : std::uint8_t { None, Action, Menu, Reparent, PlaceAsset };
  Kind kind = Kind::None;
  EditorAction action = EditorAction::Count;
  /// What a row's right-click menu asked for, and where it creates.
  EntityMenuChoice menu{};
  EntitySpawnPlacement placement{};
  runtime::Entity target{};
  runtime::Entity newParent{};
  /// An asset dropped on a row, placed as that row's child.
  AssetPlacePayload asset{};
};

/// An entity to bring into view, and the rows over it that have to be open
/// for its own to show.
struct RevealedEntity final {
  runtime::Entity entity = runtime::kInvalidEntity;
  std::array<runtime::Entity, kMaxHierarchyDrawDepth> parents{};
  std::size_t parentCount = 0U;

  bool lies_under(runtime::Entity row) const noexcept {
    const auto end = parents.begin() + parentCount;
    return std::find(parents.begin(), end, row) != end;
  }
};

/// The entity to bring into view this frame: the one whose renaming starts,
/// or one selected since the rows were last drawn, in the Scene view or by a
/// command, whose row a closed parent or the scrolling may hide.
static RevealedEntity entity_to_reveal() noexcept {
  const runtime::World &world = *editor_session().world;
  const EntityRenameState &rename = entity_rename_state();
  RevealedEntity revealed{};
  if (rename.focusPending) {
    revealed.entity = world.find_entity_by_persistent_id(rename.target);
  } else if (selected_entity() != editor_session().entities.shownSelection) {
    revealed.entity = selected_entity();
  }
  runtime::Entity at = revealed.entity;
  while ((at != runtime::kInvalidEntity) &&
         (revealed.parentCount < revealed.parents.size())) {
    runtime::Transform transform{};
    const bool placed = world.get_transform(at, &transform);
    at = placed ? world.find_entity_by_persistent_id(transform.parentId)
                : runtime::kInvalidEntity;
    if (at != runtime::kInvalidEntity) {
      revealed.parents[revealed.parentCount++] = at;
    }
  }
  return revealed;
}

/// One row of the tree.
struct EntityRow final {
  runtime::Entity entity{};
  /// The row's ImGui id, which a new name does not change.
  char id[32] = {};
  char name[kEntityLabelSize] = {};
  bool hasChildren = false;
  bool selected = false;
  bool renaming = false;
};

/// The side of the symbol a row draws before its name, and the room between
/// the two and at the row's end.
static float entity_symbol_side() noexcept { return editor_px(16.0F); }
static float entity_symbol_gap() noexcept { return editor_px(6.0F); }

/// Makes the items until pop_row_style rows: a little taller than their text
/// and close to their neighbours.
static void push_row_style() noexcept {
  ImGui::PushStyleVarY(ImGuiStyleVar_FramePadding, editor_px(3.0F));
  ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, editor_px(2.0F));
}

static void pop_row_style() noexcept { ImGui::PopStyleVar(2); }

/// Adds the row's tree node and returns whether it is open. The node shows
/// nothing of its own: draw_entity_row_face draws the row over it. Nor does
/// it nest what follows, which would make a child's id, and so whether it is
/// open, depend on its parent and be lost when it moves to another.
static bool add_entity_node(const EntityRow &row) noexcept {
  ImGuiTreeNodeFlags flags =
      ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
      ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_FramePadding |
      ImGuiTreeNodeFlags_NoTreePushOnOpen;
  if (!row.hasChildren) {
    flags |= ImGuiTreeNodeFlags_Leaf;
  }
  if (row.renaming) {
    // The pointer over the name field, which lies on the row, is the
    // field's.
    ImGui::SetNextItemAllowOverlap();
  }
  push_row_style();
  ImGui::PushStyleColor(ImGuiCol_Text, theme_color_vec4(0x00000000U));
  const bool open = ImGui::TreeNodeEx(row.id, flags);
  ImGui::PopStyleColor();
  pop_row_style();
  return open;
}

/// Draws the row over its node, the last item: the chevron of one with
/// children, the entity's symbol and, unless it is being renamed, its name,
/// cut where the row ends and then whole on hover. Returns where the name
/// starts on the screen.
static float draw_entity_row_face(const EntityRow &row, bool open) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const float height = max.y - min.y;
  if (row.hasChildren) {
    draw_row_chevron(min, height, open,
                     row_ink(row.selected, tokens.textTertiary));
  }
  const float side = entity_symbol_side();
  const float symbolX = min.x + ImGui::GetTreeNodeToLabelSpacing();
  draw_symbol(ImGui::GetWindowDrawList(),
              entity_type_symbol(
                  entity_type_facts(*editor_session().world, row.entity)),
              ImVec2(symbolX, min.y + ((height - side) * 0.5F)), side,
              row_ink(row.selected, tokens.icon));
  const ImVec2 name(symbolX + side + entity_symbol_gap(),
                    min.y + ((height - ImGui::GetFontSize()) * 0.5F));
  if (row.renaming) {
    return name.x;
  }
  const float right = max.x - entity_symbol_gap();
  static_cast<void>(draw_cut_text(
      row.name, nullptr, name, right,
      theme_color_vec4(row.selected ? current_accent_colors().onBase
                                    : tokens.text)));
  if ((name.x + ImGui::CalcTextSize(row.name).x) > right) {
    show_item_tooltip("%s", row.name);
  }
  return name.x;
}

/// Draws the text field of a row being renamed in the place of its name,
/// which starts at `nameX` on the screen: Enter or clicking away commits,
/// Escape cancels.
static void draw_rename_field(const EntityRow &row, float nameX) noexcept {
  EntityRenameState &rename = entity_rename_state();
  // Less than the room between the symbol and the name, so the name stays
  // where it is and the field's edge clears the symbol.
  const float inset = editor_px(4.0F);
  ImGui::PushID(row.id);
  push_row_style();
  ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, inset);
  ImGui::SameLine();
  ImGui::SetCursorScreenPos(
      ImVec2(nameX - inset, ImGui::GetCursorScreenPos().y));
  if (rename.focusPending) {
    ImGui::SetKeyboardFocusHere();
    rename.focusPending = false;
  }
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  const bool entered = ImGui::InputText(
      "##rename", rename.buffer, sizeof(rename.buffer),
      ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  if (entered) {
    static_cast<void>(commit_entity_rename());
  } else if (ImGui::IsItemDeactivated()) {
    // The field lets go of Escape in the frame it is pressed.
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      cancel_entity_rename();
    } else {
      static_cast<void>(commit_entity_rename());
    }
  }
  ImGui::PopStyleVar();
  pop_row_style();
  ImGui::PopID();
}

/// The row's right-click menu. A right-click selects the row first, so the
/// actions and the Edit menu's act on the same entity: each acts on the
/// selection, and a child is created under this row.
static void draw_entity_row_menu(const EntityRow &row,
                                 PendingHierarchyEdit &pending) noexcept {
  if (!ImGui::BeginPopupContextItem(row.id)) {
    return;
  }
  if (!is_entity_selected(row.entity) && (selected_entity() != row.entity)) {
    select_entity(row.entity, false);
  }
  const EntityMenuChoice choice = draw_entity_menu_items();
  if (choice.kind != EntityMenuChoice::Kind::None) {
    pending.kind = PendingHierarchyEdit::Kind::Menu;
    pending.menu = choice;
    pending.placement.parent = row.entity;
  }
  ImGui::EndPopup();
}

/// Takes what is dropped on the last item, the row of `parent` or, for no
/// entity, the space under the rows: another row, whose entity becomes its
/// child or a root, or a dragged asset, placed there.
static void accept_entity_drop(runtime::Entity parent,
                               PendingHierarchyEdit &pending) noexcept {
  if (!ImGui::BeginDragDropTarget()) {
    return;
  }
  if (const ImGuiPayload *payload =
          ImGui::AcceptDragDropPayload("ENTITY_INDEX")) {
    const std::uint32_t droppedIndex =
        *static_cast<const std::uint32_t *>(payload->Data);
    const runtime::Entity dropped =
        editor_session().world->find_entity_by_index(droppedIndex);
    if ((dropped != runtime::kInvalidEntity) && (dropped != parent) &&
        world_is_editable()) {
      pending.kind = PendingHierarchyEdit::Kind::Reparent;
      pending.target = dropped;
      pending.newParent = parent;
    }
  }
  if (accept_asset_place_payload(&pending.asset)) {
    pending.kind = PendingHierarchyEdit::Kind::PlaceAsset;
    pending.placement = EntitySpawnPlacement{};
    pending.placement.parent = parent;
  }
  ImGui::EndDragDropTarget();
}

/// Offers the row, the last item, to be dragged onto another row, whose child
/// it becomes. Every row in every frame, also one the list has scrolled out of
/// sight: ImGui shows what is dragged only while its source is drawn.
static void offer_entity_drag(runtime::Entity entity) noexcept {
  if (!ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
    return;
  }
  ImGui::SetDragDropPayload("ENTITY_INDEX", &entity.index,
                            sizeof(entity.index));
  char name[kEntityLabelSize] = {};
  entity_display_label(*editor_session().world, entity, name, sizeof(name));
  ImGui::TextUnformatted(name);
  ImGui::EndDragDropSource();
}

/// What the mouse does to the row, the last item: a click selects it, and
/// with Ctrl adds it to the selection or takes it out; a double-click frames
/// it in the Scene view, as in Unity; and what is dragged onto it becomes its
/// child.
static void handle_entity_row_mouse(const EntityRow &row,
                                    PendingHierarchyEdit &pending) noexcept {
  const bool toggled = ImGui::IsItemToggledOpen();
  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !toggled) {
    select_entity(row.entity, ImGui::GetIO().KeyCtrl);
  }
  if (ImGui::IsItemHovered() &&
      ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !toggled) {
    select_entity(row.entity, false);
    pending.kind = PendingHierarchyEdit::Kind::Action;
    pending.action = EditorAction::FrameSelected;
  }
  accept_entity_drop(row.entity, pending);
}

/// Draws one hierarchy row with selection, its context menu and drag-drop
/// reparenting; returns whether it is open, so that its children follow.
static bool draw_entity_row(runtime::Entity entity, bool hasChildren,
                            const RevealedEntity &revealed,
                            PendingHierarchyEdit &pending) noexcept {
  EntityRow row{};
  row.entity = entity;
  std::snprintf(row.id, sizeof(row.id), "###entity_%u", entity.index);
  row.hasChildren = hasChildren;
  row.renaming = entity_rename_active_for(entity);
  row.selected = !row.renaming &&
                 (is_entity_selected(entity) || (selected_entity() == entity));
  if (revealed.lies_under(entity)) {
    ImGui::SetNextItemOpen(true);
  }
  const bool open = add_entity_node(row);
  if (revealed.entity == entity) {
    ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleCenterY);
  }
  if (row.renaming) {
    draw_rename_field(row, draw_entity_row_face(row, open));
    return open;
  }
  draw_entity_row_menu(row, pending);
  offer_entity_drag(entity);
  if (!ImGui::IsItemVisible()) {
    // Scrolled out of sight, so there is nothing of it to draw, and the
    // mouse is not on it.
    return open;
  }
  entity_display_label(*editor_session().world, entity, row.name,
                       sizeof(row.name));
  row_pill(row.selected);
  static_cast<void>(draw_entity_row_face(row, open));
  handle_entity_row_mouse(row, pending);
  return open;
}

/// Whether what the editor calls `entity` holds `filter`, in any case.
static bool entity_matches(runtime::Entity entity,
                           const char *filter) noexcept {
  char label[kEntityLabelSize] = {};
  entity_display_label(*editor_session().world, entity, label, sizeof(label));
  return core::contains_ignoring_case(label, filter);
}

/// How far in the row of an entity `depth` levels down starts: one step a
/// level, until little more than its symbol and the first letters of its name
/// would fit. The levels past that share one edge, since in a panel too
/// narrow for both a name says more than its exact depth.
static float row_indent(std::size_t depth) noexcept {
  const float most =
      std::max(0.0F, ImGui::GetContentRegionAvail().x - editor_px(100.0F));
  return std::min(static_cast<float>(depth) * ImGui::GetStyle().IndentSpacing,
                  most);
}

/// The rows: every root entity as a tree, or, while the search holds
/// text, every matching entity as one flat list; a line saying so where
/// there is none.
static void draw_entity_rows(PendingHierarchyEdit &pending) noexcept {
  const RevealedEntity revealed = entity_to_reveal();
  const char *filter = editor_session().entities.filter;
  bool any = false;
  if (filter[0] == '\0') {
    walk_entity_hierarchy(
        *editor_session().world, kMaxHierarchyDrawDepth,
        [&](runtime::Entity entity, std::size_t depth,
            bool hasChildren) noexcept {
          any = true;
          ImGui::SetCursorPosX(ImGui::GetCursorPosX() + row_indent(depth));
          return draw_entity_row(entity, hasChildren, revealed, pending);
        },
        [](runtime::Entity) noexcept {});
    if (!any) {
      empty_state(Symbol::Entity, "No entities yet",
                  "Create one with the + button or a right-click here.");
    }
    return;
  }
  editor_session().world->for_each_alive([&](runtime::Entity entity) noexcept {
    // One being renamed is listed whatever its name is, since its row holds
    // the field the new one is typed in.
    if (!entity_matches(entity, filter) && !entity_rename_active_for(entity)) {
      return;
    }
    any = true;
    static_cast<void>(draw_entity_row(entity, false, revealed, pending));
  });
  if (!any) {
    empty_state(Symbol::Search, "No entity has this in its name", nullptr);
  }
}

/// The scene's own row over its entities, as Unity's Hierarchy heads them
/// with the scene: its symbol, its name and, while it has unsaved changes,
/// a dot, which hovering explains. It stays in place while the rows scroll,
/// since the dot is what says that the scene needs saving.
static void draw_scene_row() noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const float inset = ImGui::GetStyle().FramePadding.x;
  const float side = entity_symbol_side();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight());
  ImGui::Dummy(size);
  draw_symbol(ImGui::GetWindowDrawList(), Symbol::Scene,
              ImVec2(at.x + inset, at.y + ((size.y - side) * 0.5F)), side,
              theme_color_u32(tokens.icon));
  const char *name = scene_document_display_name();
  const bool edited = scene_document_is_dirty();
  const float dot = editor_px(3.0F);
  const float dotGap = editor_px(5.0F);
  const float right = at.x + size.x - entity_symbol_gap() -
                      (edited ? (dotGap + (dot * 2.0F)) : 0.0F);
  const ImVec2 text(at.x + inset + side + entity_symbol_gap(),
                    at.y + ((size.y - ImGui::GetFontSize()) * 0.5F));
  push_title_font();
  const bool cut = (text.x + ImGui::CalcTextSize(name).x) > right;
  const float end =
      draw_cut_text(name, nullptr, text, right, theme_color_vec4(tokens.text));
  pop_title_font();
  if (edited) {
    ImGui::GetWindowDrawList()->AddCircleFilled(
        ImVec2(end + dotGap + dot, at.y + (size.y * 0.5F)), dot,
        theme_color_u32(tokens.textSecondary));
    ImGui::LogText(" (edited)");
  }
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    return;
  }
  if (cut) {
    show_tooltip("%s", name);
  }
  if (edited) {
    char save[96] = {};
    add_tooltip("%s", action_tooltip(save, sizeof(save),
                                     "Unsaved changes. Save the scene",
                                     EditorAction::SaveScene));
  }
}

void same_line_if_button_fits(const char *nextButtonLabel) noexcept {
  const ImGuiWindow *window = ImGui::GetCurrentWindow();
  if ((window == nullptr) || (nextButtonLabel == nullptr)) {
    return;
  }
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttonWidth =
      ImGui::CalcTextSize(nextButtonLabel, nullptr, true).x +
      (style.FramePadding.x * 2.0F);
  const float nextLeft = ImGui::GetItemRectMax().x + style.ItemSpacing.x;
  if (nextLeft + buttonWidth <= window->WorkRect.Max.x) {
    ImGui::SameLine();
  }
}

/// The Entities panel's toolbar: the search over entity names, and the
/// one creation button, as Unity's Hierarchy has its "+", which opens the
/// menu right-clicking the panel's empty space opens, so a newcomer finds
/// creation without knowing to right-click.
static void draw_entities_toolbar() noexcept {
  const float side = ImGui::GetFrameHeight();
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  char *filter = editor_session().entities.filter;
  static_cast<void>(search_field(
      "##entities_search", "Search", filter, sizeof(EntitiesPanelState::filter),
      std::max(side, ImGui::GetContentRegionAvail().x - side - gap)));
  ImGui::SameLine(0.0F, gap);
  SymbolButton create{};
  create.id = "##entities_create";
  create.symbol = Symbol::Plus;
  create.enabled = world_is_editable();
  create.tooltip = "Create an entity (also on right-click in the panel's "
                   "empty space)";
  if (symbol_button(create)) {
    ImGui::OpenPopup(kCreateMenu);
  }
}

/// The rows, which scroll under the toolbar and the scene's row, and the
/// space under them, where what is dropped becomes a root.
static void draw_entity_tree(PendingHierarchyEdit &pending) noexcept {
  ImGui::BeginChild("##entities_rows");
  begin_rows();
  draw_entity_rows(pending);
  end_rows();
  // What a row selected is in view already.
  editor_session().entities.shownSelection = selected_entity();
  const ImVec2 rest = ImGui::GetContentRegionAvail();
  ImGui::Dummy(ImVec2(rest.x, std::max(rest.y, editor_px(24.0F))));
  accept_entity_drop(runtime::kInvalidEntity, pending);
  ImGui::EndChild();
}

/// The creation menu, which the toolbar's button opens, and a right-click
/// anywhere in the panel but on a row or a control, as in Unity's Hierarchy,
/// and but on its title bar, which has opened its own.
static void draw_create_menu() noexcept {
  constexpr ImGuiHoveredFlags kInPanel =
      ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_NoPopupHierarchy |
      ImGuiHoveredFlags_AllowWhenBlockedByPopup;
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
      ImGui::IsWindowHovered(kInPanel) && !ImGui::IsAnyItemHovered()) {
    ImGui::OpenPopup(kCreateMenu, ImGuiPopupFlags_NoOpenOverExistingPopup);
  }
  if (!ImGui::BeginPopup(kCreateMenu)) {
    return;
  }
  const EntityMenuChoice choice = draw_empty_space_menu_items();
  ImGui::EndPopup();
  static_cast<void>(run_entity_menu_choice(choice, EntitySpawnPlacement{}));
}

/// Makes the edit a row or a drop asked for.
static void apply_hierarchy_edit(const PendingHierarchyEdit &pending) noexcept {
  switch (pending.kind) {
  case PendingHierarchyEdit::Kind::Action:
    static_cast<void>(run_editor_action(pending.action));
    break;
  case PendingHierarchyEdit::Kind::Menu:
    static_cast<void>(run_entity_menu_choice(pending.menu, pending.placement));
    break;
  case PendingHierarchyEdit::Kind::Reparent:
    static_cast<void>(execute_reparent(pending.target, pending.newParent));
    break;
  case PendingHierarchyEdit::Kind::PlaceAsset:
    static_cast<void>(
        execute_asset_instantiate(pending.asset, pending.placement));
    break;
  case PendingHierarchyEdit::Kind::None:
  default:
    break;
  }
}

void draw_entities_panel() noexcept {
  if (!begin_panel(EditorPanel::Entities)) {
    return;
  }

  if (editor_session().world == nullptr) {
    ImGui::TextUnformatted("No world attached");
    ImGui::End();
    return;
  }

  prune_entity_selection();
  draw_entities_toolbar();
  draw_scene_row();
  PendingHierarchyEdit pending{};
  draw_entity_tree(pending);
  draw_create_menu();
  apply_hierarchy_edit(pending);
  ImGui::End();
}

} // namespace engine::editor
