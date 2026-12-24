// A small Radiance picture for the suites whose scene names an environment
// map: the bytes of one, and a file of it in the asset directory with the
// sidecar that gives it its identity, gone again with the object that wrote
// it. The mount walk at bootstrap is what catalogues a project's assets, so
// a suite writes its picture before the engine starts.

#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#include "engine/math/vec3.h"

namespace engine::tests {

/// The four bytes that hold `radiance` in a Radiance picture: the mantissas
/// of red, green and blue, and the exponent they share.
inline std::string radiance_pixel(const math::Vec3 &radiance) {
  const float largest = std::max({radiance.x, radiance.y, radiance.z});
  if (!(largest > 0.0F)) {
    return std::string(4U, '\0');
  }
  int exponent = 0;
  const float scale = std::frexp(largest, &exponent) * 256.0F / largest;
  const auto byte = [](float value) {
    return static_cast<char>(
        static_cast<unsigned char>(std::clamp(value, 0.0F, 255.0F)));
  };
  return {byte(radiance.x * scale), byte(radiance.y * scale),
          byte(radiance.z * scale),
          static_cast<char>(static_cast<unsigned char>(exponent + 128))};
}

/// For radiance_picture: the same grey in every pixel.
inline auto even_radiance(float level) {
  return [level](int, int) { return math::Vec3(level, level, level); };
}

/// A Radiance picture, not run-length encoded, of `height` rows of `width`
/// pixels, the pixel in column x of row y, counted from the top, holding the
/// linear radiance `radiance(x, y)`. As an environment its top row is
/// straight up and its bottom row straight down.
template <typename Radiance>
std::string radiance_picture(int width, int height, Radiance &&radiance) {
  std::string bytes = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y ";
  bytes += std::to_string(height) + " +X " + std::to_string(width) + "\n";
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      bytes += radiance_pixel(radiance(x, y));
    }
  }
  return bytes;
}

/// An environment map's file and its sidecar, removed when the object goes.
class EnvironmentPicture final {
public:
  /// `path` is the picture's, under the asset root ("assets/sky.hdr"), and
  /// `guid` the identity its sidecar gives it; an empty one writes none.
  EnvironmentPicture(std::string path, std::string guid)
      : m_path(std::move(path)), m_guid(std::move(guid)) {}

  EnvironmentPicture(const EnvironmentPicture &) = delete;
  EnvironmentPicture &operator=(const EnvironmentPicture &) = delete;

  ~EnvironmentPicture() {
    std::error_code ec{};
    std::filesystem::remove(m_path, ec);
    std::filesystem::remove(sidecar(), ec);
  }

  /// Writes the picture radiance_picture makes of the arguments, and its
  /// sidecar. False when either could not be written whole.
  template <typename Radiance>
  bool write(int width, int height, Radiance &&radiance) const {
    return write_bytes(m_path, radiance_picture(width, height, radiance)) &&
           (m_guid.empty() ||
            write_bytes(sidecar(), "{\"schemaVersion\": 1, \"guid\": \"" +
                                       m_guid + "\"}\n"));
  }

private:
  std::string sidecar() const { return m_path + ".meta"; }

  static bool write_bytes(const std::string &path, const std::string &bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    return !file.fail();
  }

  std::string m_path;
  std::string m_guid;
};

} // namespace engine::tests
