// Implements the Inspector's Tags row: the typed-tag rule and the row that
// edits the selected entity's tags through the command history.

#include "editor_entity_tags.h"

#include "editor_commands.h"
#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui.h"

#include <cfloat>

namespace engine::editor {

namespace {

/// The tag being typed, and why the last add was refused; both belong to
/// the entity they were typed for and are cleared when it changes.
struct TagEditState final {
  runtime::Entity entity{};
  char typed[runtime::TagSetComponent::kMaxTagLength + 8U] = {};
  const char *problem = nullptr;
};
TagEditState g_edit{};

} // namespace

void commit_entity_tags(runtime::Entity entity,
                        const runtime::TagSetComponent *before,
                        const runtime::TagSetComponent &after) noexcept {
  if (before == nullptr) {
    if (after.count > 0U) {
      ComponentEditSnapshot added{};
      added.tagSet = after;
      execute_component_add(entity, ComponentEditType::Tags, added);
    }
    return;
  }
  if (after.count == 0U) {
    execute_component_remove(entity, ComponentEditType::Tags);
    return;
  }
  ComponentEditSnapshot from{};
  from.tagSet = *before;
  ComponentEditSnapshot to{};
  to.tagSet = after;
  if (inspector_stage_component_edit(entity, ComponentEditType::Tags, from,
                                     to)) {
    inspector_commit_pending_edit();
  }
}

const char *apply_typed_tag(const runtime::TagSetComponent &current,
                            const char *typed,
                            runtime::TagSetComponent *out) noexcept {
  *out = current;
  switch (runtime::tag_set_add(out, typed)) {
  case runtime::TagSetAdd::Added:
  case runtime::TagSetAdd::AlreadyPresent:
    return nullptr;
  case runtime::TagSetAdd::InvalidTag:
    *out = current;
    return "A tag takes letters, digits, '_', '-' and '.' but no spaces, and "
           "at most 31 of them. A letter beyond A to Z counts as 2 or more.";
  case runtime::TagSetAdd::Full:
    *out = current;
    return "An entity carries at most 8 tags.";
  }
  *out = current;
  return nullptr;
}

namespace {

/// The entity's tags as chips, which a click removes while `editable`.
/// Returns whether any was drawn.
bool draw_tag_chips(runtime::Entity entity,
                    const runtime::TagSetComponent &tags,
                    bool editable) noexcept {
  for (std::size_t i = 0U; i < tags.count; ++i) {
    const bool removed = chip(tags.tags[i], i == 0U, editable);
    show_item_tooltip(
        editable ? "Remove the tag. Scripts find tagged entities with\n"
                   "engine.find_entities_by_tag(\"%s\")"
                 : "Scripts find tagged entities with\n"
                   "engine.find_entities_by_tag(\"%s\")",
        tags.tags[i]);
    if (removed) {
      runtime::TagSetComponent edited = tags;
      static_cast<void>(runtime::tag_set_remove(&edited, tags.tags[i]));
      commit_entity_tags(entity, &tags, edited);
      return true; // the set just changed; the next frame draws it
    }
  }
  return tags.count > 0U;
}

/// The field that adds a typed tag on Enter, keeping the keyboard so the
/// next one goes straight in, beside the last tag where the row has room to
/// type one and under it where it has not; a refused tag is named under the
/// row.
void draw_add_tag_field(runtime::Entity entity,
                        const runtime::TagSetComponent &tags,
                        bool hasTags) noexcept {
  if (tags.count > 0U) {
    const float right =
        ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = editor_px(6.0F);
    if ((right - ImGui::GetItemRectMax().x - gap) >= editor_px(80.0F)) {
      ImGui::SameLine(0.0F, gap);
    }
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (!ImGui::InputTextWithHint("##AddTag", "Add tag", g_edit.typed,
                                sizeof(g_edit.typed),
                                ImGuiInputTextFlags_EnterReturnsTrue)) {
    return;
  }
  runtime::TagSetComponent edited{};
  g_edit.problem = apply_typed_tag(tags, g_edit.typed, &edited);
  if (g_edit.problem == nullptr) {
    if (edited.count != tags.count) {
      commit_entity_tags(entity, hasTags ? &tags : nullptr, edited);
    }
    g_edit.typed[0] = '\0';
  }
  ImGui::SetKeyboardFocusHere(-1);
}

} // namespace

void draw_entity_tags_row(runtime::Entity entity, bool editable) noexcept {
  runtime::World *world = editor_session().world;
  if (world == nullptr) {
    return;
  }
  if (!(g_edit.entity == entity)) {
    g_edit = TagEditState{};
    g_edit.entity = entity;
  }
  runtime::TagSetComponent tags{};
  const bool hasTags = world->get_tag_set_component_ptr(entity) != nullptr;
  if (hasTags) {
    static_cast<void>(world->get_tag_set_component(entity, &tags));
  }
  ImGui::PushID("EntityTags");
  // A property row: the label, then the tags and the field that adds one,
  // whose further lines a group keeps in the value column.
  begin_property("Tags");
  ImGui::BeginGroup();
  const bool any = draw_tag_chips(entity, tags, editable);
  if (editable) {
    draw_add_tag_field(entity, tags, hasTags);
  } else if (!any) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("None");
  }
  ImGui::EndGroup();
  end_property();
  if (editable && (g_edit.problem != nullptr)) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s",
                       g_edit.problem);
  }
  ImGui::PopID();
}

} // namespace engine::editor
