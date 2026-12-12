// Implements the shared JSON asset document plumbing declared in
// json_document.h.

#include "json_document.h"

#include <cstddef>
#include <cstdio>

#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::runtime {

namespace {

void log_document_error(const JsonDocumentCodec &codec,
                        const char *virtualPath, const char *reason) noexcept {
  char message[384] = {};
  std::snprintf(message, sizeof(message), "%s '%s': %s", codec.kind,
                (virtualPath != nullptr) ? virtualPath : "(null)", reason);
  core::log_message(core::LogLevel::Error, codec.channel, message);
}

void carry_member(const char *key, std::size_t keyLength, const char *value,
                  std::size_t valueLength, void *userData) noexcept {
  static_cast<core::JsonWriter *>(userData)->write_raw_member(
      key, keyLength, value, valueLength);
}

/// Carries every top-level member of the document now at `virtualPath`
/// that the codec's reader does not look up into `writer`.
void carry_unread_members(const char *virtualPath,
                          const JsonDocumentCodec &codec, void *scratch,
                          core::JsonWriter *writer) noexcept {
  char *previous = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_file_exists(virtualPath) ||
      !core::vfs_read_text(virtualPath, &previous, &size)) {
    return;
  }
  core::JsonParser parser{};
  core::JsonReadTracker tracker{};
  if (parser.parse(previous, size) && tracker.reset_for(previous, size) &&
      (parser.root()->type == core::JsonValue::Type::Object)) {
    parser.set_read_tracker(&tracker);
    const core::JsonValue root = *parser.root();
    static_cast<void>(codec.read(parser, root, scratch));
    parser.set_read_tracker(nullptr);
    static_cast<void>(core::json_visit_unread_top_level_members(
        parser, root, tracker, &carry_member, writer));
  }
  core::vfs_free(previous);
}

} // namespace

bool load_json_document(const char *virtualPath, const JsonDocumentCodec &codec,
                        void *out) noexcept {
  char *text = nullptr;
  std::size_t size = 0U;
  if ((virtualPath == nullptr) || (codec.read == nullptr) ||
      (out == nullptr) || !core::vfs_read_text(virtualPath, &text, &size)) {
    log_document_error(codec, virtualPath, "the file cannot be read");
    return false;
  }
  core::JsonParser parser{};
  const bool parsed = parser.parse(text, size) && (parser.root() != nullptr);
  const bool accepted = parsed && codec.read(parser, *parser.root(), out);
  core::vfs_free(text);
  if (!accepted) {
    log_document_error(
        codec, virtualPath,
        parsed ? "a member is malformed or out of range, or the version is "
                 "not one this build reads"
               : "it is not a JSON document");
  }
  return accepted;
}

bool save_json_document(const char *virtualPath, const JsonDocumentCodec &codec,
                        const void *document, void *scratch) noexcept {
  if ((virtualPath == nullptr) || (codec.read == nullptr) ||
      (codec.write == nullptr) || (document == nullptr)) {
    log_document_error(codec, virtualPath, "nothing to save");
    return false;
  }
  core::JsonWriter writer(core::JsonLayout::Lines);
  writer.begin_object();
  if (!codec.write(writer, document)) {
    log_document_error(codec, virtualPath, "the asset is not valid");
    return false;
  }
  carry_unread_members(virtualPath, codec, scratch, &writer);
  writer.end_object();
  if (!writer.ok() ||
      !core::vfs_write_text(virtualPath, writer.result(),
                            writer.result_size())) {
    log_document_error(codec, virtualPath, "the staged write failed");
    return false;
  }
  return true;
}

} // namespace engine::runtime
