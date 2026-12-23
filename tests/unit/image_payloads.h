// Holds a whole 1x1 picture in each of the nine formats stb_image can decode,
// so that the renderer's loader and the packer's thumbnails are held to the
// same list: the four formats a texture may have, and no other. The files are
// put together at compile time, where a byte past the storage is an error.

#pragma once

#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string_view>

namespace engine::tests {

/// The bytes of one small file.
class PictureBytes final {
public:
  /// Appends text as bytes.
  constexpr void append_text(std::string_view text) {
    for (const char letter : text) {
      append(static_cast<unsigned char>(letter));
    }
  }

  constexpr void append_bytes(std::initializer_list<unsigned char> bytes) {
    for (const unsigned char byte : bytes) {
      append(byte);
    }
  }

  /// Appends `count` times the same byte.
  constexpr void append_run(std::size_t count, unsigned char byte) {
    for (std::size_t i = 0U; i < count; ++i) {
      append(byte);
    }
  }

  constexpr const unsigned char *data() const noexcept {
    return m_bytes.data();
  }
  constexpr std::size_t size() const noexcept { return m_size; }

private:
  constexpr void append(unsigned char byte) {
    m_bytes[m_size] = byte;
    ++m_size;
  }

  std::array<unsigned char, 160U> m_bytes{};
  std::size_t m_size = 0U;
};

/// One encoded picture, and whether the engine reads its format.
struct ImagePayload final {
  const char *format = "";
  bool engineReadsIt = false;
  PictureBytes bytes{};
};

/// 8-bit greyscale, value 128.
constexpr PictureBytes png_payload() {
  PictureBytes out{};
  out.append_bytes({0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
                    0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01,
                    0x00, 0x00, 0x00, 0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x3A,
                    0x7E, 0x9B, 0x55, 0x00, 0x00, 0x00, 0x0A, 0x49, 0x44, 0x41,
                    0x54, 0x78, 0x9C, 0x63, 0x68, 0x00, 0x00, 0x00, 0x82, 0x00,
                    0x81, 0x77, 0xCD, 0x72, 0xB6, 0x00, 0x00, 0x00, 0x00, 0x49,
                    0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82});
  return out;
}

/// Baseline greyscale, one block whose coefficients are all zero. Each of the
/// two Huffman tables holds one code, a single 0 bit: "no difference" for the
/// block's mean, "end of block" for the rest.
constexpr PictureBytes jpeg_payload() {
  PictureBytes out{};
  out.append_bytes({0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43, 0x00});
  out.append_run(64U, 1U);
  out.append_bytes({0xFF, 0xC0, 0x00, 0x0B, 0x08, 0x00, 0x01, 0x00, 0x01, 0x01,
                    0x01, 0x11, 0x00});
  constexpr unsigned char kTableClassAndIds[] = {0x00, 0x10};
  for (const unsigned char table : kTableClassAndIds) {
    out.append_bytes({0xFF, 0xC4, 0x00, 0x14, table, 0x01});
    out.append_run(15U, 0U);
    out.append_bytes({0x00});
  }
  out.append_bytes({0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00,
                    0x3F, 0xFF, 0xD9});
  return out;
}

/// Uncompressed 24-bit.
constexpr PictureBytes tga_payload() {
  PictureBytes out{};
  out.append_bytes({0U, 0U, 2U});
  out.append_run(9U, 0U);
  out.append_bytes({1U, 0U, 1U, 0U, 24U, 0U, 10U, 20U, 30U});
  return out;
}

/// Radiance RGBE; a row this short is not run-length encoded.
constexpr PictureBytes hdr_payload() {
  PictureBytes out{};
  out.append_text("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n");
  out.append_bytes({128U, 128U, 128U, 129U});
  return out;
}

/// Two colours, one pixel of the first.
constexpr PictureBytes gif_payload() {
  PictureBytes out{};
  out.append_text("GIF89a");
  out.append_bytes({0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00,
                    0xFF, 0xFF, 0xFF, 0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
                    0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B});
  return out;
}

/// Uncompressed 24-bit, its one row padded to four bytes.
constexpr PictureBytes bmp_payload() {
  PictureBytes out{};
  out.append_text("BM");
  out.append_bytes({58U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 54U, 0U, 0U, 0U});
  out.append_bytes({40U, 0U, 0U, 0U, 1U, 0U, 0U, 0U, 1U, 0U, 0U, 0U});
  out.append_bytes({1U, 0U, 24U, 0U});
  out.append_run(24U, 0U);
  out.append_bytes({10U, 20U, 30U, 0U});
  return out;
}

/// Three planes of 8 bits, uncompressed, with no resources and no layers.
constexpr PictureBytes psd_payload() {
  PictureBytes out{};
  out.append_text("8BPS");
  out.append_bytes({0U, 1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 3U});
  out.append_bytes({0U, 0U, 0U, 1U, 0U, 0U, 0U, 1U, 0U, 8U, 0U, 3U});
  out.append_run(14U, 0U);
  out.append_bytes({10U, 20U, 30U});
  return out;
}

/// Softimage PIC: one uncompressed packet of red, green and blue.
constexpr PictureBytes pic_payload() {
  PictureBytes out{};
  out.append_bytes({0x53, 0x80, 0xF6, 0x34});
  out.append_run(84U, 0U);
  out.append_text("PICT");
  out.append_bytes({0U, 1U, 0U, 1U});
  out.append_run(8U, 0U);
  out.append_bytes({0U, 8U, 0U, 0xE0U, 10U, 20U, 30U});
  return out;
}

/// Binary PPM.
constexpr PictureBytes pnm_payload() {
  PictureBytes out{};
  out.append_text("P6\n1 1\n255\n");
  out.append_bytes({10U, 20U, 30U});
  return out;
}

inline constexpr ImagePayload kImagePayloads[] = {
    {"PNG", true, png_payload()},  {"JPEG", true, jpeg_payload()},
    {"TGA", true, tga_payload()},  {"HDR", true, hdr_payload()},
    {"GIF", false, gif_payload()}, {"BMP", false, bmp_payload()},
    {"PSD", false, psd_payload()}, {"PIC", false, pic_payload()},
    {"PNM", false, pnm_payload()}};

/// Every format stb_image can decode.
constexpr std::span<const ImagePayload> image_payloads() noexcept {
  return kImagePayloads;
}

} // namespace engine::tests
