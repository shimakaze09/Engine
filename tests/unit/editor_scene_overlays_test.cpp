// Verifies where the Scene view's overlays stand (editor_scene_overlays.h),
// drawn headless in the editor's own fonts over views from small to wide
// and at interface scales of 1 and 1.5: each keeps its margin inside the
// view and stands clear of every other, a view too small for them all
// shows fewer rather than one over another, and the place the frame
// statistics start is none of theirs.

#include "editor_ui_fixture.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "../asset_root.h"
#include "../test_harness.h"
#include "editor_look.h"
#include "editor_scene_overlays.h"
#include "editor_session.h"
#include "engine/core/vfs.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::runtime::World;
using engine::tests::EditorUi;
using engine::tests::holds;

engine::tests::TestContext g_tests;

constexpr const char *kName = "A crate with a long name on it";

/// The view's corner, far enough in that an overlay past an edge shows.
constexpr float kLeft = 60.0F;
constexpr float kTop = 60.0F;

/// The distance between two points looked at: less than the gap between any
/// two overlays, the least being the 6 pixels under the gizmo.
constexpr float kStep = 4.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// A view and what is drawn over it.
struct View final {
  ImVec2 size{};
  std::string text;
};

void draw_view(EditorUi &ui, View &view) {
  const auto draw = [&view]() {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("Scene");
    draw_scene_overlays(ImVec2(kLeft, kTop), view.size);
    ImGui::End();
  };
  // The width that chooses between one row and two is the last frame's.
  static_cast<void>(ui.frame(draw));
  view.text = ui.frame(draw);
}

/// One patch of points that overlays cover, by its corners in steps.
struct Patch final {
  std::size_t left = 0U;
  std::size_t top = 0U;
  std::size_t right = 0U;
  std::size_t bottom = 0U;
  std::size_t points = 0U;

  bool is_rectangle() const noexcept {
    return points == ((right - left + 1U) * (bottom - top + 1U));
  }
};

/// The points of a frame, each covered by an overlay or not, a step apart.
struct Coverage final {
  std::size_t columns = 0U;
  std::size_t rows = 0U;
  std::vector<unsigned char> covered;

  /// Whether the point is covered; it is not from then on.
  bool take(std::size_t column, std::size_t row) {
    unsigned char &at = covered[(row * columns) + column];
    const bool was = at != 0U;
    at = 0U;
    return was;
  }
};

Coverage coverage_of(const View &view) {
  Coverage found{};
  found.columns = static_cast<std::size_t>((view.size.x + 120.0F) / kStep);
  found.rows = static_cast<std::size_t>((view.size.y + 120.0F) / kStep);
  found.covered.resize(found.columns * found.rows);
  for (std::size_t row = 0U; row < found.rows; ++row) {
    for (std::size_t column = 0U; column < found.columns; ++column) {
      const ImVec2 at(static_cast<float>(column) * kStep,
                      static_cast<float>(row) * kStep);
      found.covered[(row * found.columns) + column] =
          scene_overlay_contains(at) ? 1U : 0U;
    }
  }
  return found;
}

/// Takes the patch that (column, row) is part of out of `coverage`.
Patch take_patch(Coverage &coverage, std::size_t column, std::size_t row) {
  Patch patch{column, row, column, row, 1U};
  std::vector<std::size_t> open{(row * coverage.columns) + column};
  while (!open.empty()) {
    const std::size_t at = open.back();
    open.pop_back();
    const std::size_t x = at % coverage.columns;
    const std::size_t y = at / coverage.columns;
    const std::size_t next[4][2] = {
        {x + 1U, y}, {x, y + 1U}, {x - 1U, y}, {x, y - 1U}};
    for (const auto &beside : next) {
      if ((beside[0] < coverage.columns) && (beside[1] < coverage.rows) &&
          coverage.take(beside[0], beside[1])) {
        patch.left = std::min(patch.left, beside[0]);
        patch.right = std::max(patch.right, beside[0]);
        patch.top = std::min(patch.top, beside[1]);
        patch.bottom = std::max(patch.bottom, beside[1]);
        ++patch.points;
        open.push_back((beside[1] * coverage.columns) + beside[0]);
      }
    }
  }
  return patch;
}

std::vector<Patch> patches_of(const View &view) {
  Coverage coverage = coverage_of(view);
  std::vector<Patch> patches;
  for (std::size_t row = 0U; row < coverage.rows; ++row) {
    for (std::size_t column = 0U; column < coverage.columns; ++column) {
      if (coverage.take(column, row)) {
        patches.push_back(take_patch(coverage, column, row));
      }
    }
  }
  return patches;
}

/// Whether the tool rail is drawn: the one overlay that is taller than it is
/// wide, from the view's top left corner.
bool has_tools(const std::vector<Patch> &patches, float scale) noexcept {
  const auto corner = [scale](float edge) {
    return static_cast<std::size_t>((edge + (15.0F * scale)) / kStep);
  };
  for (const Patch &patch : patches) {
    if ((patch.left <= corner(kLeft)) && (patch.top <= corner(kTop)) &&
        ((patch.bottom - patch.top) > (patch.right - patch.left))) {
      return true;
    }
  }
  return false;
}

/// How many overlays the frame drew, going by what each writes and by the
/// shape of the one without text.
std::size_t overlays_drawn(const View &view, const std::vector<Patch> &patches,
                           float scale) {
  std::size_t drawn = 1U; // The view's own settings are always there.
  drawn += has_tools(patches, scale) ? 1U : 0U;
  drawn += holds(view.text, "Persp") ? 2U : 0U; // On a chip under the gizmo.
  drawn += holds(view.text, kName) ? 1U : 0U;
  return drawn;
}

/// What is wrong with the overlays of `view`; "" for nothing.
std::string faults_of(const View &view, float scale) {
  const std::vector<Patch> patches = patches_of(view);
  std::string faults;
  const std::size_t drawn = overlays_drawn(view, patches, scale);
  if (patches.size() != drawn) {
    char line[80] = {};
    std::snprintf(line, sizeof(line), " %zu overlays make %zu patches;", drawn,
                  patches.size());
    faults += line;
  }
  // Within a step of the margin, since the points are a step apart.
  const float margin = (10.0F * scale) - kStep;
  for (const Patch &patch : patches) {
    if (!patch.is_rectangle()) {
      faults += " one lies over another;";
    }
    const bool inside =
        (static_cast<float>(patch.left) * kStep >= kLeft + margin) &&
        (static_cast<float>(patch.top) * kStep >= kTop + margin) &&
        (static_cast<float>(patch.right) * kStep <=
         kLeft + view.size.x - margin) &&
        (static_cast<float>(patch.bottom) * kStep <=
         kTop + view.size.y - margin);
    if (!inside) {
      faults += " one reaches past the view;";
    }
  }
  if (scene_overlay_contains(editor_session().sceneStatsPos)) {
    faults += " the statistics start on one;";
  }
  return faults;
}

void check_every_size(EditorUi &ui, float scale) {
  std::string faults;
  for (float width = 180.0F; width <= 960.0F; width += 30.0F) {
    for (float height = 120.0F; height <= 570.0F; height += 50.0F) {
      View view{ImVec2(width * scale, height * scale), {}};
      draw_view(ui, view);
      const std::string found = faults_of(view, scale);
      if (!found.empty()) {
        char line[64] = {};
        std::snprintf(line, sizeof(line),
                      "\n  %.0fx%.0f:", static_cast<double>(width),
                      static_cast<double>(height));
        faults += line + found;
      }
    }
  }
  if (!faults.empty()) {
    std::fprintf(stderr, "at a scale of %.1f%s\n", static_cast<double>(scale),
                 faults.c_str());
  }
  check(faults.empty(), (scale == 1.0F)
                            ? "no overlay touches another or the view's edge"
                            : "nor does one at a larger interface scale");
}

void check_what_a_size_shows(EditorUi &ui, float scale) {
  View wide{ImVec2(900.0F * scale, 500.0F * scale), {}};
  draw_view(ui, wide);
  check(overlays_drawn(wide, patches_of(wide), scale) == 5U,
        "a wide view shows every overlay");
  // The settings and the name share the bottom, one above the other.
  View narrow{ImVec2(420.0F * scale, 400.0F * scale), {}};
  draw_view(ui, narrow);
  check(overlays_drawn(narrow, patches_of(narrow), scale) == 5U,
        "so does one half as wide");
  View small{ImVec2(240.0F * scale, 130.0F * scale), {}};
  draw_view(ui, small);
  check(holds(small.text, "2D") && !has_tools(patches_of(small), scale) &&
            !holds(small.text, "Persp"),
        "a small one keeps its settings, without tools or gizmo over them");
}

} // namespace

int main() {
  std::filesystem::path root;
  if (!engine::tests::find_workspace_root(&root)) {
    std::fprintf(stderr, "the engine's content was not found\n");
    return 2;
  }
  const std::string engineContent = (root / "engine_assets").string();
  std::unique_ptr<World> world(new (std::nothrow) World());
  if ((world == nullptr) || !engine::core::initialize_vfs() ||
      !engine::core::mount("engine", engineContent.c_str())) {
    return 2;
  }
  {
    EditorUi ui(1600.0F, 1000.0F, engine::tests::UiFont::Editor);
    editor_set_world(world.get());
    const engine::runtime::Entity crate = world->create_scene_object();
    engine::runtime::NameComponent name{};
    std::snprintf(name.name, sizeof(name.name), "%s", kName);
    check(ui.ready() && world->add_name_component(crate, name),
          "an entity with a long name is there to select");
    select_entity(crate, false);
    for (const float scale : {1.0F, 1.5F}) {
      set_interface_scale(scale);
      refresh_editor_scale();
      check_what_a_size_shows(ui, scale);
      check_every_size(ui, scale);
    }
    editor_set_world(nullptr);
  }
  engine::core::shutdown_vfs();
  return g_tests.finish("editor_scene_overlays");
}
