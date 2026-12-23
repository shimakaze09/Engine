// Holds a whole 1x1 picture in each of the nine formats stb_image can decode,
// so that the renderer's loader and the packer's thumbnails are held to the
// same list: the four formats a texture may have, and no other.

#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace engine::tests {

/// One encoded picture, and whether the engine reads its format.
struct ImagePayload final {
  const char *format = "";
  bool engineReadsIt = false;
  std::vector<unsigned char> bytes{};
};

/// Appends text as bytes.
inline void append_text(std::vector<unsigned char> &out,
                        std::string_view text) {
  for (const char letter : text) {
    out.push_back(static_cast<unsigned char>(letter));
  }
}

/// Appends bytes.
inline void append_bytes(std::vector<unsigned char> &out,
                         std::vector<unsigned char> bytes) {
  out.insert(out.end(), bytes.begin(), bytes.end());
}

/// Appends `count` times the same byte.
inline void append_run(std::vector<unsigned char> &out, std::size_t count,
                       unsigned char byte) {
  out.insert(out.end(), count, byte);
}

/// 8-bit greyscale, value 128.
inline std::vector<unsigned char> png_payload() {
  return {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
          0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01,
          0x00, 0x00, 0x00, 0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x3A,
          0x7E, 0x9B, 0x55, 0x00, 0x00, 0x00, 0x0A, 0x49, 0x44, 0x41,
          0x54, 0x78, 0x9C, 0x63, 0x68, 0x00, 0x00, 0x00, 0x82, 0x00,
          0x81, 0x77, 0xCD, 0x72, 0xB6, 0x00, 0x00, 0x00, 0x00, 0x49,
          0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
}

/// Baseline greyscale, one block whose coefficients are all zero. Each of the
/// two Huffman tables holds one code, a single 0 bit: "no difference" for the
/// block's mean, "end of block" for the rest.
inline std::vector<unsigned char> jpeg_payload() {
  std::vector<unsigned char> out{0xFF, 0xD8};
  append_bytes(out, {0xFF, 0xDB, 0x00, 0x43, 0x00});
  append_run(out, 64U, 1U);
  append_bytes(out, {0xFF, 0xC0, 0x00, 0x0B, 0x08, 0x00, 0x01, 0x00, 0x01, 0x01,
                     0x01, 0x11, 0x00});
  constexpr unsigned char kTableClassAndIds[] = {0x00, 0x10};
  for (const unsigned char table : kTableClassAndIds) {
    append_bytes(out, {0xFF, 0xC4, 0x00, 0x14, table, 0x01});
    append_run(out, 15U, 0U);
    append_bytes(out, {0x00});
  }
  append_bytes(out, {0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00,
                     0x3F, 0xFF, 0xD9});
  return out;
}

/// Uncompressed 24-bit.
inline std::vector<unsigned char> tga_payload() {
  std::vector<unsigned char> out{0U, 0U, 2U};
  append_run(out, 9U, 0U);
  append_bytes(out, {1U, 0U, 1U, 0U, 24U, 0U, 10U, 20U, 30U});
  return out;
}

/// Radiance RGBE; a row this short is not run-length encoded.
inline std::vector<unsigned char> hdr_payload() {
  std::vector<unsigned char> out{};
  append_text(out, "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n");
  append_bytes(out, {128U, 128U, 128U, 129U});
  return out;
}

/// Two colours, one pixel of the first.
inline std::vector<unsigned char> gif_payload() {
  std::vector<unsigned char> out{};
  append_text(out, "GIF89a");
  append_bytes(out, {0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00,
                     0xFF, 0xFF, 0xFF, 0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
                     0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B});
  return out;
}

/// Uncompressed 24-bit, its one row padded to four bytes.
inline std::vector<unsigned char> bmp_payload() {
  std::vector<unsigned char> out{};
  append_text(out, "BM");
  append_bytes(out, {58U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 54U, 0U, 0U, 0U});
  append_bytes(out, {40U, 0U, 0U, 0U, 1U, 0U, 0U, 0U, 1U, 0U, 0U, 0U});
  append_bytes(out, {1U, 0U, 24U, 0U});
  append_run(out, 24U, 0U);
  append_bytes(out, {10U, 20U, 30U, 0U});
  return out;
}

/// Three planes of 8 bits, uncompressed, with no resources and no layers.
inline std::vector<unsigned char> psd_payload() {
  std::vector<unsigned char> out{};
  append_text(out, "8BPS");
  append_bytes(out, {0U, 1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 3U});
  append_bytes(out, {0U, 0U, 0U, 1U, 0U, 0U, 0U, 1U, 0U, 8U, 0U, 3U});
  append_run(out, 14U, 0U);
  append_bytes(out, {10U, 20U, 30U});
  return out;
}

/// Softimage PIC: one uncompressed packet of red, green and blue.
inline std::vector<unsigned char> pic_payload() {
  std::vector<unsigned char> out{0x53, 0x80, 0xF6, 0x34};
  append_run(out, 84U, 0U);
  append_text(out, "PICT");
  append_bytes(out, {0U, 1U, 0U, 1U});
  append_run(out, 8U, 0U);
  append_bytes(out, {0U, 8U, 0U, 0xE0U, 10U, 20U, 30U});
  return out;
}

/// Binary PPM.
inline std::vector<unsigned char> pnm_payload() {
  std::vector<unsigned char> out{};
  append_text(out, "P6\n1 1\n255\n");
  append_bytes(out, {10U, 20U, 30U});
  return out;
}

/// Every format stb_image can decode.
inline std::vector<ImagePayload> image_payloads() {
  return {{"PNG", true, png_payload()},  {"JPEG", true, jpeg_payload()},
          {"TGA", true, tga_payload()},  {"HDR", true, hdr_payload()},
          {"GIF", false, gif_payload()}, {"BMP", false, bmp_payload()},
          {"PSD", false, psd_payload()}, {"PIC", false, pic_payload()},
          {"PNM", false, pnm_payload()}};
}

} // namespace engine::tests
