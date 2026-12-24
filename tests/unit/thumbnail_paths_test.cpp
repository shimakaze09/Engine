// Verifies packer thumbnail path construction and publication (audit
// #212): an overlong destination is refused instead of silently
// redirected into the working directory, truncated path assembly is
// rejected before any write, the PNG/checksum pair publishes atomically
// as a unit with an unwritable destination failing cleanly, and a
// successful publication is skip-gated on the second cook, for as long as the
// mesh is the one it shows and the picture is there. Also that a picture of a
// texture is made for the formats a texture may have, and no other.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include <stb_image.h>

#include "image_payloads.h"
#include "packer_shared.h"

/// Test double for the packer driver's directory helper (real definition
/// lives in main.cpp, which owns main()); faithful: false when the path
/// exists as a file.
bool ensure_directory_exists(const char *dirPath) {
  std::error_code ec{};
  std::filesystem::create_directories(std::filesystem::path(dirPath), ec);
  return !ec && std::filesystem::is_directory(dirPath, ec);
}

namespace {

constexpr const char *kWorkDir = "thumbnail_paths_work";

void remove_all(const char *path) noexcept {
  std::error_code ignored{};
  std::filesystem::remove_all(std::filesystem::path(path), ignored);
}

bool write_file(const char *path, const char *text) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t length = std::strlen(text);
  const bool ok = std::fwrite(text, 1U, length, file) == length;
  return (std::fclose(file) == 0) && ok;
}

/// One triangle, position+normal only (stride 6, non-indexed).
PrimitiveData make_triangle() {
  PrimitiveData data{};
  data.hasUVs = false;
  data.hasSkin = false;
  const float vertices[18] = {
      -1.0F, -1.0F, 0.0F, 0.0F, 0.0F, 1.0F, // v0
      1.0F,  -1.0F, 0.0F, 0.0F, 0.0F, 1.0F, // v1
      0.0F,  1.0F,  0.0F, 0.0F, 0.0F, 1.0F, // v2
  };
  data.interleavedVertices.assign(vertices, vertices + 18);
  return data;
}

/// Regression for #571: the rasterizer keeps the surface nearest the +Z
/// viewer. A lit front face over a dark back face must render bright at
/// the centre; the old depth test kept the far, back-lit face.
int check_nearest_surface_wins() {
  remove_all(kWorkDir);
  std::error_code ec{};
  std::filesystem::create_directories(kWorkDir, ec);
  if (ec) {
    return 131;
  }
  const std::string outputPath = std::string(kWorkDir) + "/depth.mesh";
  PrimitiveData data{};
  data.hasUVs = false;
  data.hasSkin = false;
  const float vertices[36] = {
      // Back face at z = -1, normal away from the light (dark).
      -3.0F, -3.0F, -1.0F, 0.0F, 0.0F, -1.0F, //
      3.0F,  -3.0F, -1.0F, 0.0F, 0.0F, -1.0F, //
      0.0F,  3.0F,  -1.0F, 0.0F, 0.0F, -1.0F, //
      // Front face at z = +1, normal toward the viewer (bright).
      -3.0F, -3.0F, 1.0F,  0.0F, 0.0F, 1.0F,  //
      3.0F,  -3.0F, 1.0F,  0.0F, 0.0F, 1.0F,  //
      0.0F,  3.0F,  1.0F,  0.0F, 0.0F, 1.0F,  //
  };
  data.interleavedVertices.assign(vertices, vertices + 36);
  if (!generate_mesh_thumbnail(outputPath.c_str(), data, 3U)) {
    return 133;
  }
  char thumbPath[512] = {};
  if (!build_thumbnail_path(outputPath.c_str(), thumbPath,
                            sizeof(thumbPath))) {
    return 134;
  }
  int width = 0;
  int height = 0;
  int channels = 0;
  unsigned char *pixels =
      stbi_load(thumbPath, &width, &height, &channels, 4);
  if (pixels == nullptr) {
    return 135;
  }
  const int centre = ((height / 2) * width + (width / 2)) * 4;
  const unsigned char shade = pixels[centre];
  stbi_image_free(pixels);
  remove_all(kWorkDir);
  // Front face: ambient 0.15 + 0.85 * 0.73 = 0.77 of 255; back face:
  // ambient alone, 38.
  if (shade < 150U) {
    std::printf("centre shade %u: the far face was kept\n",
                static_cast<unsigned>(shade));
    return 136;
  }
  return 0;
}

/// Overlong destinations are refused with a cleared buffer — never
/// redirected into the working directory where assets could collide.
int check_overlong_destination_refused() {
  const std::string longDir(600U, 'd');
  const std::string outputPath = longDir + "/asset.mesh";

  char thumbPath[512] = {};
  std::memset(thumbPath, 'x', sizeof(thumbPath) - 1U);
  if (build_thumbnail_path(outputPath.c_str(), thumbPath, sizeof(thumbPath))) {
    return 101;
  }
  if (thumbPath[0] != '\0') {
    return 102; // failure must clear the buffer
  }

  // The historical fallback wrote ./.thumbnails/<name>.png — a refused
  // build must leave the working directory untouched.
  remove_all(".thumbnails");
  const PrimitiveData triangle = make_triangle();
  if (generate_mesh_thumbnail(outputPath.c_str(), triangle, 0U)) {
    return 103;
  }
  std::error_code ec{};
  if (std::filesystem::exists(".thumbnails/asset.mesh.png", ec)) {
    return 104; // the cwd redirect is the audit's failure scenario
  }
  return 0;
}

/// A destination that fits the directory but truncates the final path is
/// rejected before any write, as is a truncating checksum path.
int check_truncated_paths_rejected() {
  char tinyThumb[24] = {};
  if (build_thumbnail_path("some_dir/asset_with_a_long_name.mesh", tinyThumb,
                           sizeof(tinyThumb))) {
    return 111;
  }
  if (tinyThumb[0] != '\0') {
    return 112;
  }

  char tinyChecksum[8] = {};
  if (build_thumbnail_checksum_path(".thumbnails/asset.mesh.png", tinyChecksum,
                                    sizeof(tinyChecksum))) {
    return 113;
  }
  if (tinyChecksum[0] != '\0') {
    return 114;
  }
  return 0;
}

/// A valid cook publishes the PNG/checksum pair, and the second cook
/// skips through the checksum gate; both paths land beside the asset.
int check_publication_and_skip_gate() {
  remove_all(kWorkDir);
  std::error_code ec{};
  std::filesystem::create_directories(kWorkDir, ec);
  if (ec) {
    return 121;
  }

  const std::string outputPath = std::string(kWorkDir) + "/asset.mesh";
  const PrimitiveData triangle = make_triangle();
  if (!generate_mesh_thumbnail(outputPath.c_str(), triangle, 7U)) {
    return 123;
  }

  char thumbPath[512] = {};
  char checksumPath[512] = {};
  if (!build_thumbnail_path(outputPath.c_str(), thumbPath,
                            sizeof(thumbPath)) ||
      !build_thumbnail_checksum_path(thumbPath, checksumPath,
                                     sizeof(checksumPath))) {
    return 124;
  }
  if (!std::filesystem::exists(thumbPath, ec) ||
      !std::filesystem::exists(checksumPath, ec)) {
    return 125; // the pair publishes as a unit
  }
  const std::uintmax_t pngSize = std::filesystem::file_size(thumbPath, ec);
  if (ec || (pngSize == 0U)) {
    return 126;
  }

  // A second cook of the same mesh by the same settings must skip via the
  // gate and leave the published pair in place.
  if (!write_file(thumbPath, "as it was") ||
      !generate_mesh_thumbnail(outputPath.c_str(), triangle, 7U)) {
    return 127;
  }
  if (std::filesystem::file_size(thumbPath, ec) != std::strlen("as it was")) {
    return 128;
  }

  // Another mesh is drawn, whichever of its source's files made it one.
  PrimitiveData taller = triangle;
  taller.interleavedVertices[13U] = 3.0F;
  if (!generate_mesh_thumbnail(outputPath.c_str(), taller, 7U) ||
      (std::filesystem::file_size(thumbPath, ec) == std::strlen("as it was"))) {
    return 129;
  }
  // So is one by other settings or another revision of the cook.
  if (!write_file(thumbPath, "as it was") ||
      !generate_mesh_thumbnail(outputPath.c_str(), taller, 8U) ||
      (std::filesystem::file_size(thumbPath, ec) == std::strlen("as it was"))) {
    return 130;
  }
  // And one whose picture was deleted, though its checksum was not.
  if (!std::filesystem::remove(thumbPath, ec) ||
      !generate_mesh_thumbnail(outputPath.c_str(), taller, 8U) ||
      !std::filesystem::exists(thumbPath, ec)) {
    return 137;
  }

  remove_all(kWorkDir);
  return 0;
}

/// An unwritable destination (the .thumbnails slot occupied by a file)
/// fails the publication cleanly: no torn PNG, no checksum.
int check_unwritable_destination_fails_cleanly() {
  remove_all(kWorkDir);
  std::error_code ec{};
  std::filesystem::create_directories(kWorkDir, ec);
  if (ec) {
    return 131;
  }

  const std::string blocker = std::string(kWorkDir) + "/.thumbnails";
  if (!write_file(blocker.c_str(), "not-a-directory")) {
    return 132;
  }

  const std::string outputPath = std::string(kWorkDir) + "/asset.mesh";
  const PrimitiveData triangle = make_triangle();
  if (generate_mesh_thumbnail(outputPath.c_str(), triangle, 7U)) {
    return 134; // publication into a blocked destination must fail
  }
  if (!std::filesystem::is_regular_file(blocker, ec)) {
    return 135; // the blocking file itself is untouched
  }

  remove_all(kWorkDir);
  return 0;
}

/// Every source is named .png: the packer shrinks what the engine's loader
/// reads, and refuses a picture in another format that stb_image could decode.
int check_only_texture_formats_are_shrunk() {
  remove_all(kWorkDir);
  std::error_code ec{};
  std::filesystem::create_directories(kWorkDir, ec);
  if (ec) {
    return 141;
  }
  const std::string picturePath = std::string(kWorkDir) + "/picture.png";
  int result = 0;
  for (const engine::tests::ImagePayload &picture :
       engine::tests::image_payloads()) {
    {
      std::ofstream file(picturePath, std::ios::binary | std::ios::trunc);
      file.write(reinterpret_cast<const char *>(picture.bytes.data()),
                 static_cast<std::streamsize>(picture.bytes.size()));
      if (!file.good()) {
        result = 142;
        break;
      }
    }
    const bool wasRead =
        generate_texture_thumbnail(picturePath.c_str(), picturePath.c_str());
    if (wasRead != picture.engineReadsIt) {
      std::printf("a %s picture named .png was %s\n", picture.format,
                  wasRead ? "read" : "refused");
      result = 143;
    }
  }
  remove_all(kWorkDir);
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  int result = check_overlong_destination_refused();
  if (result != 0) {
    return result;
  }
  result = check_truncated_paths_rejected();
  if (result != 0) {
    return result;
  }
  result = check_publication_and_skip_gate();
  if (result != 0) {
    return result;
  }
  result = check_nearest_surface_wins();
  if (result != 0) {
    return result;
  }
  result = check_only_texture_formats_are_shrunk();
  if (result != 0) {
    return result;
  }
  return check_unwritable_destination_fails_cleanly();
}
