// Verifies the Layer Collision Matrix (editor_layer_matrix.h) on headless
// ImGui frames: it shows the named layers and any that does not collide
// with every other, each name whole along the left and the top; a click on
// a pair's box sets whether the two collide, both ways round, and its hover
// says so in words; more layers than the page is wide scroll sideways under
// the names beside them, where a click still meets its own pair; and with
// no layer worth showing it says what to do.

#include "editor_ui_fixture.h"

#include <cstdint>
#include <cstdio>
#include <string>

#include "../test_harness.h"
#include "editor_layer_matrix.h"
#include "engine/content/project_document.h"

namespace {

using namespace engine::editor;
using engine::content::kMaxCollisionLayers;
using engine::content::ProjectCollisionLayers;
using engine::tests::EditorUi;
using engine::tests::holds;

engine::tests::TestContext g_tests;

constexpr const char *kPage = "Page";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

void name_layer(ProjectCollisionLayers *layers, std::uint32_t bit,
                const char *name) noexcept {
  std::snprintf(layers->names[bit], sizeof(layers->names[bit]), "%s", name);
}

/// Whether the two collide, or -1 when the two halves of the matrix
/// disagree.
int collide(const ProjectCollisionLayers &layers, std::uint32_t a,
            std::uint32_t b) noexcept {
  const bool forward = (layers.collides[a] & (1U << b)) != 0U;
  const bool back = (layers.collides[b] & (1U << a)) != 0U;
  return (forward == back) ? (forward ? 1 : 0) : -1;
}

/// The matrix of `layers` on a page `width` pixels wide.
struct Matrix final {
  ProjectCollisionLayers *layers = nullptr;
  float width = 640.0F;

  void operator()() const {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(width, 1100.0F));
    ImGui::Begin(kPage);
    draw_layer_matrix(*layers);
    ImGui::End();
  }

  static ImGuiWindow *boxes() noexcept {
    return engine::tests::child_window(kPage, "##layer_matrix");
  }

  /// The id of the box in row `r` and column `c`, counted from the first
  /// row and the first column drawn.
  static ImGuiID box(int r, int c) noexcept {
    const int pair = (r * static_cast<int>(kMaxCollisionLayers)) + c;
    return ImGui::GetIDWithSeed("##pair", nullptr,
                                ImGui::GetIDWithSeed(pair, boxes()->ID));
  }
};

void check_pairs(EditorUi &ui) {
  ProjectCollisionLayers layers{};
  name_layer(&layers, 0U, "Default");
  name_layer(&layers, 3U, "Player");
  engine::content::set_collision_layer_pair(&layers, 7U, 3U, false);
  const Matrix matrix{&layers};
  static_cast<void>(ui.frame(matrix));
  const std::string text = ui.frame(matrix);
  check(holds(text, "Default") && holds(text, "Player") &&
            holds(text, "Layer 7") && !holds(text, "Layer 1"),
        "the named layers show, and one that some layer passes through");

  // Rows run up from the lowest layer, columns down from the highest: row 0
  // is Default, and its column 1 is Player.
  const ImVec2 pair = ui.find(Matrix::boxes()->Rect(), Matrix::box(0, 1),
                              matrix, ImVec2(8.0F, 8.0F));
  check(pair.x >= 0.0F, "each pair has a box");
  check(holds(ui.rest(pair, matrix), "Default and Player collide."),
        "whose hover says in words that the two collide");
  static_cast<void>(ui.click(pair, matrix));
  check((collide(layers, 0U, 3U) == 0) && (collide(layers, 0U, 7U) == 1) &&
            (collide(layers, 3U, 7U) == 0),
        "a click makes just those two pass through each other");
  check(holds(ui.rest(pair, matrix),
              "Default and Player pass through each other."),
        "and the hover says that");
  static_cast<void>(ui.click(pair, matrix));
  check(collide(layers, 0U, 3U) == 1, "another click undoes it");
}

void check_many_layers(EditorUi &ui) {
  ProjectCollisionLayers layers{};
  for (std::uint32_t bit = 0U; bit < kMaxCollisionLayers; ++bit) {
    char name[24] = {};
    std::snprintf(name, sizeof(name), "Kind_%02u", bit);
    name_layer(&layers, bit, name);
  }
  const Matrix matrix{&layers};
  static_cast<void>(ui.frame(matrix));
  const std::string text = ui.frame(matrix);
  bool every = true;
  for (std::uint32_t bit = 0U; bit < kMaxCollisionLayers; ++bit) {
    every = every && holds(text, layers.names[bit]);
  }
  check(every, "every one of 32 layers is named");
  ImGuiWindow *const boxes = Matrix::boxes();
  check((boxes->ScrollMax.x > 0.0F) && (boxes->ScrollMax.y == 0.0F) &&
            (ImGui::FindWindowByName(kPage)->ScrollMax.x == 0.0F),
        "they scroll sideways, the page itself staying put");

  ImGui::SetScrollX(boxes, boxes->ScrollMax.x);
  static_cast<void>(ui.frame(matrix));
  static_cast<void>(ui.frame(matrix));
  // The first row's last column is the layer with itself.
  const ImVec2 last =
      ui.find(boxes->Rect(), Matrix::box(0, 31), matrix, ImVec2(8.0F, 8.0F));
  check((last.x >= 0.0F) &&
            holds(ui.rest(last, matrix), "Kind_00 and Kind_00 collide."),
        "scrolled to the end, the last box is there");
  static_cast<void>(ui.click(last, matrix));
  check((collide(layers, 0U, 0U) == 0) && (collide(layers, 0U, 1U) == 1),
        "and a click on it changes its own pair");
}

void check_none(EditorUi &ui) {
  ProjectCollisionLayers layers{};
  check(holds(ui.frame(Matrix{&layers}), "Name a layer to choose"),
        "with no layer worth showing it says what to do");
}

} // namespace

int main() {
  EditorUi ui(1280.0F, 1200.0F);
  if (!ui.ready()) {
    return 2;
  }
  check_pairs(ui);
  check_many_layers(ui);
  check_none(ui);
  return g_tests.finish("editor_layer_matrix");
}
