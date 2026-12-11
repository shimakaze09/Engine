// Verifies Facet's symbols (editor/src/editor_symbols.h): every path in
// the table parses; names are unique, round-trip and refuse unknowns;
// every symbol draws geometry that stays inside its square and spans a
// real part of it; a duotone mass is drawn at its own opacity; drawing is
// repeatable; the degenerate requests draw nothing; and an entity's
// symbol follows #748's component priority.

#include "editor_symbols.h"

#include "editor_entity_symbol.h"

#include "engine/core/logging.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "../test_harness.h"

#include <cstddef>
#include <cstring>

namespace {

using engine::editor::draw_symbol;
using engine::editor::kSymbolCount;
using engine::editor::Symbol;

/// A draw list with no ImGui context: shared data set up the way a frame
/// sets it, anti-aliased, with tessellation at ImGui's defaults.
struct StandaloneList final {
  ImDrawListSharedData shared{};
  ImDrawList list{&shared};

  StandaloneList() noexcept {
    shared.SetCircleTessellationMaxError(0.30F);
    shared.CurveTessellationTol = 1.25F;
    shared.InitialFringeScale = 1.0F;
    shared.InitialFlags =
        ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill;
    shared.ClipRectFullscreen = ImVec4(-8192.0F, -8192.0F, 8192.0F, 8192.0F);
    reset();
  }

  void reset() noexcept {
    list._ResetForNewFrame();
    list.PushClipRectFullScreen();
  }
};

void check_table(engine::tests::TestContext &t) noexcept {
  t.check(engine::editor::symbol_parse_failures() == 0U,
          "every symbol path parses");
  bool unique = true;
  bool roundTrip = true;
  for (std::size_t i = 0U; i < kSymbolCount; ++i) {
    const auto symbol = static_cast<Symbol>(i);
    const char *name = engine::editor::symbol_name(symbol);
    Symbol found = Symbol::Count;
    roundTrip = roundTrip && (name[0] != '\0') &&
                engine::editor::find_symbol(name, &found) && (found == symbol);
    for (std::size_t j = i + 1U; j < kSymbolCount; ++j) {
      unique = unique &&
               (std::strcmp(name, engine::editor::symbol_name(
                                      static_cast<Symbol>(j))) != 0);
    }
  }
  t.check(roundTrip, "every symbol name finds its symbol");
  t.check(unique, "symbol names are unique");
  Symbol kept = Symbol::Play;
  t.check(!engine::editor::find_symbol("sparkles", &kept) &&
              (kept == Symbol::Play),
          "an unknown name is refused and changes nothing");
  t.check(!engine::editor::find_symbol(nullptr, &kept),
          "a null name is refused");
  t.check(std::strcmp(engine::editor::symbol_name(Symbol::Count), "") == 0,
          "Count has no name");
}

/// At a 160 pixel side, one symbol unit is 10 pixels and the stroke 14, so
/// the 1 unit margin leaves the stroke's outer edge 3 pixels inside the
/// square; anti-aliasing adds under a pixel. Every symbol spans at least 6
/// of the grid's 16 units on its longer side.
void check_geometry(engine::tests::TestContext &t) noexcept {
  constexpr float kSide = 160.0F;
  StandaloneList canvas;
  bool drawsAll = true;
  bool inside = true;
  bool spans = true;
  for (std::size_t i = 0U; i < kSymbolCount; ++i) {
    canvas.reset();
    const auto symbol = static_cast<Symbol>(i);
    draw_symbol(&canvas.list, symbol, ImVec2(0.0F, 0.0F), kSide,
                IM_COL32(255, 255, 255, 255));
    const ImVector<ImDrawVert> &verts = canvas.list.VtxBuffer;
    if (verts.Size == 0) {
      drawsAll = false;
      t.check(false, engine::editor::symbol_name(symbol));
      continue;
    }
    ImVec2 lo(kSide, kSide);
    ImVec2 hi(0.0F, 0.0F);
    for (const ImDrawVert &v : verts) {
      lo = ImVec2((v.pos.x < lo.x) ? v.pos.x : lo.x,
                  (v.pos.y < lo.y) ? v.pos.y : lo.y);
      hi = ImVec2((v.pos.x > hi.x) ? v.pos.x : hi.x,
                  (v.pos.y > hi.y) ? v.pos.y : hi.y);
    }
    const bool in = (lo.x >= -1.0F) && (lo.y >= -1.0F) &&
                    (hi.x <= kSide + 1.0F) && (hi.y <= kSide + 1.0F);
    const float longer =
        ((hi.x - lo.x) > (hi.y - lo.y)) ? (hi.x - lo.x) : (hi.y - lo.y);
    if (!in || (longer < 60.0F)) {
      t.check(false, engine::editor::symbol_name(symbol));
    }
    inside = inside && in;
    spans = spans && (longer >= 60.0F);
  }
  t.check(drawsAll, "every symbol draws geometry");
  t.check(inside, "every symbol stays inside its square");
  t.check(spans, "every symbol spans a real part of its square");
}

void check_paint(engine::tests::TestContext &t) noexcept {
  StandaloneList canvas;
  // Save's body is a duotone mass at 24% (61 of 255) under its outline.
  draw_symbol(&canvas.list, Symbol::Save, ImVec2(0.0F, 0.0F), 32.0F,
              IM_COL32(200, 100, 50, 255));
  bool duotone = false;
  bool opaque = false;
  for (const ImDrawVert &v : canvas.list.VtxBuffer) {
    const unsigned alpha = (v.col >> IM_COL32_A_SHIFT) & 0xFFU;
    duotone = duotone || (alpha == 61U);
    opaque = opaque || (alpha == 255U);
  }
  t.check(duotone, "the duotone mass draws at its own opacity");
  t.check(opaque, "the outline draws at the colour's opacity");

  canvas.reset();
  draw_symbol(&canvas.list, Symbol::Gear, ImVec2(4.0F, 4.0F), 24.0F,
              IM_COL32(255, 255, 255, 128));
  const int first = canvas.list.VtxBuffer.Size;
  bool halved = first > 0;
  for (const ImDrawVert &v : canvas.list.VtxBuffer) {
    const unsigned alpha = (v.col >> IM_COL32_A_SHIFT) & 0xFFU;
    halved = halved && (alpha <= 128U);
  }
  t.check(halved, "the colour's alpha scales every element");
  canvas.reset();
  draw_symbol(&canvas.list, Symbol::Gear, ImVec2(4.0F, 4.0F), 24.0F,
              IM_COL32(255, 255, 255, 128));
  t.check(canvas.list.VtxBuffer.Size == first, "drawing is repeatable");

  canvas.reset();
  draw_symbol(&canvas.list, Symbol::Count, ImVec2(0.0F, 0.0F), 32.0F,
              IM_COL32_WHITE);
  draw_symbol(&canvas.list, Symbol::Play, ImVec2(0.0F, 0.0F), 0.5F,
              IM_COL32_WHITE);
  draw_symbol(nullptr, Symbol::Play, ImVec2(0.0F, 0.0F), 32.0F,
              IM_COL32_WHITE);
  t.check(canvas.list.VtxBuffer.Size == 0,
          "Count, a sub-pixel side and a null list draw nothing");
}


/// #748's priority: camera, light (by kind), mesh, script, then entity.
void check_entity_choice(engine::tests::TestContext &t) noexcept {
  using engine::editor::entity_type_symbol;
  using engine::editor::EntityTypeFacts;
  EntityTypeFacts facts{};
  t.check(entity_type_symbol(facts) == Symbol::Entity,
          "no deciding component is a plain entity");
  facts.script = true;
  t.check(entity_type_symbol(facts) == Symbol::Script, "a script");
  facts.mesh = true;
  t.check(entity_type_symbol(facts) == Symbol::Mesh,
          "a mesh comes before a script");
  facts.spotLight = true;
  t.check(entity_type_symbol(facts) == Symbol::Spot,
          "a spot light comes before a mesh");
  facts.pointLight = true;
  t.check(entity_type_symbol(facts) == Symbol::Bulb,
          "a point light comes before a spot light");
  facts.directionalLight = true;
  t.check(entity_type_symbol(facts) == Symbol::Sun,
          "a directional light comes before a point light");
  facts.camera = true;
  t.check(entity_type_symbol(facts) == Symbol::Camera,
          "a camera comes before every light");
}

} // namespace

int main() {
  engine::tests::TestContext t;
  static_cast<void>(engine::core::initialize_logging());
  check_table(t);
  check_geometry(t);
  check_paint(t);
  check_entity_choice(t);
  engine::core::shutdown_logging();
  return t.finish("editor_symbols");
}
