// Implements Facet's symbols (editor_symbols.h): reads the path table of
// editor_symbol_paths.h once into fixed storage -- SVG path syntax turned
// into move, line, cubic and circular-arc operations in absolute symbol
// units -- and replays it through ImGui's path API scaled to the size
// asked for, stroking or filling each element.

#include "editor_symbols.h"

#include "editor_symbol_paths.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "engine/core/logging.h"
#include "engine/core/text_parse.h"

namespace engine::editor {

namespace {

using symbol_data::kSymbolDefinitions;
using symbol_data::kSymbolElements;
using symbol_data::SymbolPaint;

static_assert(std::size(kSymbolDefinitions) == kSymbolCount,
              "one table row per Symbol");

/// The symbol grid's side, in symbol units.
constexpr float kGrid = 16.0F;
/// Stroke width in symbol units.
constexpr float kStrokeUnits = 1.4F;
constexpr float kPi = 3.14159265358979323846F;

enum class OpKind : std::uint8_t { Move, Line, Cubic, Arc, Close };

/// One parsed operation in absolute symbol units. Move and Line use
/// (a, b) as the point; Cubic uses (a, b) and (c, d) as control points
/// and (e, f) as the end; Arc uses (a, b) as the centre, c as the radius
/// and d to e as the angles in radians, y pointing down as on screen.
struct Op final {
  OpKind kind = OpKind::Move;
  float a = 0.0F;
  float b = 0.0F;
  float c = 0.0F;
  float d = 0.0F;
  float e = 0.0F;
  float f = 0.0F;
};

/// Sized for the whole table with room to spare; a table that outgrows it
/// fails to parse, which engine_unit_editor_symbols reports.
constexpr std::size_t kMaxOps = 4096U;

struct Parsed final {
  std::array<Op, kMaxOps> ops = std::array<Op, kMaxOps>();
  std::size_t opCount = 0U;
  /// Each element's run of operations.
  std::array<std::uint16_t, std::size(kSymbolElements)> first{};
  std::array<std::uint16_t, std::size(kSymbolElements)> count{};
  std::size_t failures = 0U;
  bool ready = false;
};

Parsed g_parsed{};

/// Reads SVG path data: the command letters, and numbers separated by
/// spaces, commas or a sign, or run together after a second decimal point.
class PathReader final {
public:
  explicit PathReader(const char *text) noexcept : m_at(text) {}

  void skip_separators() noexcept {
    while ((*m_at == ' ') || (*m_at == ',') || (*m_at == '\t') ||
           (*m_at == '\n')) {
      ++m_at;
    }
  }

  /// The next command letter, consumed; '\0' at the end, or 0 when the
  /// next token is a number (an implicit repeat of the last command).
  char command() noexcept {
    skip_separators();
    const char c = *m_at;
    if ((c != '\0') && (std::strchr("MmLlHhVvCcSsAaZz", c) != nullptr)) {
      ++m_at;
      return c;
    }
    return (c == '\0') ? '\0' : static_cast<char>(0x01);
  }

  bool at_end() noexcept {
    skip_separators();
    return *m_at == '\0';
  }

  bool next_is_number() noexcept {
    skip_separators();
    const char c = *m_at;
    return ((c >= '0') && (c <= '9')) || (c == '.') || (c == '-') ||
           (c == '+');
  }

  /// One number: optional sign, digits, at most one decimal point. False,
  /// consuming nothing, when no number is next.
  bool number(float *out) noexcept {
    skip_separators();
    char token[32] = {};
    std::size_t length = 0U;
    const char *p = m_at;
    if ((*p == '-') || (*p == '+')) {
      token[length++] = *p++;
    }
    bool digits = false;
    bool point = false;
    while ((length + 1U) < sizeof(token)) {
      if ((*p >= '0') && (*p <= '9')) {
        digits = true;
      } else if ((*p == '.') && !point) {
        point = true;
      } else {
        break;
      }
      token[length++] = *p++;
    }
    if (!digits) {
      return false;
    }
    float value = 0.0F;
    if (!core::parse_float_token(token, &value)) {
      return false;
    }
    m_at = p;
    *out = value;
    return true;
  }

  /// An arc flag: a lone 0 or 1, which may run straight into what follows.
  bool flag(bool *out) noexcept {
    skip_separators();
    if ((*m_at != '0') && (*m_at != '1')) {
      return false;
    }
    *out = *m_at == '1';
    ++m_at;
    return true;
  }

private:
  const char *m_at;
};

/// Appends an operation; false when the storage is full.
bool push(Parsed &parsed, const Op &op) noexcept {
  if (parsed.opCount >= kMaxOps) {
    return false;
  }
  parsed.ops[parsed.opCount++] = op;
  return true;
}

/// Converts an SVG arc from (x1, y1) to (x2, y2) with radius r into a
/// centre and angles (SVG 1.1 implementation notes F.6.5, circular case),
/// growing a radius too small to span the chord as SVG does. A zero-length
/// arc adds nothing; a zero radius is a line.
bool push_arc(Parsed &parsed, float x1, float y1, float r, bool largeArc,
              bool sweep, float x2, float y2) noexcept {
  if ((x1 == x2) && (y1 == y2)) {
    return true;
  }
  r = std::fabs(r);
  if (r == 0.0F) {
    return push(parsed, Op{OpKind::Line, x2, y2});
  }
  const float hx = (x1 - x2) * 0.5F;
  const float hy = (y1 - y2) * 0.5F;
  const float half2 = (hx * hx) + (hy * hy);
  if (half2 > r * r) {
    r = std::sqrt(half2);
  }
  const float sign = (largeArc != sweep) ? 1.0F : -1.0F;
  const float coef =
      sign * std::sqrt(std::fmax(0.0F, ((r * r) - half2) / half2));
  const float cxp = coef * hy;
  const float cyp = -coef * hx;
  const float cx = cxp + ((x1 + x2) * 0.5F);
  const float cy = cyp + ((y1 + y2) * 0.5F);
  const float start = std::atan2((hy - cyp) / r, (hx - cxp) / r);
  float delta = std::atan2((-hy - cyp) / r, (-hx - cxp) / r) - start;
  if (!sweep && (delta > 0.0F)) {
    delta -= 2.0F * kPi;
  } else if (sweep && (delta < 0.0F)) {
    delta += 2.0F * kPi;
  }
  return push(parsed, Op{OpKind::Arc, cx, cy, r, start, start + delta});
}

/// Parses one element's path into operations. False on malformed data or
/// full storage; the element's partial operations are then discarded.
bool parse_path(Parsed &parsed, const char *text) noexcept {
  PathReader reader(text);
  float x = 0.0F;
  float y = 0.0F;
  float startX = 0.0F;
  float startY = 0.0F;
  // The second control point of the last cubic, reflected by S.
  float lastC2x = 0.0F;
  float lastC2y = 0.0F;
  char previous = '\0';
  char current = '\0';
  bool moved = false;
  bool afterClose = false;
  while (!reader.at_end()) {
    const char next = reader.command();
    if (next == static_cast<char>(0x01)) {
      // Numbers after a command repeat it; after M they are lines.
      if (current == '\0') {
        return false;
      }
      current = (current == 'M') ? 'L' : ((current == 'm') ? 'l' : current);
    } else {
      current = next;
    }
    const bool isMove = (current == 'M') || (current == 'm');
    if (!isMove && !moved) {
      // Path data starts with a move; the table is malformed otherwise.
      return false;
    }
    if (!isMove && afterClose && !push(parsed, Op{OpKind::Move, x, y})) {
      // Drawing on after a close starts again from the subpath's start.
      return false;
    }
    afterClose = false;
    moved = true;
    const bool relative = (current >= 'a') && (current <= 'z');
    const float ox = relative ? x : 0.0F;
    const float oy = relative ? y : 0.0F;
    bool ok = true;
    switch (current) {
    case 'M':
    case 'm': {
      float px = 0.0F;
      float py = 0.0F;
      ok = reader.number(&px) && reader.number(&py);
      x = ox + px;
      y = oy + py;
      startX = x;
      startY = y;
      ok = ok && push(parsed, Op{OpKind::Move, x, y});
      break;
    }
    case 'L':
    case 'l': {
      float px = 0.0F;
      float py = 0.0F;
      ok = reader.number(&px) && reader.number(&py);
      x = ox + px;
      y = oy + py;
      ok = ok && push(parsed, Op{OpKind::Line, x, y});
      break;
    }
    case 'H':
    case 'h': {
      float px = 0.0F;
      ok = reader.number(&px);
      x = ox + px;
      ok = ok && push(parsed, Op{OpKind::Line, x, y});
      break;
    }
    case 'V':
    case 'v': {
      float py = 0.0F;
      ok = reader.number(&py);
      y = oy + py;
      ok = ok && push(parsed, Op{OpKind::Line, x, y});
      break;
    }
    case 'C':
    case 'c':
    case 'S':
    case 's': {
      float c1x = x;
      float c1y = y;
      if ((current == 'C') || (current == 'c')) {
        ok = reader.number(&c1x) && reader.number(&c1y);
        c1x += ox;
        c1y += oy;
      } else if (std::strchr("CcSs", previous) != nullptr) {
        c1x = (2.0F * x) - lastC2x;
        c1y = (2.0F * y) - lastC2y;
      }
      float c2x = 0.0F;
      float c2y = 0.0F;
      float ex = 0.0F;
      float ey = 0.0F;
      ok = ok && reader.number(&c2x) && reader.number(&c2y) &&
           reader.number(&ex) && reader.number(&ey);
      lastC2x = ox + c2x;
      lastC2y = oy + c2y;
      x = ox + ex;
      y = oy + ey;
      ok = ok && push(parsed, Op{OpKind::Cubic, c1x, c1y, lastC2x, lastC2y,
                                 x, y});
      break;
    }
    case 'A':
    case 'a': {
      float rx = 0.0F;
      float ry = 0.0F;
      float rotation = 0.0F;
      bool largeArc = false;
      bool sweep = false;
      float ex = 0.0F;
      float ey = 0.0F;
      ok = reader.number(&rx) && reader.number(&ry) &&
           reader.number(&rotation) && reader.flag(&largeArc) &&
           reader.flag(&sweep) && reader.number(&ex) && reader.number(&ey);
      // Symbols draw circular arcs only; an ellipse is a table error.
      ok = ok && (rx == ry);
      ok = ok && push_arc(parsed, x, y, rx, largeArc, sweep, ox + ex, oy + ey);
      x = ox + ex;
      y = oy + ey;
      break;
    }
    case 'Z':
    case 'z':
      ok = push(parsed, Op{OpKind::Close});
      x = startX;
      y = startY;
      afterClose = true;
      break;
    default:
      ok = false;
      break;
    }
    if (!ok) {
      return false;
    }
    previous = current;
    if ((current == 'Z') || (current == 'z')) {
      // A command must follow a close; numbers cannot repeat it.
      current = '\0';
    }
  }
  return true;
}

const Parsed &parsed_table() noexcept {
  if (g_parsed.ready) {
    return g_parsed;
  }
  for (std::size_t i = 0U; i < std::size(kSymbolElements); ++i) {
    const std::size_t before = g_parsed.opCount;
    if (!parse_path(g_parsed, kSymbolElements[i].path)) {
      g_parsed.opCount = before;
      ++g_parsed.failures;
      char message[160] = {};
      std::snprintf(message, sizeof(message),
                    "symbol path %zu is malformed and will not draw", i);
      core::log_message(core::LogLevel::Error, "editor", message);
    }
    g_parsed.first[i] = static_cast<std::uint16_t>(before);
    g_parsed.count[i] = static_cast<std::uint16_t>(g_parsed.opCount - before);
  }
  g_parsed.ready = true;
  return g_parsed;
}

/// Drops consecutive duplicate points the arc and close operations leave
/// in the draw list's path, and a last point equal to the first, which
/// would give the stroke and the concave fill zero-length edges.
void compact_path(ImDrawList *list, bool closed) noexcept {
  ImVector<ImVec2> &path = list->_Path;
  constexpr float kSame = 1.0e-3F;
  int out = 0;
  for (int i = 0; i < path.Size; ++i) {
    if ((out > 0) && (std::fabs(path[i].x - path[out - 1].x) < kSame) &&
        (std::fabs(path[i].y - path[out - 1].y) < kSame)) {
      continue;
    }
    path[out++] = path[i];
  }
  if (closed && (out > 1) &&
      (std::fabs(path[0].x - path[out - 1].x) < kSame) &&
      (std::fabs(path[0].y - path[out - 1].y) < kSame)) {
    --out;
  }
  path.Size = out;
}

/// The sharpest turn stroked as one polyline: past it, ImGui's miter join
/// grows a spike several stroke widths long, so the line is split there
/// and the corner rounded, as Facet's round joins draw it.
constexpr float kSharpTurnCos = -0.25F;

/// The most points one stroke is split into runs for.
constexpr std::size_t kMaxStrokePoints = 1024U;

/// The points of a stroke being split at its sharp corners, and the run
/// being drawn.
std::array<ImVec2, kMaxStrokePoints> g_strokePoints =
    std::array<ImVec2, kMaxStrokePoints>();
std::array<ImVec2, kMaxStrokePoints> g_strokeRun =
    std::array<ImVec2, kMaxStrokePoints>();

/// Strokes `count` points with round caps on an open line and round joins
/// at sharp corners, drawing each straight-enough run as one polyline.
void stroke_rounded(ImDrawList *list, int count, bool closed, ImU32 color,
                    float thickness) noexcept {
  const ImVec2 *p = g_strokePoints.data();
  const auto sharp = [p, count](int i) noexcept {
    const ImVec2 prev = p[(i + count - 1) % count];
    const ImVec2 next = p[(i + 1) % count];
    const float ax = p[i].x - prev.x;
    const float ay = p[i].y - prev.y;
    const float bx = next.x - p[i].x;
    const float by = next.y - p[i].y;
    const float la = std::sqrt((ax * ax) + (ay * ay));
    const float lb = std::sqrt((bx * bx) + (by * by));
    return (la > 0.0F) && (lb > 0.0F) &&
           ((((ax * bx) + (ay * by)) / (la * lb)) < kSharpTurnCos);
  };
  const float radius = thickness * 0.5F;
  // A closed line starts its runs at a sharp corner when it has one, so
  // every run ends at a corner or at the start again.
  int start = 0;
  bool anySharp = false;
  for (int i = 0; closed && (i < count); ++i) {
    if (sharp(i)) {
      start = i;
      anySharp = true;
      break;
    }
  }
  if (closed && !anySharp) {
    list->AddPolyline(p, count, color, ImDrawFlags_Closed, thickness);
    return;
  }
  // Walk the points from `start`, wrapping once for a closed line.
  const int steps = closed ? count + 1 : count;
  ImVec2 *run = g_strokeRun.data();
  int runLength = 0;
  for (int s = 0; s < steps; ++s) {
    const int i = (start + s) % count;
    run[runLength++] = p[i];
    const bool last = s == (steps - 1);
    const bool corner = !last && (s > 0) && (closed || (i < count - 1)) &&
                        sharp(i);
    if ((corner || last) && (runLength >= 2)) {
      list->AddPolyline(run, runLength, color, ImDrawFlags_None, thickness);
    }
    if (corner) {
      list->AddCircleFilled(p[i], radius, color);
      run[0] = p[i];
      runLength = 1;
    }
  }
  if (!closed) {
    list->AddCircleFilled(p[0], radius, color);
    list->AddCircleFilled(p[count - 1], radius, color);
  }
}

/// Ends the subpath in progress: strokes or fills it, then clears it.
void finish_subpath(ImDrawList *list, SymbolPaint paint, bool closed,
                    ImU32 color, float thickness) noexcept {
  compact_path(list, closed || (paint == SymbolPaint::Fill));
  const int count = list->_Path.Size;
  if (count < 2) {
    list->PathClear();
    return;
  }
  if (paint == SymbolPaint::Fill) {
    if (count >= 3) {
      list->PathFillConcave(color);
    }
    list->PathClear();
    return;
  }
  if (static_cast<std::size_t>(count) > kMaxStrokePoints) {
    // Longer than any symbol's line; stroked plainly rather than dropped.
    list->PathStroke(color, closed ? ImDrawFlags_Closed : ImDrawFlags_None,
                     thickness);
    return;
  }
  std::memcpy(g_strokePoints.data(), list->_Path.Data,
              static_cast<std::size_t>(count) * sizeof(ImVec2));
  list->PathClear();
  stroke_rounded(list, count, closed, color, thickness);
}

} // namespace

const char *symbol_name(Symbol symbol) noexcept {
  const auto index = static_cast<std::size_t>(symbol);
  return (index < kSymbolCount) ? kSymbolDefinitions[index].name : "";
}

bool find_symbol(const char *name, Symbol *out) noexcept {
  if ((name == nullptr) || (out == nullptr)) {
    return false;
  }
  for (std::size_t i = 0U; i < kSymbolCount; ++i) {
    if (std::strcmp(kSymbolDefinitions[i].name, name) == 0) {
      *out = static_cast<Symbol>(i);
      return true;
    }
  }
  return false;
}

void draw_symbol(ImDrawList *list, Symbol symbol, ImVec2 min, float size,
                 ImU32 color) noexcept {
  const auto index = static_cast<std::size_t>(symbol);
  if ((list == nullptr) || (index >= kSymbolCount) || (size < 1.0F)) {
    return;
  }
  const Parsed &parsed = parsed_table();
  const float scale = size / kGrid;
  const float thickness = std::fmax(1.0F, kStrokeUnits * scale);
  const auto at = [&](float px, float py) noexcept {
    return ImVec2(min.x + (px * scale), min.y + (py * scale));
  };
  const symbol_data::SymbolDefinition &definition = kSymbolDefinitions[index];
  const ImU32 alpha = (color >> IM_COL32_A_SHIFT) & 0xFFU;
  for (std::size_t e = definition.first;
       e < static_cast<std::size_t>(definition.first) + definition.count;
       ++e) {
    const symbol_data::SymbolElement &element = kSymbolElements[e];
    const ImU32 scaledAlpha = (alpha * element.opacity + 127U) / 255U;
    const ImU32 elementColor = (color & ~IM_COL32_A_MASK) |
                               (scaledAlpha << IM_COL32_A_SHIFT);
    list->PathClear();
    bool open = false;
    for (std::size_t o = parsed.first[e];
         o < static_cast<std::size_t>(parsed.first[e]) + parsed.count[e];
         ++o) {
      const Op &op = parsed.ops[o];
      switch (op.kind) {
      case OpKind::Move:
        if (open) {
          finish_subpath(list, element.paint, false, elementColor, thickness);
        }
        list->PathLineTo(at(op.a, op.b));
        open = true;
        break;
      case OpKind::Line:
        list->PathLineTo(at(op.a, op.b));
        break;
      case OpKind::Cubic:
        list->PathBezierCubicCurveTo(at(op.a, op.b), at(op.c, op.d),
                                     at(op.e, op.f));
        break;
      case OpKind::Arc:
        list->PathArcTo(at(op.a, op.b), op.c * scale, op.d, op.e);
        break;
      case OpKind::Close:
        finish_subpath(list, element.paint, true, elementColor, thickness);
        open = false;
        break;
      }
    }
    if (open) {
      finish_subpath(list, element.paint, false, elementColor, thickness);
    }
    list->PathClear();
  }
}

void symbol_item(Symbol symbol, float size, ImU32 color) noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(size, size));
  draw_symbol(ImGui::GetWindowDrawList(), symbol, min, size, color);
}

std::size_t symbol_parse_failures() noexcept {
  return parsed_table().failures;
}

} // namespace engine::editor
