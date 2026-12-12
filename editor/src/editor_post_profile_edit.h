// Declares the Post Profile editor's document: the open .postprofile
// asset as a value document of its own (its undo history, dirty state,
// unsaved-change gate, disk check and gesture bracketing, through
// editor_value_document.h). Drawing lives in
// editor_panels_post_profile.cpp; this module has no ImGui dependency.

#pragma once

#include "editor_value_document.h"
#include "engine/runtime/post_profile.h"

namespace engine::editor {

/// The Post Profile editor's state.
struct PostProfileEditorState final : ValueDocument<runtime::PostProfile> {
  using Value = runtime::PostProfile;
  static constexpr const char *kKind = "Post Profile";
  static constexpr const char *kLogChannel = "editor.post";
  static bool load_value(const char *virtualPath, Value *out) noexcept {
    return runtime::load_post_profile(virtualPath, out);
  }
  static bool save_value(const char *virtualPath, const Value &value) noexcept {
    return runtime::save_post_profile(virtualPath, value);
  }
  static bool value_valid(const Value &value) noexcept {
    return runtime::post_profile_is_valid(value);
  }
  static bool values_equal(const Value &a, const Value &b) noexcept {
    return a == b;
  }
  /// Nothing beside the buffer follows it.
  void on_buffer_replaced() noexcept {}
};

/// Brings every value of `profile` into its valid range: the exposure to
/// [kMinPostExposure, kMaxPostExposure] (a non-finite one to 1), the
/// strength to [0, 1] (a non-finite one to 1) and the depth of field to
/// its ranges (renderer::clamp_depth_of_field), so what a field lets
/// through is always a profile the runtime accepts. Cannot fail.
void clamp_post_profile(runtime::PostProfile *profile) noexcept;

} // namespace engine::editor
