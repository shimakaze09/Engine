// Implements the Inspector's Tags row: the typed-tag rule and the row that
// edits the selected entity's tags through the command history.

#include "editor_entity_tags.h"

#include "editor_commands.h"
#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui.h"

#include <cfloat>
#include <cstdio>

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
    return "A tag is 1 to 31 bytes of letters (CJK, kana and Hangul "
           "included), digits, '_', '-' or '.'.";
  case runtime::TagSetAdd::Full:
    *out = current;
    return "An entity carries at most 8 tags.";
  }
  *out = current;
  return nullptr;
}

namespace {

/// The entity's tags, each after the last on the row: a button that
/// removes it while `editable`, its text otherwise. Returns whether any
/// was drawn.
bool draw_tag_chips(runtime::Entity entity,
                    const runtime::TagSetComponent &tags,
                    bool editable) noexcept {
  for (std::size_t i = 0U; i < tags.count; ++i) {
    if (i > 0U) {
      ImGui::SameLine();
    }
    if (!editable) {
      ImGui::TextUnformatted(tags.tags[i]);
      continue;
    }
    char button[runtime::TagSetComponent::kMaxTagLength + 8U] = {};
    std::snprintf(button, sizeof(button), "%s  x", tags.tags[i]);
    ImGui::PushID(static_cast<int>(i));
    const bool removed = ImGui::SmallButton(button);
    if (!removed && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
      ImGui::SetTooltip("Remove the tag; scripts find tagged entities with "
                        "engine.find_entities_by_tag(\"%s\")",
                        tags.tags[i]);
    }
    ImGui::PopID();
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
/// next one goes straight in; a refused tag is named under the row.
void draw_add_tag_field(runtime::Entity entity,
                        const runtime::TagSetComponent &tags,
                        bool hasTags) noexcept {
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
  // each after the last on the row.
  begin_property("Tags");
  const bool any = draw_tag_chips(entity, tags, editable);
  if (editable) {
    if (any) {
      ImGui::SameLine();
    }
    draw_add_tag_field(entity, tags, hasTags);
  } else if (!any) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("none");
  }
  end_property();
  if (editable && (g_edit.problem != nullptr)) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s",
                       g_edit.problem);
  }
  ImGui::PopID();
}

} // namespace engine::editor
