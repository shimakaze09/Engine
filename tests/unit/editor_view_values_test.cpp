// Typing and dragging the values of a Camera, a Spring Arm and a Scene
// Capture in the Inspector, drawn headless through the panel itself
// (#1703). A row said its value had a least but not its most, which ImGui
// takes for no range at all, so a drag carried a near plane behind the eye,
// and nothing looked at what was typed: the game then showed another camera
// or none while the Inspector said this one was shown. Now a drag stops at
// the least a value can be, and what is typed past it, or puts the far
// plane before the near one, becomes the nearest that works: in one step
// that undoes, for one object and for several, stopped and played with Live
// Edit, and without a Warning, since the field shows what became of it.

#include "editor_ui_fixture.h"

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <new>

#include "../test_harness.h"
#include "editor_history.h"
#include "editor_live_edit.h"
#include "editor_panels_inspector.h"
#include "editor_session.h"
#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/math/camera_lens.h"
#include "engine/runtime/reflect_types.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::math::kDetPi;
using engine::runtime::CameraComponent;
using engine::runtime::Entity;
using engine::runtime::SceneCaptureComponent;
using engine::runtime::SpringArmComponent;
using engine::runtime::World;
using engine::tests::EditorUi;
using engine::tests::inspector_item;
using engine::tests::inspector_number;

engine::tests::TestContext g_tests;

constexpr float kDegree = kDetPi / 180.0F;

int g_complaints = 0;

void count_complaints(engine::core::LogLevel level, const char *channel,
                      const char *message, void *) noexcept {
  if ((level == engine::core::LogLevel::Warning) ||
      (level == engine::core::LogLevel::Error)) {
    std::fprintf(stderr, "logged: [%s] %s\n", channel, message);
    ++g_complaints;
  }
}

void draw_inspector() noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 900.0F));
  draw_inspector_panel();
}

/// Where the Inspector shows the number `id`, two frames after what it shows
/// may have changed; (-1, -1) when it shows none. A search draws a frame a
/// step, so it goes down one column, which the box of every number crosses:
/// a plain one's is as wide as the row's right half, an angle's ends it.
ImVec2 place_of(EditorUi &ui, ImGuiID id) {
  constexpr float kNumbersColumn = 0.88F;
  static_cast<void>(ui.frame(&draw_inspector));
  static_cast<void>(ui.frame(&draw_inspector));
  ImRect column = ImGui::FindWindowByName("Inspector")->Rect();
  const float width = column.GetWidth();
  column.Min.x += width * kNumbersColumn;
  return ui.find(column, id, &draw_inspector, ImVec2(width, 6.0F));
}

/// Types `text` over the value of the field `id` and ends with Enter.
void type_into(EditorUi &ui, ImGuiID id, const char *text) {
  static_cast<void>(ui.click(place_of(ui, id), &draw_inspector));
  static_cast<void>(ui.type(text, &draw_inspector));
  static_cast<void>(ui.press(ImGuiKey_Enter, &draw_inspector));
  static_cast<void>(ui.frame(&draw_inspector));
}

/// Drags the field `id` `pixels` to the left, a hundred a frame, and lets go.
void drag_left(EditorUi &ui, ImGuiID id, int pixels) {
  ImGuiIO &io = ImGui::GetIO();
  const ImVec2 at = place_of(ui, id);
  static_cast<void>(ui.point(at, &draw_inspector));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(&draw_inspector));
  for (int moved = 100; moved <= pixels; moved += 100) {
    static_cast<void>(ui.point(ImVec2(at.x - static_cast<float>(moved), at.y),
                               &draw_inspector));
  }
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(&draw_inspector));
  static_cast<void>(ui.frame(&draw_inspector));
}

CameraComponent camera_of(const World &world, Entity entity) noexcept {
  CameraComponent camera{};
  static_cast<void>(world.get_camera_component(entity, &camera));
  return camera;
}

/// A new entity with `camera`, selected alone.
Entity select_camera(World &world, const CameraComponent &camera) noexcept {
  const Entity entity = world.create_scene_object();
  g_tests.check(world.add_camera_component(entity, camera), "a camera");
  select_entity(entity, false);
  editor_session().commandHistory.clear();
  g_complaints = 0;
  return entity;
}

/// Proves the log is listened to: a World that is handed such a value by
/// anyone else warns that it changed it.
void check_complaints_are_heard(World &world) {
  const Entity entity = select_camera(world, CameraComponent{});
  CameraComponent camera{};
  camera.nearPlane = 0.0F;
  g_tests.check(world.add_camera_component(entity, camera) &&
                    (g_complaints == 1),
                "the World warns of a value it changes itself");
}

/// One number of a Camera, what is typed over it and what it becomes.
struct Typed final {
  const char *field = nullptr;
  const char *text = nullptr;
  float CameraComponent::*value = nullptr;
  float kept = 0.0F;
};

/// EXPECTATION: a typed value no picture can be taken with becomes the
/// nearest that works, in one step that undoes, without a Warning.
void check_typed(EditorUi &ui, World &world, const CameraComponent &camera,
                 std::initializer_list<Typed> entries) {
  for (const Typed &typed : entries) {
    const Entity entity = select_camera(world, camera);
    type_into(ui, inspector_number("Camera", typed.field), typed.text);
    const float now = camera_of(world, entity).*typed.value;
    if (now != typed.kept) {
      std::fprintf(stderr, "%s after typing %s: %g, expected %g\n", typed.field,
                   typed.text, static_cast<double>(now),
                   static_cast<double>(typed.kept));
    }
    g_tests.check(now == typed.kept, "a typed value becomes the nearest");
    g_tests.check(g_complaints == 0, "without a word in the log");
    editor_history_undo();
    g_tests.check(
        (camera_of(world, entity).*typed.value == camera.*typed.value) &&
            !editor_session().commandHistory.can_undo(),
        "and one step undoes it");
  }
}

void check_typed_cameras(EditorUi &ui, World &world) {
  check_typed(ui, world, CameraComponent{},
              {{"farPlane", "0.05", &CameraComponent::farPlane, 0.1F + 0.001F},
               {"farPlane", "-1", &CameraComponent::farPlane, 0.1F + 0.001F},
               {"nearPlane", "0", &CameraComponent::nearPlane, 0.001F},
               {"nearPlane", "-3", &CameraComponent::nearPlane, 0.001F},
               {"nearPlane", "0.0005", &CameraComponent::nearPlane, 0.0005F},
               {"blendSpeed", "-1", &CameraComponent::blendSpeed, 0.0F},
               {"blendSpeed", "0", &CameraComponent::blendSpeed, 0.0F}});
  CameraComponent flat{};
  flat.projection =
      static_cast<std::uint32_t>(engine::math::CameraProjection::Orthographic);
  check_typed(
      ui, world, flat,
      {{"orthographicSize", "0", &CameraComponent::orthographicSize, 0.01F},
       {"orthographicSize", "-2", &CameraComponent::orthographicSize, 0.01F}});
}

/// EXPECTATION: an angle typed past a half turn, or none, is brought to the
/// widest and the narrowest.
void check_typed_angle(EditorUi &ui, World &world) {
  const auto typed = [&ui, &world](const char *text) {
    const Entity entity = select_camera(world, CameraComponent{});
    type_into(
        ui,
        inspector_item({"Camera", "fovRadians", "###row", "##box", "##value"}),
        text);
    return camera_of(world, entity).fovRadians;
  };
  g_tests.check((typed("200") == 179.0F * kDegree) && (g_complaints == 0),
                "200 degrees become 179");
  g_tests.check((typed("0") == kDegree) && (g_complaints == 0),
                "0 degrees become 1");
}

/// EXPECTATION: a near plane typed past the far one moves the far one with
/// it, so the picture is still one.
void check_near_past_far(EditorUi &ui, World &world) {
  const Entity entity = select_camera(world, CameraComponent{});
  type_into(ui, inspector_number("Camera", "nearPlane"), "200");
  const CameraComponent now = camera_of(world, entity);
  g_tests.check((now.nearPlane == 200.0F) && (now.farPlane > 200.0F) &&
                    (now.farPlane < 201.0F) && (g_complaints == 0),
                "the far plane gives way to the near one");
  editor_history_undo();
  g_tests.check(camera_of(world, entity).farPlane == CameraComponent{}.farPlane,
                "and one step brings both back");
}

/// EXPECTATION: a drag stops at the least a value can be.
void check_dragged(EditorUi &ui, World &world) {
  CameraComponent camera{};
  camera.projection =
      static_cast<std::uint32_t>(engine::math::CameraProjection::Orthographic);
  const auto dragged = [&ui, &world, &camera](const char *field) {
    const Entity entity = select_camera(world, camera);
    drag_left(ui, inspector_number("Camera", field), 600);
    return camera_of(world, entity);
  };
  g_tests.check(dragged("nearPlane").nearPlane == 0.001F,
                "a near plane is dragged up to the eye");
  g_tests.check(dragged("farPlane").farPlane == (0.1F + 0.001F),
                "a far plane up to the near one");
  g_tests.check(dragged("orthographicSize").orthographicSize == 0.01F,
                "a view's height to the smallest");
  g_tests.check(dragged("blendSpeed").blendSpeed == 0.0F,
                "and a blend speed to 0");
  g_tests.check(g_complaints == 0, "without a word in the log");
}

/// EXPECTATION: a Spring Arm and a Scene Capture are edited the same way.
void check_arm_and_capture(EditorUi &ui, World &world) {
  const Entity rig = select_camera(world, CameraComponent{});
  g_tests.check(world.add_spring_arm(rig, SpringArmComponent{}), "an arm");
  type_into(ui, inspector_number("Spring Arm", "lagSpeed"), "-4");
  type_into(ui, inspector_number("Spring Arm", "collisionRadius"), "-1");
  const SpringArmComponent *const arm = world.get_spring_arm_ptr(rig);
  g_tests.check((arm != nullptr) && (arm->lagSpeed == 0.0F) &&
                    (arm->collisionRadius == 0.0F) && (g_complaints == 0),
                "an arm's negative lag speed and radius become 0");

  const Entity eye = world.create_scene_object();
  g_tests.check(world.add_scene_capture_component(eye, SceneCaptureComponent{}),
                "a capture");
  select_entity(eye, false);
  type_into(ui, inspector_number("Scene Capture", "nearPlane"), "0");
  drag_left(ui, inspector_number("Scene Capture", "farPlane"), 600);
  const SceneCaptureComponent *const capture =
      world.get_scene_capture_component_ptr(eye);
  g_tests.check((capture != nullptr) && (capture->nearPlane == 0.001F) &&
                    (capture->farPlane == (0.001F + 0.001F)) &&
                    (g_complaints == 0),
                "a capture's planes stay before the eye and in order");
}

/// EXPECTATION: typed for several objects, each is brought to its own
/// nearest; typed into a running game, so is the one.
void check_several_and_live(EditorUi &ui, World &world) {
  CameraComponent second{};
  second.nearPlane = 4.0F;
  const Entity low = select_camera(world, CameraComponent{});
  const Entity high = select_camera(world, second);
  select_entity(low, false);
  select_entity(high, true);
  type_into(ui, inspector_number("Camera", "farPlane"), "3");
  g_tests.check((camera_of(world, low).farPlane == 3.0F) &&
                    (camera_of(world, high).farPlane == (4.0F + 0.004F)) &&
                    (g_complaints == 0),
                "each of several objects keeps its own planes in order");

  const Entity played = select_camera(world, CameraComponent{});
  editor_session().playState = PlayState::Playing;
  editor_session().liveEditEnabled = true;
  type_into(ui, inspector_number("Camera", "farPlane"), "0.05");
  g_tests.check((camera_of(world, played).farPlane == (0.1F + 0.001F)) &&
                    (g_complaints == 0),
                "and so does a camera of a running game");
  editor_session().playState = PlayState::Stopped;
  editor_session().liveEditEnabled = false;
  reset_live_edit_state();
}

} // namespace

int main() {
  // A sink hears nothing before the log is started.
  if (!engine::core::initialize_logging()) {
    return 1;
  }
  EditorUi ui(1280.0F, 960.0F);
  engine::runtime::ensure_runtime_reflection_registered();
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (!ui.ready() || (world == nullptr) ||
      !engine::core::log_register_sink(&count_complaints, nullptr)) {
    return 2;
  }
  // As the editor has it: a click on a number types into it.
  ImGui::GetIO().ConfigDragClickToInputText = true;
  editor_set_world(world.get());
  // A field's id is known once its window has been drawn.
  static_cast<void>(ui.frame(&draw_inspector));
  check_complaints_are_heard(*world);
  check_typed_cameras(ui, *world);
  check_typed_angle(ui, *world);
  check_near_past_far(ui, *world);
  check_dragged(ui, *world);
  check_arm_and_capture(ui, *world);
  check_several_and_live(ui, *world);
  editor_session().commandHistory.clear();
  editor_set_world(nullptr);
  engine::core::log_unregister_sink(&count_complaints, nullptr);
  engine::core::shutdown_logging();
  return g_tests.finish("editor_view_values");
}
