// Verifies the Post Profile asset and the view finishing settings it maps
// to:
//
// - the document round-trips byte for byte, absent members keep their
//   defaults, each tonemap name reads as its operator, and every malformed
//   or out-of-range member, an unknown name and any version but the
//   current one refuse the whole document and change nothing;
// - a save through the VFS carries the members this build does not read,
//   and an invalid profile is not saved;
// - a grading LUT is a strip only when its width is its height squared,
//   within the cell bounds, and a view's settings are brought into range;
// - the depth of field round-trips, is absent from the document while it
//   is the default, refuses a value out of its ranges, and its circle of
//   confusion is the thin-lens formula's;
// - the motion blur likewise round-trips, is absent while it is the
//   default, refuses a value out of its ranges and clamps into them.

#include "../test_harness.h"

#include "engine/core/json.h"
#include "engine/core/vfs.h"
#include "engine/renderer/view_post.h"
#include "engine/runtime/post_profile.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>

namespace {

namespace rt = engine::runtime;
namespace rd = engine::renderer;

engine::tests::TestContext g_tests;

rt::PostProfile every_member_set() noexcept {
  rt::PostProfile profile{};
  profile.tonemap = rd::TonemapOperator::Neutral;
  profile.exposure = 2.5F;
  profile.gradingLut = engine::core::AssetRef{
      engine::core::AssetGuid{0x0123456789abcdefULL, 0x1032547698badcfeULL},
      0U};
  profile.gradingStrength = 0.75F;
  profile.depthOfField.enabled = true;
  profile.depthOfField.focusDistance = 3.5F;
  profile.depthOfField.fStop = 2.8F;
  profile.depthOfField.focalLength = 85.0F;
  profile.motionBlur.enabled = true;
  profile.motionBlur.shutter = 0.25F;
  profile.motionBlur.maxBlur = 0.075F;
  return profile;
}

/// The document `profile` writes.
std::string written(const rt::PostProfile &profile) {
  engine::core::JsonWriter writer(engine::core::JsonLayout::Lines);
  writer.begin_object();
  const bool ok = rt::write_post_profile(writer, profile);
  writer.end_object();
  return (ok && writer.ok()) ? std::string(writer.result(), writer.result_size())
                             : std::string();
}

/// Reads `text` into `out`; false when the parse or the read refuses it.
bool read_text(const std::string &text, rt::PostProfile *out) {
  engine::core::JsonParser parser{};
  return parser.parse(text.data(), text.size()) &&
         (parser.root() != nullptr) &&
         rt::read_post_profile(parser, *parser.root(), out);
}

void check_round_trip() {
  const rt::PostProfile profile = every_member_set();
  const std::string first = written(profile);
  rt::PostProfile read{};
  g_tests.check(!first.empty() && read_text(first, &read) && (read == profile),
                "every member reads back as written");
  g_tests.check(written(read) == first,
                "reading and writing again gives the same bytes");
  rt::PostProfile defaults = every_member_set();
  g_tests.check(read_text("{\"version\": 1}", &defaults) &&
                    (defaults == rt::PostProfile{}),
                "absent members keep their defaults");
  g_tests.check(written(rt::PostProfile{}).find("gradingLut") ==
                    std::string::npos,
                "a profile with no LUT writes no LUT member");
  g_tests.check(written(rt::PostProfile{}).find("depthOfField") ==
                    std::string::npos,
                "a profile with the default depth of field writes none");
  g_tests.check(written(rt::PostProfile{}).find("motionBlur") ==
                    std::string::npos,
                "a profile with the default motion blur writes none");
  const char *names[] = {"reinhard", "aces", "uncharted2", "neutral"};
  for (std::uint32_t i = 0U; i < rd::kTonemapOperatorCount; ++i) {
    rt::PostProfile named{};
    const std::string text =
        std::string("{\"version\": 1, \"tonemap\": \"") + names[i] + "\"}";
    g_tests.check(read_text(text, &named) &&
                      (named.tonemap == static_cast<rd::TonemapOperator>(i)),
                  "each tonemap name reads as its operator");
  }
}

void check_refusals() {
  const char *refused[] = {
      "{}",
      "[]",
      "{\"version\": 2}",
      "{\"version\": 0}",
      "{\"version\": \"1\"}",
      "{\"version\": 1, \"tonemap\": \"filmic\"}",
      "{\"version\": 1, \"tonemap\": 3}",
      "{\"version\": 1, \"exposure\": 0}",
      "{\"version\": 1, \"exposure\": -1}",
      "{\"version\": 1, \"exposure\": 20000}",
      "{\"version\": 1, \"exposure\": \"bright\"}",
      "{\"version\": 1, \"gradingStrength\": 1.5}",
      "{\"version\": 1, \"gradingStrength\": -0.25}",
      "{\"version\": 1, \"gradingLut\": \"not an asset\"}",
      "{\"version\": 1, \"gradingLut\": 7}",
      "{\"version\": 1, \"depthOfField\": true}",
      "{\"version\": 1, \"depthOfField\": {\"enabled\": 1}}",
      "{\"version\": 1, \"depthOfField\": {\"focusDistance\": 0}}",
      "{\"version\": 1, \"depthOfField\": {\"fStop\": 0.5}}",
      "{\"version\": 1, \"depthOfField\": {\"focalLength\": 2000}}",
      "{\"version\": 1, \"motionBlur\": 0.5}",
      "{\"version\": 1, \"motionBlur\": {\"enabled\": \"yes\"}}",
      "{\"version\": 1, \"motionBlur\": {\"shutter\": 1.5}}",
      "{\"version\": 1, \"motionBlur\": {\"shutter\": -0.1}}",
      "{\"version\": 1, \"motionBlur\": {\"maxBlur\": 0.2}}",
  };
  for (const char *text : refused) {
    rt::PostProfile out = every_member_set();
    const bool read = read_text(text, &out);
    g_tests.check(!read && (out == every_member_set()),
                  "a malformed document is refused and changes nothing");
    if (read) {
      std::fprintf(stderr, "  accepted: %s\n", text);
    }
  }
  rt::PostProfile invalid{};
  invalid.exposure = std::numeric_limits<float>::quiet_NaN();
  g_tests.check(!rt::post_profile_is_valid(invalid) && written(invalid).empty(),
                "a NaN exposure is invalid and writes nothing");
}

void check_save_carries_unknown_members() {
  namespace fs = std::filesystem;
  std::error_code ec{};
  const fs::path dir = fs::current_path(ec) / "engine_post_profile_test";
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  {
    std::ofstream file(dir / "night.postprofile", std::ios::binary);
    file << "{\"version\": 1, \"exposure\": 0.5, \"vignette\": {\"r\": 1}}";
  }
  rt::PostProfile profile{};
  const bool mounted = engine::core::initialize_vfs() &&
                       engine::core::mount("fx", dir.string().c_str());
  g_tests.check(mounted &&
                    rt::load_post_profile("fx/night.postprofile", &profile) &&
                    (profile.exposure == 0.5F),
                "a document loads through the VFS");
  profile.tonemap = rd::TonemapOperator::Neutral;
  g_tests.check(rt::save_post_profile("fx/night.postprofile", profile),
                "a valid profile saves");
  std::ifstream saved(dir / "night.postprofile", std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(saved)),
                         std::istreambuf_iterator<char>());
  rt::PostProfile reread{};
  g_tests.check((text.find("vignette") != std::string::npos) &&
                    read_text(text, &reread) && (reread == profile),
                "a save keeps what it changed and carries what it cannot read");
  rt::PostProfile invalid{};
  invalid.gradingStrength = 2.0F;
  g_tests.check(!rt::save_post_profile("fx/night.postprofile", invalid),
                "an invalid profile is not saved");
  std::ifstream kept(dir / "night.postprofile", std::ios::binary);
  const std::string after((std::istreambuf_iterator<char>(kept)),
                          std::istreambuf_iterator<char>());
  g_tests.check(after == text, "a refused save leaves the previous file");
  g_tests.check(!rt::load_post_profile("fx/missing.postprofile", &profile),
                "a missing document does not load");
  engine::core::shutdown_vfs();
  fs::remove_all(dir, ec);
}

void check_lut_shape() {
  g_tests.check(rd::grading_lut_cells(256, 16) == 16U,
                "a 256 x 16 strip has 16 cells");
  g_tests.check(rd::grading_lut_cells(1024, 32) == 32U,
                "a 1024 x 32 strip has 32 cells");
  g_tests.check(rd::grading_lut_cells(4096, 64) == 64U,
                "a 4096 x 64 strip, the largest, has 64 cells");
  g_tests.check(rd::grading_lut_cells(4, 2) == 2U,
                "a 4 x 2 strip, the smallest, has 2 cells");
  g_tests.check((rd::grading_lut_cells(1, 1) == 0U) &&
                    (rd::grading_lut_cells(255, 16) == 0U) &&
                    (rd::grading_lut_cells(256, 15) == 0U) &&
                    (rd::grading_lut_cells(16, 256) == 0U) &&
                    (rd::grading_lut_cells(16641, 129) == 0U) &&
                    (rd::grading_lut_cells(0, 0) == 0U) &&
                    (rd::grading_lut_cells(-4, -2) == 0U),
                "any other shape is no strip");
}

void check_circle_of_confusion() {
  rd::DepthOfField lens{};
  lens.focusDistance = 4.0F;
  lens.fStop = 1.8F;
  lens.focalLength = 85.0F;
  const rd::CircleOfConfusion coc = rd::circle_of_confusion(lens, 720);
  // Aperture 85 / 1.8 mm, times 85 mm, over (4000 - 85) mm, on a 24 mm
  // sensor 720 pixels high, halved to a radius: 15.38 pixels.
  const double expected = (85.0 / 1.8) * 85.0 / (4000.0 - 85.0) / 24.0 *
                          720.0 * 0.5;
  g_tests.check((std::fabs(coc.scale - expected) < 1.0e-3) &&
                    (coc.focusDistance == 4.0F),
                "the circle's scale is the thin-lens formula's");
  lens.focusDistance = 0.08F;
  lens.focalLength = 100.0F;
  g_tests.check(rd::circle_of_confusion(lens, 720).scale == 0.0F,
                "a lens focused inside its focal length blurs nothing");
  g_tests.check(rd::circle_of_confusion(rd::DepthOfField{}, 0).scale == 0.0F,
                "an image no pixels high blurs nothing");
  rd::DepthOfField wild{};
  wild.focusDistance = std::numeric_limits<float>::quiet_NaN();
  wild.fStop = 0.1F;
  wild.focalLength = 5000.0F;
  const rd::DepthOfField clamped = rd::clamp_depth_of_field(wild);
  g_tests.check((clamped.focusDistance == rd::DepthOfField{}.focusDistance) &&
                    (clamped.fStop == 0.7F) &&
                    (clamped.focalLength == 1000.0F) &&
                    rd::depth_of_field_is_valid(clamped) &&
                    !rd::depth_of_field_is_valid(wild),
                "the depth of field clamps into its ranges");
}

void check_motion_blur_clamp() {
  rd::MotionBlur wild{};
  wild.shutter = std::numeric_limits<float>::quiet_NaN();
  wild.maxBlur = 0.5F;
  const rd::MotionBlur clamped = rd::clamp_motion_blur(wild);
  g_tests.check((clamped.shutter == rd::MotionBlur{}.shutter) &&
                    (clamped.maxBlur == 0.1F) &&
                    rd::motion_blur_is_valid(clamped) &&
                    !rd::motion_blur_is_valid(wild),
                "the motion blur clamps into its ranges");
  rd::ViewPostSettings in{};
  in.motionBlur.shutter = 3.0F;
  g_tests.check(rd::normalize_view_post_settings(in).motionBlur.shutter ==
                    1.0F,
                "a view's motion blur is brought into range");
}

void check_normalize() {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  rd::ViewPostSettings in{};
  in.tonemap = static_cast<rd::TonemapOperator>(9);
  in.exposure = 0.0F;
  in.gradingStrength = 2.0F;
  rd::ViewPostSettings out = rd::normalize_view_post_settings(in);
  g_tests.check((out.tonemap == rd::TonemapOperator::Aces) &&
                    (out.exposure == 1.0F) && (out.gradingStrength == 1.0F),
                "an unknown operator, a zero exposure and a strength over "
                "1 come into range");
  in.tonemap = rd::TonemapOperator::Neutral;
  in.exposure = inf;
  in.gradingStrength = nan;
  out = rd::normalize_view_post_settings(in);
  g_tests.check((out.tonemap == rd::TonemapOperator::Neutral) &&
                    (out.exposure == 1.0F) && (out.gradingStrength == 0.0F),
                "an infinite exposure is 1 and a NaN strength grades nothing");
  in.exposure = 0.25F;
  in.gradingStrength = -1.0F;
  out = rd::normalize_view_post_settings(in);
  g_tests.check((out.exposure == 0.25F) && (out.gradingStrength == 0.0F),
                "a valid exposure is kept and a negative strength is 0");
}

} // namespace

int main() {
  check_round_trip();
  check_refusals();
  check_save_carries_unknown_members();
  check_lut_shape();
  check_normalize();
  check_circle_of_confusion();
  check_motion_blur_clamp();
  return g_tests.finish("post_profile_test");
}
