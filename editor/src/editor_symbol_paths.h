// Facet's symbol drawings as data: each symbol is a list of path elements
// on a 16 by 16 grid with a 1 unit margin, each element either stroked at
// 1.4 units or filled, at an opacity. Filled elements at partial opacity
// are the duotone mass that marks the part carrying the meaning. The paths
// use SVG path syntax (M L H V C S A Z, absolute and relative) with
// circular arcs only; editor_symbols.cpp parses them once.

#pragma once

#include <cstdint>

namespace engine::editor::symbol_data {

/// How an element is painted.
enum class SymbolPaint : std::uint8_t { Stroke, Fill };

/// One path of a symbol. opacity scales the colour's alpha, 255 = as given.
struct SymbolElement final {
  SymbolPaint paint;
  std::uint8_t opacity;
  const char *path;
};

/// One symbol: its name and its run of elements in kSymbolElements.
struct SymbolDefinition final {
  const char *name;
  std::uint16_t first;
  std::uint8_t count;
};

inline constexpr SymbolElement kSymbolElements[230] = {
    {SymbolPaint::Fill, 255U,
     "M5 3.4v9.2c0 .5.5.8.9.5l7-4.6a.6.6 0 0 0 0-1l-7-4.6a.6.6 0 0 0-.9.5z"},
    {SymbolPaint::Fill, 255U,
     "M5 3.5H5.8A1 1 0 0 1 6.8 4.5V11.5A1 1 0 0 1 5.8 12.5H5A1 1 0 0 1 4 "
     "11.5V4.5A1 1 0 0 1 5 3.5Z"},
    {SymbolPaint::Fill, 255U,
     "M10.2 3.5H11A1 1 0 0 1 12 4.5V11.5A1 1 0 0 1 11 12.5H10.2A1 1 0 0 1 9.2 "
     "11.5V4.5A1 1 0 0 1 10.2 3.5Z"},
    {SymbolPaint::Fill, 255U,
     "M3.5 4v8c0 .5.5.8.9.5l5.6-4a.6.6 0 0 0 0-1l-5.6-4a.6.6 0 0 0-.9.5z"},
    {SymbolPaint::Fill, 255U,
     "M11.8 3.5H12.2A1 1 0 0 1 13.2 4.5V11.5A1 1 0 0 1 12.2 12.5H11.8A1 1 0 0 "
     "1 10.8 11.5V4.5A1 1 0 0 1 11.8 3.5Z"},
    {SymbolPaint::Fill, 61U,
     "M3.5 2.5h7.3l2.7 2.7v7.3a1 1 0 0 1-1 1h-9a1 1 0 0 1-1-1v-9a1 1 0 0 1 "
     "1-1z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2.5h7.3l2.7 2.7v7.3a1 1 0 0 1-1 1h-9a1 1 0 0 1-1-1v-9a1 1 0 0 1 "
     "1-1z"},
    {SymbolPaint::Stroke, 255U, "M5.5 2.5v3h4.5v-3M5 13.5V10h6v3.5"},
    {SymbolPaint::Stroke, 255U, "M5.5 4 2.5 7l3 3"},
    {SymbolPaint::Stroke, 255U, "M2.5 7h7a3.5 3.5 0 0 1 0 7H8"},
    {SymbolPaint::Stroke, 255U, "M10.5 4l3 3-3 3"},
    {SymbolPaint::Stroke, 255U, "M13.5 7h-7a3.5 3.5 0 0 0 0 7H8"},
    {SymbolPaint::Fill, 255U,
     "M6.3 8A1.7 1.7 0 1 0 9.7 8A1.7 1.7 0 1 0 6.3 8Z"},
    {SymbolPaint::Stroke, 255U, "M8 1.5v4.3M8 10.2v4.3M1.5 8h4.3M10.2 8h4.3"},
    {SymbolPaint::Stroke, 255U,
     "M6.2 3.3 8 1.5l1.8 1.8M6.2 12.7 8 14.5l1.8-1.8M3.3 6.2 1.5 8l1.8 "
     "1.8M12.7 6.2 14.5 8l-1.8 1.8"},
    {SymbolPaint::Fill, 255U,
     "M6.3 8A1.7 1.7 0 1 0 9.7 8A1.7 1.7 0 1 0 6.3 8Z"},
    {SymbolPaint::Stroke, 255U, "M13.4 8.7A5.4 5.4 0 1 1 11.7 4"},
    {SymbolPaint::Stroke, 255U, "M12.4 1.6v2.9H9.5"},
    {SymbolPaint::Fill, 61U,
     "M3.7 7.5H7.3A1.2 1.2 0 0 1 8.5 8.7V12.3A1.2 1.2 0 0 1 7.3 13.5H3.7A1.2 "
     "1.2 0 0 1 2.5 12.3V8.7A1.2 1.2 0 0 1 3.7 7.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M3.7 7.5H7.3A1.2 1.2 0 0 1 8.5 8.7V12.3A1.2 1.2 0 0 1 7.3 13.5H3.7A1.2 "
     "1.2 0 0 1 2.5 12.3V8.7A1.2 1.2 0 0 1 3.7 7.5Z"},
    {SymbolPaint::Stroke, 255U, "M8.5 7.5l5-5M9.6 2.5h3.9v3.9"},
    {SymbolPaint::Fill, 255U,
     "M2.5 12A1.5 1.5 0 1 0 5.5 12A1.5 1.5 0 1 0 2.5 12Z"},
    {SymbolPaint::Stroke, 255U, "M4 12V3.3M4 12h8.7M4 12l5-5"},
    {SymbolPaint::Stroke, 255U,
     "M2.5 4.8 4 3.3l1.5 1.5M11.2 10.5l1.5 1.5-1.5 1.5"},
    {SymbolPaint::Fill, 61U,
     "M2.4 8A5.6 5.6 0 1 0 13.6 8A5.6 5.6 0 1 0 2.4 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.4 8A5.6 5.6 0 1 0 13.6 8A5.6 5.6 0 1 0 2.4 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.4 8h11.2M8 2.4c-2.2 2.2-2.2 9 0 11.2M8 2.4c2.2 2.2 2.2 9 0 11.2"},
    {SymbolPaint::Fill, 61U,
     "M4.5 2.5H11.5A2 2 0 0 1 13.5 4.5V11.5A2 2 0 0 1 11.5 13.5H4.5A2 2 0 0 1 "
     "2.5 11.5V4.5A2 2 0 0 1 4.5 2.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M4.5 2.5H11.5A2 2 0 0 1 13.5 4.5V11.5A2 2 0 0 1 11.5 13.5H4.5A2 2 0 0 1 "
     "2.5 11.5V4.5A2 2 0 0 1 4.5 2.5Z"},
    {SymbolPaint::Stroke, 255U, "M6.2 2.5v11M9.8 2.5v11M2.5 6.2h11M2.5 9.8h11"},
    {SymbolPaint::Fill, 255U, "M3.5 2.5h3v2.5h-3zM9.5 2.5h3v2.5h-3z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2.5v5.5a4.5 4.5 0 0 0 9 0V2.5h-3V8a1.5 1.5 0 0 1-3 0V2.5z"},
    {SymbolPaint::Fill, 61U,
     "M4 8H5A0.8 0.8 0 0 1 5.8 8.8V12.2A0.8 0.8 0 0 1 5 13H4A0.8 0.8 0 0 1 3.2 "
     "12.2V8.8A0.8 0.8 0 0 1 4 8Z"},
    {SymbolPaint::Fill, 61U,
     "M7.5 3.5H8.5A0.8 0.8 0 0 1 9.3 4.3V12.2A0.8 0.8 0 0 1 8.5 13H7.5A0.8 0.8 "
     "0 0 1 6.7 12.2V4.3A0.8 0.8 0 0 1 7.5 3.5Z"},
    {SymbolPaint::Fill, 61U,
     "M11 6H12A0.8 0.8 0 0 1 12.8 6.8V12.2A0.8 0.8 0 0 1 12 13H11A0.8 0.8 0 0 "
     "1 10.2 12.2V6.8A0.8 0.8 0 0 1 11 6Z"},
    {SymbolPaint::Stroke, 255U, "M4.5 13V8.5M8 13V4M11.5 13V6.5"},
    {SymbolPaint::Fill, 61U,
     "M3.3 4.5H8.7A1.8 1.8 0 0 1 10.5 6.3V9.7A1.8 1.8 0 0 1 8.7 11.5H3.3A1.8 "
     "1.8 0 0 1 1.5 9.7V6.3A1.8 1.8 0 0 1 3.3 4.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M3.3 4.5H8.7A1.8 1.8 0 0 1 10.5 6.3V9.7A1.8 1.8 0 0 1 8.7 11.5H3.3A1.8 "
     "1.8 0 0 1 1.5 9.7V6.3A1.8 1.8 0 0 1 3.3 4.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M10.5 7.2l3.3-1.9a.5.5 0 0 1 .7.4v4.6a.5.5 0 0 1-.7.4l-3.3-1.9"},
    {SymbolPaint::Fill, 61U,
     "M5.2 8A2.8 2.8 0 1 0 10.8 8A2.8 2.8 0 1 0 5.2 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M5.2 8A2.8 2.8 0 1 0 10.8 8A2.8 2.8 0 1 0 5.2 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M8 1.5v1.4M8 13.1v1.4M1.5 8h1.4M13.1 8h1.4M3.4 3.4l1 1M11.6 11.6l1 1M3.4 "
     "12.6l1-1M11.6 4.4l1-1"},
    {SymbolPaint::Fill, 61U,
     "M5.6 10.6C4.3 9.6 3.5 8.3 3.5 6.7a4.5 4.5 0 0 1 9 0c0 1.6-.8 2.9-2.1 "
     "3.9v.9H5.6z"},
    {SymbolPaint::Stroke, 255U,
     "M5.6 10.6C4.3 9.6 3.5 8.3 3.5 6.7a4.5 4.5 0 0 1 9 0c0 1.6-.8 2.9-2.1 "
     "3.9v.9H5.6z"},
    {SymbolPaint::Stroke, 255U, "M6.2 13.8h3.6"},
    {SymbolPaint::Fill, 61U, "M6.5 5.5 3 13h10L9.5 5.5z"},
    {SymbolPaint::Stroke, 255U, "M5.6 2.5h4.8l-.9 3h-3z"},
    {SymbolPaint::Stroke, 255U, "M6.5 5.5 3 13h10L9.5 5.5"},
    {SymbolPaint::Fill, 61U, "M2.5 5 8 2l5.5 3L8 8z"},
    {SymbolPaint::Stroke, 255U, "M8 2 13.5 5v6L8 14 2.5 11V5z"},
    {SymbolPaint::Stroke, 255U, "M2.5 5 8 8l5.5-3M8 8v6"},
    {SymbolPaint::Fill, 61U, "M5.2 8h5.6L8 13.5z"},
    {SymbolPaint::Stroke, 255U, "M2.5 13.5 8 2.5l5.5 11z"},
    {SymbolPaint::Stroke, 255U, "M5.2 8h5.6M8 13.5 5.2 8M8 13.5 10.8 8"},
    {SymbolPaint::Fill, 76U, "M8 2 13.5 5v6L8 14 2.5 11V5z"},
    {SymbolPaint::Fill, 140U, "M2.5 5 8 2l5.5 3L8 8z"},
    {SymbolPaint::Stroke, 255U, "M8 2 13.5 5v6L8 14 2.5 11V5z"},
    {SymbolPaint::Stroke, 255U, "M2.5 5 8 8l5.5-3M8 8v6"},
    {SymbolPaint::Fill, 61U,
     "M3.5 2.5a1 1 0 0 1 1-1h5l3 3v9a1 1 0 0 1-1 1h-7a1 1 0 0 1-1-1z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2.5a1 1 0 0 1 1-1h5l3 3v9a1 1 0 0 1-1 1h-7a1 1 0 0 1-1-1z"},
    {SymbolPaint::Stroke, 255U,
     "M9.5 1.5v3h3M6.8 8 5.5 9.5 6.8 11M9.2 8l1.3 1.5L9.2 11"},
    {SymbolPaint::Fill, 61U, "M2.5 6H5l3.5-3v10L5 10H2.5z"},
    {SymbolPaint::Stroke, 255U, "M2.5 6H5l3.5-3v10L5 10H2.5z"},
    {SymbolPaint::Stroke, 255U,
     "M10.6 5.6a3.4 3.4 0 0 1 0 4.8M12.4 3.9a5.8 5.8 0 0 1 0 8.2"},
    {SymbolPaint::Fill, 61U,
     "M4.4 6A3.6 3.6 0 1 0 11.6 6A3.6 3.6 0 1 0 4.4 6Z"},
    {SymbolPaint::Stroke, 255U,
     "M4.4 6A3.6 3.6 0 1 0 11.6 6A3.6 3.6 0 1 0 4.4 6Z"},
    {SymbolPaint::Stroke, 255U, "M8 10.6v3.9M6 12.8l2 1.7 2-1.7"},
    {SymbolPaint::Fill, 61U,
     "M1.5 4.2a1.2 1.2 0 0 1 1.2-1.2h3.4l1.5 1.5h5.7a1.2 1.2 0 0 1 1.2 "
     "1.2v6.1a1.2 1.2 0 0 1-1.2 1.2H2.7a1.2 1.2 0 0 1-1.2-1.2z"},
    {SymbolPaint::Stroke, 255U,
     "M1.5 4.2a1.2 1.2 0 0 1 1.2-1.2h3.4l1.5 1.5h5.7a1.2 1.2 0 0 1 1.2 "
     "1.2v6.1a1.2 1.2 0 0 1-1.2 1.2H2.7a1.2 1.2 0 0 1-1.2-1.2z"},
    {SymbolPaint::Stroke, 255U, "M1.5 6.5h13"},
    {SymbolPaint::Fill, 61U, "M8 2.5 14 5.5 8 8.5 2 5.5z"},
    {SymbolPaint::Stroke, 255U, "M8 2.5 14 5.5 8 8.5 2 5.5z"},
    {SymbolPaint::Stroke, 255U, "M2 8.2l6 3 6-3M2 10.9l6 3 6-3"},
    {SymbolPaint::Fill, 61U,
     "M2.4 8A5.6 5.6 0 1 0 13.6 8A5.6 5.6 0 1 0 2.4 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.4 8A5.6 5.6 0 1 0 13.6 8A5.6 5.6 0 1 0 2.4 8Z"},
    {SymbolPaint::Stroke, 255U, "M2.6 8.7c1.6 1.4 9.2 1.4 10.8 0"},
    {SymbolPaint::Fill, 255U,
     "M4.9 5.6A1.1 1.1 0 1 0 7.1 5.6A1.1 1.1 0 1 0 4.9 5.6Z"},
    {SymbolPaint::Fill, 61U,
     "M2 11.5 6 8l3 2.5 2-1.6 3 2.6v1a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1z"},
    {SymbolPaint::Stroke, 255U,
     "M3.6 2.5H12.4A1.6 1.6 0 0 1 14 4.1V11.9A1.6 1.6 0 0 1 12.4 13.5H3.6A1.6 "
     "1.6 0 0 1 2 11.9V4.1A1.6 1.6 0 0 1 3.6 2.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M4.5 6A1.2 1.2 0 1 0 6.9 6A1.2 1.2 0 1 0 4.5 6Z"},
    {SymbolPaint::Stroke, 255U, "M2 11.5 6 8l3 2.5 2-1.6 3 2.6"},
    {SymbolPaint::Fill, 61U,
     "M2.7 7A4.3 4.3 0 1 0 11.3 7A4.3 4.3 0 1 0 2.7 7Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.7 7A4.3 4.3 0 1 0 11.3 7A4.3 4.3 0 1 0 2.7 7Z"},
    {SymbolPaint::Stroke, 255U, "M10.2 10.2l3.3 3.3"},
    {SymbolPaint::Stroke, 255U, "M8 3v10M3 8h10"},
    {SymbolPaint::Fill, 61U,
     "M6.47 3.56L6.78 1.72A6.4 6.4 0 0 1 9.22 1.72L9.53 3.56A4.7 4.7 0 0 1 "
     "11.08 4.45L12.83 3.80A6.4 6.4 0 0 1 14.05 5.92L12.61 7.10A4.7 4.7 0 0 1 "
     "12.61 8.90L14.05 10.08A6.4 6.4 0 0 1 12.83 12.20L11.08 11.55A4.7 4.7 0 0 "
     "1 9.53 12.44L9.22 14.28A6.4 6.4 0 0 1 6.78 14.28L6.47 12.44A4.7 4.7 0 0 "
     "1 4.92 11.55L3.17 12.20A6.4 6.4 0 0 1 1.95 10.08L3.39 8.90A4.7 4.7 0 0 1 "
     "3.39 7.10L1.95 5.92A6.4 6.4 0 0 1 3.17 3.80L4.92 4.45A4.7 4.7 0 0 1 6.47 "
     "3.56Z"},
    {SymbolPaint::Stroke, 255U,
     "M6.47 3.56L6.78 1.72A6.4 6.4 0 0 1 9.22 1.72L9.53 3.56A4.7 4.7 0 0 1 "
     "11.08 4.45L12.83 3.80A6.4 6.4 0 0 1 14.05 5.92L12.61 7.10A4.7 4.7 0 0 1 "
     "12.61 8.90L14.05 10.08A6.4 6.4 0 0 1 12.83 12.20L11.08 11.55A4.7 4.7 0 0 "
     "1 9.53 12.44L9.22 14.28A6.4 6.4 0 0 1 6.78 14.28L6.47 12.44A4.7 4.7 0 0 "
     "1 4.92 11.55L3.17 12.20A6.4 6.4 0 0 1 1.95 10.08L3.39 8.90A4.7 4.7 0 0 1 "
     "3.39 7.10L1.95 5.92A6.4 6.4 0 0 1 3.17 3.80L4.92 4.45A4.7 4.7 0 0 1 6.47 "
     "3.56Z"},
    {SymbolPaint::Stroke, 255U, "M6 8A2 2 0 1 0 10 8A2 2 0 1 0 6 8Z"},
    {SymbolPaint::Fill, 61U,
     "M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8s-2.4 4.5-6.5 4.5S1.5 8 1.5 8z"},
    {SymbolPaint::Stroke, 255U,
     "M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8s-2.4 4.5-6.5 4.5S1.5 8 1.5 8z"},
    {SymbolPaint::Fill, 255U, "M6 8A2 2 0 1 0 10 8A2 2 0 1 0 6 8Z"},
    {SymbolPaint::Fill, 61U,
     "M5.1 7H10.9A1.6 1.6 0 0 1 12.5 8.6V12.4A1.6 1.6 0 0 1 10.9 14H5.1A1.6 "
     "1.6 0 0 1 3.5 12.4V8.6A1.6 1.6 0 0 1 5.1 7Z"},
    {SymbolPaint::Stroke, 255U,
     "M5.1 7H10.9A1.6 1.6 0 0 1 12.5 8.6V12.4A1.6 1.6 0 0 1 10.9 14H5.1A1.6 "
     "1.6 0 0 1 3.5 12.4V8.6A1.6 1.6 0 0 1 5.1 7Z"},
    {SymbolPaint::Stroke, 255U, "M5.5 7V5a2.5 2.5 0 0 1 5 0v2"},
    {SymbolPaint::Fill, 61U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U, "M8 7.3v3.9"},
    {SymbolPaint::Fill, 255U,
     "M7.1 5A0.9 0.9 0 1 0 8.9 5A0.9 0.9 0 1 0 7.1 5Z"},
    {SymbolPaint::Fill, 61U,
     "M7.1 2.6a1 1 0 0 1 1.8 0l5.4 9.6a1 1 0 0 1-.9 1.5H2.6a1 1 0 0 1-.9-1.5z"},
    {SymbolPaint::Stroke, 255U,
     "M7.1 2.6a1 1 0 0 1 1.8 0l5.4 9.6a1 1 0 0 1-.9 1.5H2.6a1 1 0 0 1-.9-1.5z"},
    {SymbolPaint::Stroke, 255U, "M8 6.4v3.1"},
    {SymbolPaint::Fill, 255U,
     "M7.1 11.5A0.9 0.9 0 1 0 8.9 11.5A0.9 0.9 0 1 0 7.1 11.5Z"},
    {SymbolPaint::Fill, 61U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U, "M5.9 5.9l4.2 4.2M10.1 5.9l-4.2 4.2"},
    {SymbolPaint::Fill, 61U,
     "M4 4.5h8l-.7 8.1a1 1 0 0 1-1 .9H5.7a1 1 0 0 1-1-.9z"},
    {SymbolPaint::Stroke, 255U,
     "M2.5 4.5h11M6 4.5V3a.6.6 0 0 1 .6-.6h2.8a.6.6 0 0 1 .6.6v1.5M4 4.5l.7 "
     "8.1a1 1 0 0 0 1 .9h4.6a1 1 0 0 0 1-.9l.7-8.1"},
    {SymbolPaint::Fill, 61U,
     "M4 6H10A1.5 1.5 0 0 1 11.5 7.5V12A1.5 1.5 0 0 1 10 13.5H4A1.5 1.5 0 0 1 "
     "2.5 12V7.5A1.5 1.5 0 0 1 4 6Z"},
    {SymbolPaint::Stroke, 255U,
     "M4 6H10A1.5 1.5 0 0 1 11.5 7.5V12A1.5 1.5 0 0 1 10 13.5H4A1.5 1.5 0 0 1 "
     "2.5 12V7.5A1.5 1.5 0 0 1 4 6Z"},
    {SymbolPaint::Stroke, 255U, "M4.5 3.8h7.5a1.5 1.5 0 0 1 1.5 1.5v6"},
    {SymbolPaint::Stroke, 255U, "M8 2.5v8M4.5 7 8 10.5 11.5 7"},
    {SymbolPaint::Stroke, 255U, "M3 13.5h10"},
    {SymbolPaint::Stroke, 255U, "M6 3.8 10.2 8 6 12.2"},
    {SymbolPaint::Stroke, 255U, "M3.8 6 8 10.2 12.2 6"},
    {SymbolPaint::Fill, 255U,
     "M2.3 8A1.2 1.2 0 1 0 4.7 8A1.2 1.2 0 1 0 2.3 8Z"},
    {SymbolPaint::Fill, 255U,
     "M6.8 8A1.2 1.2 0 1 0 9.2 8A1.2 1.2 0 1 0 6.8 8Z"},
    {SymbolPaint::Fill, 255U,
     "M11.3 8A1.2 1.2 0 1 0 13.7 8A1.2 1.2 0 1 0 11.3 8Z"},
    {SymbolPaint::Fill, 61U,
     "M3.5 2.5H12.5A2 2 0 0 1 14.5 4.5V11.5A2 2 0 0 1 12.5 13.5H3.5A2 2 0 0 1 "
     "1.5 11.5V4.5A2 2 0 0 1 3.5 2.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2.5H12.5A2 2 0 0 1 14.5 4.5V11.5A2 2 0 0 1 12.5 13.5H3.5A2 2 0 0 1 "
     "1.5 11.5V4.5A2 2 0 0 1 3.5 2.5Z"},
    {SymbolPaint::Stroke, 255U, "M4.5 6.3l2 2-2 2M8.2 10.3h3.3"},
    {SymbolPaint::Fill, 61U,
     "M3 2.5H4.5A1.5 1.5 0 0 1 6 4V12A1.5 1.5 0 0 1 4.5 13.5H3A1.5 1.5 0 0 1 "
     "1.5 12V4A1.5 1.5 0 0 1 3 2.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2.5H12.5A2 2 0 0 1 14.5 4.5V11.5A2 2 0 0 1 12.5 13.5H3.5A2 2 0 0 1 "
     "1.5 11.5V4.5A2 2 0 0 1 3.5 2.5Z"},
    {SymbolPaint::Stroke, 255U, "M6 2.5v11"},
    {SymbolPaint::Fill, 61U, "M4.5 4.8h7v2.7a3.5 3.5 0 0 1-7 0z"},
    {SymbolPaint::Stroke, 255U,
     "M6 1.8v3M10 1.8v3M4.5 4.8h7v2.7a3.5 3.5 0 0 1-7 0zM8 11v3.2"},
    {SymbolPaint::Fill, 61U,
     "M2.4 8A5.6 5.6 0 1 0 13.6 8A5.6 5.6 0 1 0 2.4 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.4 8A5.6 5.6 0 1 0 13.6 8A5.6 5.6 0 1 0 2.4 8Z"},
    {SymbolPaint::Stroke, 255U, "M6.8 5.5 9.3 8l-2.5 2.5"},
    {SymbolPaint::Stroke, 255U, "M2.5 4h11M4.5 8h7M6.5 12h3"},
    {SymbolPaint::Stroke, 255U,
     "M6.8 9.2a2.6 2.6 0 0 0 3.7 0l2-2a2.6 2.6 0 0 0-3.7-3.7l-.6.6"},
    {SymbolPaint::Stroke, 255U,
     "M9.2 6.8a2.6 2.6 0 0 0-3.7 0l-2 2a2.6 2.6 0 0 0 3.7 3.7l.6-.6"},
    {SymbolPaint::Fill, 61U, "M1.5 13.5 6 7.2l2.8 3.3 1.9-2.3 3.8 5.3z"},
    {SymbolPaint::Stroke, 255U, "M1.5 13.5 6 7.2l2.8 3.3 1.9-2.3 3.8 5.3z"},
    {SymbolPaint::Stroke, 255U, "M11.6 5.6V1.8M9.9 3.5l1.7-1.7 1.7 1.7"},
    {SymbolPaint::Fill, 61U,
     "M1.5 11.2c2.2-1.4 4.3-1.4 6.5 0s4.3 1.4 6.5 0v2.3h-13z"},
    {SymbolPaint::Stroke, 115U, "M1.5 5.5c2.2-3 4.3-3 6.5 0s4.3 3 6.5 0"},
    {SymbolPaint::Stroke, 255U,
     "M1.5 11.2c2.2-1.4 4.3-1.4 6.5 0s4.3 1.4 6.5 0"},
    {SymbolPaint::Fill, 61U, "M1.5 13.5 4.6 8h6.8l3.1 5.5z"},
    {SymbolPaint::Stroke, 255U, "M1.5 13.5 4.6 8h6.8l3.1 5.5"},
    {SymbolPaint::Stroke, 255U, "M2 4.5h12"},
    {SymbolPaint::Fill, 61U,
     "M13.6 2.4c.6.6-3.4 6-5 7.6L6 7.4c1.6-1.6 7-5.6 7.6-5z"},
    {SymbolPaint::Stroke, 255U,
     "M13.6 2.4c.6.6-3.4 6-5 7.6L6 7.4c1.6-1.6 7-5.6 7.6-5z"},
    {SymbolPaint::Stroke, 255U,
     "M6 9.2c-1.6-.2-2.7.7-3 2.2-.2 1-.6 1.7-1.5 2.1 2.6.6 5 0 5.6-2.2"},
    {SymbolPaint::Fill, 61U, "M8 1.8 11.8 7H10l3 4.5H3L6 7H4.2z"},
    {SymbolPaint::Stroke, 255U, "M8 1.8 11.8 7H10l3 4.5H3L6 7H4.2z"},
    {SymbolPaint::Stroke, 255U, "M8 11.5v3"},
    {SymbolPaint::Fill, 61U, "M2 12.5 5 4l6 1.5 3 7z"},
    {SymbolPaint::Stroke, 255U,
     "M2 12.5 5 4l6 1.5 3 7zM5 4l2.5 8.5M11 5.5l-3.5 7"},
    {SymbolPaint::Fill, 61U, "M8 2.5 13.5 8 8 13.5 2.5 8z"},
    {SymbolPaint::Stroke, 255U, "M8 2.5 13.5 8 8 13.5 2.5 8z"},
    {SymbolPaint::Stroke, 255U, "M2.5 13.5C6.5 13.5 6.5 2.5 13.5 2.5"},
    {SymbolPaint::Fill, 255U,
     "M1.2 13.5A1.3 1.3 0 1 0 3.8 13.5A1.3 1.3 0 1 0 1.2 13.5Z"},
    {SymbolPaint::Fill, 255U,
     "M12.2 2.5A1.3 1.3 0 1 0 14.8 2.5A1.3 1.3 0 1 0 12.2 2.5Z"},
    {SymbolPaint::Stroke, 255U, "M5.3 10.7 10.7 5.3"},
    {SymbolPaint::Fill, 61U,
     "M2.1 12A1.9 1.9 0 1 0 5.9 12A1.9 1.9 0 1 0 2.1 12Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.1 12A1.9 1.9 0 1 0 5.9 12A1.9 1.9 0 1 0 2.1 12Z"},
    {SymbolPaint::Fill, 61U,
     "M10.1 4A1.9 1.9 0 1 0 13.9 4A1.9 1.9 0 1 0 10.1 4Z"},
    {SymbolPaint::Stroke, 255U,
     "M10.1 4A1.9 1.9 0 1 0 13.9 4A1.9 1.9 0 1 0 10.1 4Z"},
    {SymbolPaint::Fill, 61U,
     "M2.9 2.5H6.6A1.4 1.4 0 0 1 8 3.9V5.6A1.4 1.4 0 0 1 6.6 7H2.9A1.4 1.4 0 0 "
     "1 1.5 5.6V3.9A1.4 1.4 0 0 1 2.9 2.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.9 2.5H6.6A1.4 1.4 0 0 1 8 3.9V5.6A1.4 1.4 0 0 1 6.6 7H2.9A1.4 1.4 0 0 "
     "1 1.5 5.6V3.9A1.4 1.4 0 0 1 2.9 2.5Z"},
    {SymbolPaint::Stroke, 255U,
     "M9.4 9H13.1A1.4 1.4 0 0 1 14.5 10.4V12.1A1.4 1.4 0 0 1 13.1 13.5H9.4A1.4 "
     "1.4 0 0 1 8 12.1V10.4A1.4 1.4 0 0 1 9.4 9Z"},
    {SymbolPaint::Stroke, 255U, "M4.8 7v4.2H8"},
    {SymbolPaint::Stroke, 255U,
     "M12.6 6.4A4.6 4.6 0 0 0 4 5.4M3.4 9.6A4.6 4.6 0 0 0 12 10.6"},
    {SymbolPaint::Stroke, 255U, "M4 2.7v2.7h2.7M12 13.3v-2.7H9.3"},
    {SymbolPaint::Fill, 61U,
     "M3.5 2H5.8A1.5 1.5 0 0 1 7.3 3.5V5.8A1.5 1.5 0 0 1 5.8 7.3H3.5A1.5 1.5 0 "
     "0 1 2 5.8V3.5A1.5 1.5 0 0 1 3.5 2Z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2H5.8A1.5 1.5 0 0 1 7.3 3.5V5.8A1.5 1.5 0 0 1 5.8 7.3H3.5A1.5 1.5 0 "
     "0 1 2 5.8V3.5A1.5 1.5 0 0 1 3.5 2Z"},
    {SymbolPaint::Stroke, 255U,
     "M10.2 2H12.5A1.5 1.5 0 0 1 14 3.5V5.8A1.5 1.5 0 0 1 12.5 7.3H10.2A1.5 "
     "1.5 0 0 1 8.7 5.8V3.5A1.5 1.5 0 0 1 10.2 2Z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 8.7H5.8A1.5 1.5 0 0 1 7.3 10.2V12.5A1.5 1.5 0 0 1 5.8 14H3.5A1.5 "
     "1.5 0 0 1 2 12.5V10.2A1.5 1.5 0 0 1 3.5 8.7Z"},
    {SymbolPaint::Stroke, 255U,
     "M10.2 8.7H12.5A1.5 1.5 0 0 1 14 10.2V12.5A1.5 1.5 0 0 1 12.5 14H10.2A1.5 "
     "1.5 0 0 1 8.7 12.5V10.2A1.5 1.5 0 0 1 10.2 8.7Z"},
    {SymbolPaint::Fill, 61U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U, "M8 4.8V8l2.2 1.6"},
    {SymbolPaint::Fill, 61U,
     "M2.5 3.6c2-.8 3.8-.6 5.5.6v8.8c-1.7-1.2-3.5-1.4-5.5-.6z"},
    {SymbolPaint::Stroke, 255U,
     "M2.5 3.6c2-.8 3.8-.6 5.5.6 1.7-1.2 3.5-1.4 "
     "5.5-.6v8.8c-2-.8-3.8-.6-5.5.6-1.7-1.2-3.5-1.4-5.5-.6zM8 4.2V13"},
    {SymbolPaint::Stroke, 255U,
     "M4.6 2.8C3.2 2.8 3.2 4.3 3.2 5.8S2.4 7.8 1.6 8c.8.2 1.6.7 1.6 2.2s0 3 "
     "1.4 3M11.4 2.8c1.4 0 1.4 1.5 1.4 3s.8 2 1.6 2.2c-.8.2-1.6.7-1.6 2.2s0 "
     "3-1.4 3"},
    {SymbolPaint::Stroke, 255U, "M6.2 6.1l3.6 3.8M9.8 6.1 6.2 9.9"},
    {SymbolPaint::Stroke, 255U, "M9.8 3.8 5.6 8l4.2 4.2"},
    {SymbolPaint::Fill, 61U,
     "M8 2H8A4 4 0 0 1 12 6V10A4 4 0 0 1 8 14H8A4 4 0 0 1 4 10V6A4 4 0 0 1 8 "
     "2Z"},
    {SymbolPaint::Stroke, 255U,
     "M8 2H8A4 4 0 0 1 12 6V10A4 4 0 0 1 8 14H8A4 4 0 0 1 4 10V6A4 4 0 0 1 8 "
     "2Z"},
    {SymbolPaint::Fill, 61U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U, "M2 8A6 6 0 1 0 14 8A6 6 0 1 0 2 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M5.2 8A2.8 2.8 0 1 0 10.8 8A2.8 2.8 0 1 0 5.2 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M1.5 4.2a1.2 1.2 0 0 1 1.2-1.2h3.4l1.5 1.5h5.1a1.2 1.2 0 0 1 1.2 1.2V7"},
    {SymbolPaint::Fill, 61U,
     "M1.5 12.3V5.5M2.6 13h9.6a1.2 1.2 0 0 0 1.1-.8l1.5-4a.9.9 0 0 "
     "0-.9-1.2H4.6a1.2 1.2 0 0 0-1.1.8z"},
    {SymbolPaint::Stroke, 255U,
     "M2.6 13h9.6a1.2 1.2 0 0 0 1.1-.8l1.5-4a.9.9 0 0 0-.9-1.2H4.6a1.2 1.2 0 0 "
     "0-1.1.8L1.5 12.3"},
    {SymbolPaint::Fill, 61U,
     "M5.4 5A2.6 2.6 0 1 0 10.6 5A2.6 2.6 0 1 0 5.4 5Z"},
    {SymbolPaint::Stroke, 255U,
     "M5.4 5A2.6 2.6 0 1 0 10.6 5A2.6 2.6 0 1 0 5.4 5Z"},
    {SymbolPaint::Stroke, 255U, "M3 14c.4-3 2.4-4.6 5-4.6s4.6 1.6 5 4.6"},
    {SymbolPaint::Fill, 255U,
     "M5.6 4H10.4A1.6 1.6 0 0 1 12 5.6V10.4A1.6 1.6 0 0 1 10.4 12H5.6A1.6 1.6 "
     "0 0 1 4 10.4V5.6A1.6 1.6 0 0 1 5.6 4Z"},
    {SymbolPaint::Fill, 61U,
     "M3.5 2.5a1 1 0 0 1 1-1h5l3 3v9a1 1 0 0 1-1 1h-7a1 1 0 0 1-1-1z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2.5a1 1 0 0 1 1-1h5l3 3v9a1 1 0 0 1-1 1h-7a1 1 0 0 1-1-1z"},
    {SymbolPaint::Stroke, 255U, "M9.5 1.5v3h3M5.8 8.5h4.4M5.8 11h2.8"},
    {SymbolPaint::Stroke, 255U, "M3.5 8h9"},
    {SymbolPaint::Stroke, 255U,
     "M5 3.5h6a1.5 1.5 0 0 1 1.5 1.5v6a1.5 1.5 0 0 1-1.5 1.5H5a1.5 1.5 0 0 "
     "1-1.5-1.5V5A1.5 1.5 0 0 1 5 3.5z"},
    {SymbolPaint::Stroke, 255U,
     "M4.5 6h5a1 1 0 0 1 1 1v5a1 1 0 0 1-1 1h-5a1 1 0 0 1-1-1V7a1 1 0 0 1 "
     "1-1z"},
    {SymbolPaint::Stroke, 255U, "M6 3.5h5.5A1 1 0 0 1 12.5 4.5V10"},
    {SymbolPaint::Stroke, 255U, "M4 4l8 8M12 4l-8 8"},
    {SymbolPaint::Fill, 61U,
     "M7 2.5L8.4 6.6L12.5 8L8.4 9.4L7 13.5L5.6 9.4L1.5 8L5.6 6.6Z"},
    {SymbolPaint::Stroke, 255U,
     "M7 2.5L8.4 6.6L12.5 8L8.4 9.4L7 13.5L5.6 9.4L1.5 8L5.6 6.6Z"},
    {SymbolPaint::Fill, 255U,
     "M12.5 1.5l.6 1.4 1.4.6-1.4.6-.6 1.4-.6-1.4-1.4-.6 1.4-.6z"},
    {SymbolPaint::Fill, 61U,
     "M3 4H13A1.5 1.5 0 0 1 14.5 5.5V10.5A1.5 1.5 0 0 1 13 12H3A1.5 1.5 0 0 1 "
     "1.5 10.5V5.5A1.5 1.5 0 0 1 3 4Z"},
    {SymbolPaint::Stroke, 255U,
     "M3 4H13A1.5 1.5 0 0 1 14.5 5.5V10.5A1.5 1.5 0 0 1 13 12H3A1.5 1.5 0 0 1 "
     "1.5 10.5V5.5A1.5 1.5 0 0 1 3 4Z"},
    {SymbolPaint::Stroke, 255U, "M4.3 7h.6M7.7 7h.6M11.1 7h.6M5.4 9.5h5.2"},
    {SymbolPaint::Fill, 61U,
     "M4.8 9H11.3A2.4 2.4 0 0 0 11.6 4.3A3.7 3.7 0 0 0 4.6 5A2.05 2.05 0 0 0 "
     "4.8 9Z"},
    {SymbolPaint::Stroke, 255U,
     "M4.8 9H11.3A2.4 2.4 0 0 0 11.6 4.3A3.7 3.7 0 0 0 4.6 5A2.05 2.05 0 0 0 "
     "4.8 9Z"},
    {SymbolPaint::Stroke, 255U, "M2.5 11.6h11M5 14h6"},
    {SymbolPaint::Fill, 61U, "M2 11.4H14V14H2Z"},
    {SymbolPaint::Stroke, 255U, "M2.6 2.6 8 9l5.4-6.4M13.4 6V2.6H10"},
    {SymbolPaint::Stroke, 255U, "M2 11.4h12"},
    {SymbolPaint::Stroke, 255U,
     "M1.5 5V3.5A1.5 1.5 0 0 1 3 2H5M11 2H13A1.5 1.5 0 0 1 14.5 3.5V5M14.5 "
     "11V12.5A1.5 1.5 0 0 1 13 14H11M5 14H3A1.5 1.5 0 0 1 1.5 12.5V11"},
    {SymbolPaint::Fill, 61U,
     "M5.1 8A2.9 2.9 0 1 0 10.9 8A2.9 2.9 0 1 0 5.1 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M5.1 8A2.9 2.9 0 1 0 10.9 8A2.9 2.9 0 1 0 5.1 8Z"},
    {SymbolPaint::Fill, 61U,
     "M6.3 5A2.2 2.2 0 1 0 10.7 5A2.2 2.2 0 1 0 6.3 5ZM3.8 11A2.2 2.2 0 1 0 "
     "8.2 11A2.2 2.2 0 1 0 3.8 11Z"},
    {SymbolPaint::Stroke, 255U,
     "M6.3 5A2.2 2.2 0 1 0 10.7 5A2.2 2.2 0 1 0 6.3 5ZM3.8 11A2.2 2.2 0 1 0 "
     "8.2 11A2.2 2.2 0 1 0 3.8 11Z"},
    {SymbolPaint::Stroke, 255U, "M2 5h4.3M10.7 5H14M2 11h1.8M8.2 11H14"},
    {SymbolPaint::Fill, 61U,
     "M3.5 2H12.5A1.5 1.5 0 0 1 14 3.5V9L9 14H3.5A1.5 1.5 0 0 1 2 12.5V3.5A1.5 "
     "1.5 0 0 1 3.5 2Z"},
    {SymbolPaint::Stroke, 255U,
     "M3.5 2H12.5A1.5 1.5 0 0 1 14 3.5V9L9 14H3.5A1.5 1.5 0 0 1 2 12.5V3.5A1.5 "
     "1.5 0 0 1 3.5 2Z"},
    {SymbolPaint::Stroke, 255U, "M14 9H10.5A1.5 1.5 0 0 0 9 10.5V14"},
    {SymbolPaint::Fill, 61U, "M3.4 11A4.6 4.6 0 0 1 12.6 11Z"},
    {SymbolPaint::Stroke, 255U, "M3.4 11A4.6 4.6 0 0 1 12.6 11"},
    {SymbolPaint::Stroke, 255U,
     "M1.5 11h13M4.5 13.9h7M8 2v1.7M2.9 4.7l1.2 1.2M13.1 4.7l-1.2 1.2"},
    {SymbolPaint::Fill, 61U,
     "M5 1.9 7.9 4.8 5 7.7 2.1 4.8ZM11.4 6 14 8.6 11.4 11.2 8.8 8.6ZM5.4 10 "
     "7.4 12 5.4 14 3.4 12Z"},
    {SymbolPaint::Stroke, 255U,
     "M5 1.9 7.9 4.8 5 7.7 2.1 4.8ZM11.4 6 14 8.6 11.4 11.2 8.8 8.6ZM5.4 10 "
     "7.4 12 5.4 14 3.4 12Z"},
    {SymbolPaint::Fill, 255U,
     "M1.6 12.6A1.6 1.6 0 1 0 4.8 12.6A1.6 1.6 0 1 0 1.6 12.6Z"},
    {SymbolPaint::Stroke, 255U,
     "M4.9 12.6H10A2.2 2.2 0 0 0 10 8.2H6A2.2 2.2 0 0 1 6 3.8H13M11 1.8 13 3.8 "
     "11 5.8"},
    {SymbolPaint::Fill, 61U,
     "M2.5 3.5A1 1 0 0 1 3.5 2.5H8L13.6 8.1A1 1 0 0 1 13.6 9.5L9.5 13.6A1 1 0 "
     "0 1 8.1 13.6L2.5 8Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.5 3.5A1 1 0 0 1 3.5 2.5H8L13.6 8.1A1 1 0 0 1 13.6 9.5L9.5 13.6A1 1 0 "
     "0 1 8.1 13.6L2.5 8Z"},
    {SymbolPaint::Fill, 255U,
     "M4.3 5.4A1.1 1.1 0 1 0 6.5 5.4A1.1 1.1 0 1 0 4.3 5.4Z"},
    {SymbolPaint::Stroke, 255U,
     "M2.5 5.5V3.5A1 1 0 0 1 3.5 2.5H5.5M10.5 2.5H12.5A1 1 0 0 1 13.5 "
     "3.5V5.5M13.5 10.5V12.5A1 1 0 0 1 12.5 13.5H10.5M5.5 13.5H3.5A1 1 0 0 1 "
     "2.5 12.5V10.5"},
    {SymbolPaint::Fill, 255U,
     "M6.7 5.7H9.3A1 1 0 0 1 10.3 6.7V9.3A1 1 0 0 1 9.3 10.3H6.7A1 1 0 0 1 5.7 "
     "9.3V6.7A1 1 0 0 1 6.7 5.7Z"},
};

/// In Symbol order (editor_symbols.h).
inline constexpr SymbolDefinition kSymbolDefinitions[86] = {
    {"play", 0U, 1U},           {"pause", 1U, 2U},
    {"step", 3U, 2U},           {"save", 5U, 3U},
    {"undo", 8U, 2U},           {"redo", 10U, 2U},
    {"move", 12U, 3U},          {"rotate", 15U, 3U},
    {"scale", 18U, 3U},         {"local", 21U, 3U},
    {"world", 24U, 3U},         {"grid", 27U, 3U},
    {"snap", 30U, 2U},          {"stats", 32U, 4U},
    {"camera", 36U, 3U},        {"sun", 39U, 3U},
    {"bulb", 42U, 3U},          {"spot", 45U, 3U},
    {"entity", 48U, 3U},        {"mesh", 51U, 3U},
    {"prefab", 54U, 4U},        {"script", 58U, 3U},
    {"audio", 61U, 3U},         {"physics", 64U, 3U},
    {"folder", 67U, 3U},        {"scene", 70U, 3U},
    {"material", 73U, 4U},      {"texture", 77U, 4U},
    {"search", 81U, 3U},        {"plus", 84U, 1U},
    {"gear", 85U, 3U},          {"eye", 88U, 3U},
    {"lock", 91U, 3U},          {"info", 94U, 4U},
    {"warn", 98U, 4U},          {"error", 102U, 3U},
    {"trash", 105U, 2U},        {"collapse", 107U, 3U},
    {"follow", 110U, 2U},       {"chevron-right", 112U, 1U},
    {"chevron-down", 113U, 1U}, {"more", 114U, 3U},
    {"terminal", 117U, 3U},     {"sidebar", 120U, 3U},
    {"plug", 123U, 2U},         {"reveal", 125U, 3U},
    {"filter", 128U, 1U},       {"link", 129U, 2U},
    {"raise", 131U, 3U},        {"smooth", 134U, 3U},
    {"flatten", 137U, 3U},      {"paint", 140U, 3U},
    {"foliage", 143U, 3U},      {"navmesh", 146U, 2U},
    {"keyframe", 148U, 2U},     {"curve", 150U, 3U},
    {"bone", 153U, 5U},         {"state", 158U, 4U},
    {"loop", 162U, 2U},         {"template", 164U, 5U},
    {"clock", 169U, 3U},        {"book", 172U, 2U},
    {"variable", 174U, 2U},     {"back", 176U, 1U},
    {"collider", 177U, 2U},     {"brush", 179U, 3U},
    {"folder-open", 182U, 3U},  {"person", 185U, 3U},
    {"stop", 188U, 1U},         {"file", 189U, 3U},
    {"sparkle", 197U, 3U},      {"minimize", 192U, 1U},
    {"maximize", 193U, 1U},     {"restore", 194U, 2U},
    {"close", 196U, 1U},        {"keyboard", 200U, 3U},
    {"fog", 203U, 3U},          {"reflection", 206U, 3U},
    {"capture", 209U, 3U},      {"sliders", 212U, 3U},
    {"decal", 215U, 3U},        {"sky", 218U, 3U},
    {"scatter", 221U, 2U},      {"route", 223U, 2U},
    {"tag", 225U, 3U},          {"frame", 228U, 2U},
};

} // namespace engine::editor::symbol_data
