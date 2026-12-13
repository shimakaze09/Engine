// Implements the Post Profile asset declared in post_profile.h: its range
// check and its strict reader and fixed-order writer, loaded and saved
// through the shared JSON document plumbing.

#include "engine/runtime/post_profile.h"

#include "json_document.h"

#include "engine/content/asset_ref_json.h"
#include "engine/core/json.h"

#include <cstring>
#include <iterator>

namespace engine::runtime {

namespace {

/// Wire names of renderer::TonemapOperator, by value.
constexpr const char *kTonemapNames[] = {"reinhard", "aces", "uncharted2",
                                         "neutral"};
static_assert(std::size(kTonemapNames) == renderer::kTonemapOperatorCount,
              "every tonemap operator needs a wire name");

/// The tonemap named by the member "tonemap", when present: true and
/// `out` unchanged when absent, false for anything but a known name.
bool read_tonemap(const core::JsonParser &parser, const core::JsonValue &root,
                  renderer::TonemapOperator *out) noexcept {
  core::JsonValue value{};
  if (!parser.get_object_field(root, "tonemap", &value)) {
    return true;
  }
  char name[16] = {};
  if (!parser.copy_string_strict(value, name, sizeof(name))) {
    return false;
  }
  for (std::uint32_t i = 0U; i < renderer::kTonemapOperatorCount; ++i) {
    if (std::strcmp(name, kTonemapNames[i]) == 0) {
      *out = static_cast<renderer::TonemapOperator>(i);
      return true;
    }
  }
  return false;
}

/// The float member `key`, when present: true and `out` unchanged when
/// absent, false when it is not a number.
bool read_number(const core::JsonParser &parser, const core::JsonValue &root,
                 const char *key, float *out) noexcept {
  core::JsonValue value{};
  return !parser.get_object_field(root, key, &value) ||
         parser.as_float(value, out);
}

/// The bool member `key`, when present: true and `out` unchanged when
/// absent, false when it is not a bool.
bool read_flag(const core::JsonParser &parser, const core::JsonValue &object,
               const char *key, bool *out) noexcept {
  core::JsonValue value{};
  return !parser.get_object_field(object, key, &value) ||
         parser.as_bool(value, out);
}

/// The "depthOfField" object, when present: true and `out` unchanged when
/// absent, false when it is no object or a member is malformed. Ranges are
/// post_profile_is_valid's to check.
bool read_depth_of_field(const core::JsonParser &parser,
                         const core::JsonValue &root,
                         renderer::DepthOfField *out) noexcept {
  core::JsonValue dof{};
  if (!parser.get_object_field(root, "depthOfField", &dof)) {
    return true;
  }
  return (dof.type == core::JsonValue::Type::Object) &&
         read_flag(parser, dof, "enabled", &out->enabled) &&
         read_number(parser, dof, "focusDistance", &out->focusDistance) &&
         read_number(parser, dof, "fStop", &out->fStop) &&
         read_number(parser, dof, "focalLength", &out->focalLength);
}

/// Writes the depth of field as the "depthOfField" object, unless it is
/// the default one, which a profile without the member means.
void write_depth_of_field(core::JsonWriter &writer,
                          const renderer::DepthOfField &dof) noexcept {
  if (dof == renderer::DepthOfField{}) {
    return;
  }
  writer.write_key("depthOfField");
  writer.begin_object();
  writer.write_bool("enabled", dof.enabled);
  writer.write_float("focusDistance", dof.focusDistance);
  writer.write_float("fStop", dof.fStop);
  writer.write_float("focalLength", dof.focalLength);
  writer.end_object();
}

/// The "motionBlur" object, when present: as read_depth_of_field.
bool read_motion_blur(const core::JsonParser &parser,
                      const core::JsonValue &root,
                      renderer::MotionBlur *out) noexcept {
  core::JsonValue blur{};
  if (!parser.get_object_field(root, "motionBlur", &blur)) {
    return true;
  }
  return (blur.type == core::JsonValue::Type::Object) &&
         read_flag(parser, blur, "enabled", &out->enabled) &&
         read_number(parser, blur, "shutter", &out->shutter) &&
         read_number(parser, blur, "maxBlur", &out->maxBlur);
}

/// Writes the motion blur as the "motionBlur" object, unless it is the
/// default one, which a profile without the member means.
void write_motion_blur(core::JsonWriter &writer,
                       const renderer::MotionBlur &blur) noexcept {
  if (blur == renderer::MotionBlur{}) {
    return;
  }
  writer.write_key("motionBlur");
  writer.begin_object();
  writer.write_bool("enabled", blur.enabled);
  writer.write_float("shutter", blur.shutter);
  writer.write_float("maxBlur", blur.maxBlur);
  writer.end_object();
}

bool read_document(const core::JsonParser &parser, const core::JsonValue &root,
                   void *out) noexcept {
  return read_post_profile(parser, root, static_cast<PostProfile *>(out));
}

bool write_document(core::JsonWriter &writer, const void *document) noexcept {
  return write_post_profile(writer,
                            *static_cast<const PostProfile *>(document));
}

constexpr JsonDocumentCodec kPostProfileCodec{
    "post profile", "renderer", &read_document, &write_document};

} // namespace

bool post_profile_is_valid(const PostProfile &profile) noexcept {
  return (static_cast<std::uint32_t>(profile.tonemap) <
          renderer::kTonemapOperatorCount) &&
         (profile.exposure >= kMinPostExposure) &&
         (profile.exposure <= kMaxPostExposure) &&
         (profile.gradingStrength >= 0.0F) &&
         (profile.gradingStrength <= 1.0F) &&
         renderer::depth_of_field_is_valid(profile.depthOfField) &&
         renderer::motion_blur_is_valid(profile.motionBlur);
}

bool read_post_profile(const core::JsonParser &parser,
                       const core::JsonValue &root, PostProfile *out) noexcept {
  if ((out == nullptr) || (root.type != core::JsonValue::Type::Object)) {
    return false;
  }
  std::uint32_t version = 0U;
  core::JsonValue versionValue{};
  if (!parser.get_object_field(root, "version", &versionValue) ||
      !parser.as_uint(versionValue, &version) ||
      (version != kPostProfileVersion)) {
    return false;
  }
  PostProfile profile{};
  core::JsonValue lut{};
  const bool hasLut = parser.get_object_field(root, "gradingLut", &lut);
  if (!read_tonemap(parser, root, &profile.tonemap) ||
      !read_number(parser, root, "exposure", &profile.exposure) ||
      (hasLut && !content::read_asset_ref(parser, lut, &profile.gradingLut)) ||
      !read_number(parser, root, "gradingStrength",
                   &profile.gradingStrength) ||
      !read_depth_of_field(parser, root, &profile.depthOfField) ||
      !read_motion_blur(parser, root, &profile.motionBlur) ||
      !post_profile_is_valid(profile)) {
    return false;
  }
  *out = profile;
  return true;
}

bool write_post_profile(core::JsonWriter &writer,
                        const PostProfile &profile) noexcept {
  if (!post_profile_is_valid(profile)) {
    return false;
  }
  writer.write_uint("version", kPostProfileVersion);
  writer.write_string("tonemap",
                      kTonemapNames[static_cast<int>(profile.tonemap)]);
  writer.write_float("exposure", profile.exposure);
  content::write_asset_ref(writer, "gradingLut", profile.gradingLut);
  writer.write_float("gradingStrength", profile.gradingStrength);
  write_depth_of_field(writer, profile.depthOfField);
  write_motion_blur(writer, profile.motionBlur);
  return true;
}

bool load_post_profile(const char *virtualPath, PostProfile *out) noexcept {
  return load_json_document(virtualPath, kPostProfileCodec, out);
}

bool save_post_profile(const char *virtualPath,
                       const PostProfile &profile) noexcept {
  PostProfile scratch{};
  return save_json_document(virtualPath, kPostProfileCodec, &profile,
                            &scratch);
}

} // namespace engine::runtime
