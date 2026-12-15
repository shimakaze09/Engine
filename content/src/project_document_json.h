// Declares what the project document's reader and writer
// (project_document.cpp) share with its layer sections
// (project_layers.cpp): the refusal and member checks every section reads
// with, the text appender the writer builds with, and the layer sections'
// own reader and writer. Internal to the content module.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>

#include "engine/core/json.h"

namespace engine::content {

// Declared, not included: project_document.h's component is the one
// whose reader uses these helpers, so including it would make the two a
// cycle. Each user includes project_document.h itself.
struct ProjectDocument;
struct ProjectReadFailure;
enum class ProjectReadFailureKind : std::uint8_t;

} // namespace engine::content

namespace engine::content::project_json {

/// A Malformed refusal of `field` for `reason`.
std::unexpected<ProjectReadFailure> refuse(const char *field,
                                           const char *reason) noexcept;

/// A refusal of `field` for `reason`, of `kind`.
std::unexpected<ProjectReadFailure> refuse(const char *field,
                                           const char *reason,
                                           ProjectReadFailureKind kind) noexcept;

/// Refuses an object holding a key outside `allowed`, or one key twice,
/// naming the key under `prefix`.
std::expected<void, ProjectReadFailure>
check_members(const core::JsonParser &parser, const core::JsonValue &object,
              const char *const *allowed, std::size_t allowedCount,
              const char *prefix) noexcept;

/// Copies the required string `key` of `object` whole into `out`;
/// refuses it, as `field`, when it is missing, not a string or too long.
std::expected<void, ProjectReadFailure>
read_string(const core::JsonParser &parser, const core::JsonValue &object,
            const char *key, const char *field, char *out,
            std::size_t capacity) noexcept;

/// Appends text whole; sticky failure once it does not fit.
struct Appender final {
  char *out;
  std::size_t capacity;
  std::size_t length = 0U;
  bool ok = true;

  void text(const char *value) noexcept {
    if (!ok) {
      return;
    }
    const std::size_t size = std::strlen(value);
    if (size >= capacity - length) {
      ok = false;
      return;
    }
    std::memcpy(out + length, value, size + 1U);
    length += size;
  }

  /// A JSON string literal. Validation has refused control characters, so
  /// only the quote and the backslash need escaping.
  void quoted(const char *value) noexcept {
    text("\"");
    for (const char *c = value; ok && (*c != '\0'); ++c) {
      if ((*c == '"') || (*c == '\\')) {
        text("\\");
      }
      const char one[2] = {*c, '\0'};
      text(one);
    }
    text("\"");
  }
};

/// Reads the document root's optional "physics" object (collision layer
/// names and ignored pairs) and "rendering" object (render layer names)
/// into `out`. Names and symmetry are left to validation.
std::expected<void, ProjectReadFailure>
read_project_layers(const core::JsonParser &parser, const core::JsonValue &root,
                    ProjectDocument *out) noexcept;

/// validate_collision_layers, then validate_render_layers, on `document`.
std::expected<void, ProjectReadFailure>
validate_project_layers(const ProjectDocument &document) noexcept;

/// Appends the "physics" and "rendering" members, each only when it holds
/// something other than the default.
void format_project_layers(const ProjectDocument &document,
                           Appender &a) noexcept;

} // namespace engine::content::project_json
