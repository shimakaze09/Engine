// An asset file of a test's own in the project it runs in, for what a scene
// names by path or identity and no shipped content offers: a material of one
// plain colour, or a particle system whose dots stand still.

#pragma once

#include "engine/math/vec3.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

namespace engine::tests {

/// An asset file and its `.meta`, in the project for as long as this object
/// lives. To be made after enter_asset_root and before the engine starts,
/// which takes in the project's files once. Suites run beside each other in
/// one project, so each needs a path and an identity of its own.
class ProjectAsset final {
public:
  /// Writes `text` to `path`, in a folder the sample project has.
  ProjectAsset(const char *path, const char *guid, const std::string &text)
      : m_path(path) {
    std::ofstream meta(m_path + ".meta", std::ios::binary | std::ios::trunc);
    meta << "{\"schemaVersion\": 1, \"guid\": \"" << guid << "\"}\n";
    meta.close();
    std::ofstream file(m_path, std::ios::binary | std::ios::trunc);
    file << text;
    file.close();
    m_written = !meta.fail() && !file.fail();
  }
  ~ProjectAsset() {
    std::error_code ec{};
    std::filesystem::remove(m_path, ec);
    std::filesystem::remove(m_path + ".meta", ec);
  }
  ProjectAsset(const ProjectAsset &) = delete;
  ProjectAsset &operator=(const ProjectAsset &) = delete;

  /// Whether both files could be written.
  bool written() const noexcept { return m_written; }

private:
  std::string m_path;
  bool m_written = false;
};

/// A material of one colour, for things that take theirs from a material file
/// alone, as a Mesh Scatter and a decal do.
inline std::string plain_material_text(const math::Vec3 &albedo) {
  std::ostringstream text;
  text << "{\"version\":4,\"albedo\":[" << albedo.x << ',' << albedo.y << ','
       << albedo.z << "],\"roughness\":0.9}";
  return text.str();
}

/// How many dots a still particle system lets go, and what they look like.
struct StillDots final {
  int atOnce = 0;      // when it starts
  int perSecond = 0;   // from then on
  float spread = 0.0F; // how far from the emitter, in metres
  float size = 0.1F;   // how wide each is, in metres
  math::Vec3 color = math::Vec3(1.0F, 1.0F, 1.0F);
};

/// A particle system whose dots never move, change or end within a test.
inline std::string still_dots_text(const StillDots &dots) {
  std::ostringstream text;
  text << "{\"version\":1,\"duration\":3600,\"looping\":true,\"rate\":"
       << dots.perSecond << ",\"bursts\":[{\"time\":0,\"count\":" << dots.atOnce
       << "}],\"shape\":\"sphere\",\"radius\":" << dots.spread
       << ",\"lifetime\":[1000,1000],\"speed\":[0,0],\"size\":[" << dots.size
       << ',' << dots.size << "],\"colorOverLife\":[{\"t\":0,\"color\":["
       << dots.color.x << ',' << dots.color.y << ',' << dots.color.z
       << ",1]}]}";
  return text.str();
}

} // namespace engine::tests
