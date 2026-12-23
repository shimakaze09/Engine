// Implements the icon file writers (icon_files.h). The .ico and .icns
// containers are a header and a list of pictures, written here; the PNGs
// inside them are encoded by stb_image_write.

#include "icon_files.h"

#include "engine/core/app_icon.h"

#include <cstddef>

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wunused-function"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996) // sprintf deprecated
#pragma warning(disable : 4244) // int to short conversions
#pragma warning(disable : 4505) // unreferenced static encoders
#endif
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace engine::tools {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr int kChannels = 4;

/// The sizes a Windows icon file holds: 16, 20, 24 and 32 for the title bar
/// and small lists at 100 to 200%, 32 to 64 for the taskbar, 48 to 256 for
/// Explorer's views.
constexpr int kWindowsSides[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
/// The size Windows reads as a PNG rather than a bitmap.
constexpr int kWindowsPngSide = 256;

/// One picture of a macOS icon file, by the type code that names its size.
struct IcnsPicture final {
  const char *type;
  int side;
};
constexpr IcnsPicture kApplePictures[] = {
    {"ic11", 32},  {"ic12", 64},  {"ic07", 128}, {"ic13", 256},
    {"ic08", 256}, {"ic14", 512}, {"ic09", 512}, {"ic10", 1024},
};
/// The part of the picture Apple's icon grid leaves clear on each side: its
/// tile is 824 of 1024 points.
constexpr float kAppleMargin = 100.0F / 1024.0F;

void put_little(Bytes &out, std::uint32_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFU));
  }
}

void put_big(Bytes &out, std::uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFU));
  }
}

/// The icon's pixels, or empty when it cannot be drawn at that size.
Bytes raster(int side, float margin) {
  if ((side <= 0) || (side > core::kMaxAppIconSide)) {
    return {};
  }
  const auto across = static_cast<std::size_t>(side);
  Bytes pixels(across * across * kChannels);
  if (!core::raster_app_icon(side, margin, pixels.data(), pixels.size())) {
    return {};
  }
  return pixels;
}

void append(void *context, void *data, int size) {
  auto *out = static_cast<Bytes *>(context);
  const auto *bytes = static_cast<const std::uint8_t *>(data);
  out->insert(out->end(), bytes, bytes + size);
}

/// The picture an .ico holds below 256 pixels: a 32-bit bitmap, its rows
/// from the bottom, then the one-bit mask older readers take the shape
/// from. The bitmap's height counts both.
Bytes windows_bitmap(int side) {
  const Bytes pixels = raster(side, 0.0F);
  if (pixels.empty()) {
    return {};
  }
  const auto across = static_cast<std::size_t>(side);
  // Each mask row is padded to four bytes.
  const std::size_t maskStride = ((across + 31U) / 32U) * 4U;
  Bytes out;
  put_little(out, 40U, 4); // The header's own size.
  put_little(out, static_cast<std::uint32_t>(side), 4);
  put_little(out, static_cast<std::uint32_t>(side * 2), 4);
  put_little(out, 1U, 2);  // Planes.
  put_little(out, 32U, 2); // Bits a pixel.
  put_little(out, 0U, 4);  // Uncompressed.
  put_little(out,
             static_cast<std::uint32_t>(pixels.size() + (maskStride * across)),
             4);
  put_little(out, 0U, 4); // Pixels a metre, unused, both ways.
  put_little(out, 0U, 4);
  put_little(out, 0U, 4); // Palette entries: none.
  put_little(out, 0U, 4);
  for (std::size_t row = across; row > 0U; --row) {
    for (std::size_t column = 0U; column < across; ++column) {
      const std::uint8_t *pixel =
          &pixels[(((row - 1U) * across) + column) * kChannels];
      out.insert(out.end(), {pixel[2], pixel[1], pixel[0], pixel[3]});
    }
  }
  Bytes mask(maskStride * across, std::uint8_t{0U});
  for (std::size_t row = 0U; row < across; ++row) {
    for (std::size_t column = 0U; column < across; ++column) {
      const std::size_t at = (((across - 1U - row) * across) + column);
      if (pixels[(at * kChannels) + 3U] == 0U) {
        mask[(row * maskStride) + (column / 8U)] |=
            static_cast<std::uint8_t>(0x80U >> (column % 8U));
      }
    }
  }
  out.insert(out.end(), mask.begin(), mask.end());
  return out;
}

} // namespace

std::vector<std::uint8_t> app_icon_png(int side, float margin) {
  const Bytes pixels = raster(side, margin);
  Bytes png;
  if (pixels.empty() ||
      (stbi_write_png_to_func(&append, &png, side, side, kChannels,
                              pixels.data(), side * kChannels) == 0)) {
    return {};
  }
  return png;
}

std::vector<std::uint8_t> app_icon_ico() {
  std::vector<Bytes> pictures;
  for (const int side : kWindowsSides) {
    pictures.push_back((side >= kWindowsPngSide) ? app_icon_png(side, 0.0F)
                                                 : windows_bitmap(side));
    if (pictures.back().empty()) {
      return {};
    }
  }
  constexpr std::size_t kHeaderBytes = 6U;
  constexpr std::size_t kEntryBytes = 16U;
  Bytes out;
  put_little(out, 0U, 2);
  put_little(out, 1U, 2); // An icon, not a cursor.
  put_little(out, static_cast<std::uint32_t>(pictures.size()), 2);
  std::size_t offset = kHeaderBytes + (kEntryBytes * pictures.size());
  for (std::size_t i = 0U; i < pictures.size(); ++i) {
    // A side of 256 is written as 0, the byte's wrap.
    const auto side =
        static_cast<std::uint8_t>(static_cast<unsigned>(kWindowsSides[i]));
    out.insert(out.end(), {side, side, std::uint8_t{0U}, std::uint8_t{0U}});
    put_little(out, 1U, 2);  // Planes.
    put_little(out, 32U, 2); // Bits a pixel.
    put_little(out, static_cast<std::uint32_t>(pictures[i].size()), 4);
    put_little(out, static_cast<std::uint32_t>(offset), 4);
    offset += pictures[i].size();
  }
  for (const Bytes &picture : pictures) {
    out.insert(out.end(), picture.begin(), picture.end());
  }
  return out;
}

std::vector<std::uint8_t> app_icon_icns() {
  constexpr std::uint32_t kHeaderBytes = 8U;
  Bytes entries;
  for (const IcnsPicture &picture : kApplePictures) {
    const Bytes png = app_icon_png(picture.side, kAppleMargin);
    if (png.empty()) {
      return {};
    }
    entries.insert(entries.end(), picture.type, picture.type + 4);
    put_big(entries, kHeaderBytes + static_cast<std::uint32_t>(png.size()));
    entries.insert(entries.end(), png.begin(), png.end());
  }
  Bytes out = {'i', 'c', 'n', 's'};
  put_big(out, kHeaderBytes + static_cast<std::uint32_t>(entries.size()));
  out.insert(out.end(), entries.begin(), entries.end());
  return out;
}

} // namespace engine::tools
