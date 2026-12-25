// A material of one colour in the test's project, for the gpu-labelled suites
// whose things take their colour from a material file alone, as a Mesh
// Scatter's and a decal's do.

#pragma once

#include "engine/math/vec3.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace engine::tests {

/// A material file and its `.meta`, in the project for as long as this object
/// lives. To be made after enter_asset_root and before the engine starts,
/// which takes in the project's files once. Suites run beside each other in
/// one project, so each needs a path and an identity of its own.
class PlainMaterial final {
public:
  PlainMaterial(const char *path, const char *guid, const math::Vec3 &albedo)
      : m_path(path) {
    std::error_code ec{};
    std::filesystem::create_directories("assets/materials", ec);
    std::ofstream meta(m_path + ".meta", std::ios::binary | std::ios::trunc);
    meta << "{\"schemaVersion\": 1, \"guid\": \"" << guid << "\"}\n";
    meta.close();
    std::ofstream material(m_path, std::ios::binary | std::ios::trunc);
    material << "{\"version\":4,\"albedo\":[" << albedo.x << ',' << albedo.y
             << ',' << albedo.z << "],\"roughness\":0.9}";
    material.close();
    m_written = !ec && !meta.fail() && !material.fail();
  }
  ~PlainMaterial() {
    std::error_code ec{};
    std::filesystem::remove(m_path, ec);
    std::filesystem::remove(m_path + ".meta", ec);
  }
  PlainMaterial(const PlainMaterial &) = delete;
  PlainMaterial &operator=(const PlainMaterial &) = delete;

  /// Whether both files could be written.
  bool written() const noexcept { return m_written; }

private:
  std::string m_path;
  bool m_written = false;
};

} // namespace engine::tests
