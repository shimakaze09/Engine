// Declares the Post Profile asset (a ".postprofile" document): how a
// camera's image is finished -- its display transform, its exposure and
// its colour grade -- authored once and shared by every camera that names
// it. The reader is strict (a malformed or out-of-range value refuses the
// whole document) and the writer stages the file and replaces it whole.

#pragma once

#include <cstdint>

#include "engine/core/asset_identity.h"
#include "engine/renderer/view_post.h"

namespace engine::core {
class JsonParser;
class JsonWriter;
struct JsonValue;
} // namespace engine::core

namespace engine::runtime {

/// The document revision this build reads and writes; any other is
/// refused.
inline constexpr std::uint32_t kPostProfileVersion = 1U;
/// Bounds of a profile's exposure multiplier.
inline constexpr float kMinPostExposure = 0.0001F;
inline constexpr float kMaxPostExposure = 10000.0F;

/// A Post Profile asset. A default one finishes an image as a camera with
/// no profile does under the default cvars: ACES, exposure 1, no grade,
/// no depth of field.
struct PostProfile final {
  renderer::TonemapOperator tonemap = renderer::TonemapOperator::Aces;
  /// Multiplies scene radiance before the display transform; the
  /// compensation on top of the adapted exposure while r_auto_exposure is
  /// on. In [kMinPostExposure, kMaxPostExposure].
  float exposure = 1.0F;
  /// The colour-grading LUT strip texture (renderer::ViewPostSettings
  /// describes its layout); nil grades nothing.
  core::AssetRef gradingLut{};
  /// How much of the grade replaces the ungraded colour, in [0, 1].
  float gradingStrength = 1.0F;
  /// The lens blur, in renderer::DepthOfField's ranges; off by default.
  /// The document holds it as the "depthOfField" object, absent while it
  /// is the default.
  renderer::DepthOfField depthOfField{};
  /// The shutter's blur, in renderer::MotionBlur's ranges; off by default.
  /// The document holds it as the "motionBlur" object, absent while it is
  /// the default.
  renderer::MotionBlur motionBlur{};

  friend bool operator==(const PostProfile &, const PostProfile &) = default;
};

/// True when every value is in its range. NaN fails every comparison, so
/// it is refused too.
bool post_profile_is_valid(const PostProfile &profile) noexcept;

/// Reads a Post Profile document already parsed into `root`. An absent
/// member keeps its default; a malformed one, a value out of range, an
/// unknown tonemap name, or a version other than kPostProfileVersion
/// refuses the whole document and leaves `out` unchanged. Allocates
/// nothing.
bool read_post_profile(const core::JsonParser &parser,
                       const core::JsonValue &root, PostProfile *out) noexcept;

/// Writes `profile`'s members into the object `writer` has open, in one
/// fixed order, so equal profiles write equal bytes. False, writing
/// nothing, when `profile` is not valid.
bool write_post_profile(core::JsonWriter &writer,
                        const PostProfile &profile) noexcept;

/// Loads the document at `virtualPath` through the VFS; false, with an
/// Error naming the path and the reason, when it cannot be read, parsed or
/// accepted, leaving `out` unchanged. Main thread.
bool load_post_profile(const char *virtualPath, PostProfile *out) noexcept;

/// Writes `profile` to `virtualPath` through a staged sibling and an
/// atomic replace, carrying the members of the file it replaces that this
/// build does not read; false, with an Error, on any failure or an
/// invalid `profile`, leaving the previous file. Main thread.
bool save_post_profile(const char *virtualPath,
                       const PostProfile &profile) noexcept;

} // namespace engine::runtime
