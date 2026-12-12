// Declares the load and save plumbing every runtime JSON asset document
// shares: reading the file through the VFS into the document's own strict
// reader, and writing it through its writer to a staged sibling that
// replaces the file whole, carrying every top-level member the file on
// disk has and the reader does not look up, so an older editor never
// erases what a newer build wrote there.

#pragma once

namespace engine::core {
class JsonParser;
class JsonWriter;
struct JsonValue;
} // namespace engine::core

namespace engine::runtime {

/// One asset document kind's reader and writer, and how its diagnostics
/// name it.
struct JsonDocumentCodec final {
  /// What an error calls the document ("particle system").
  const char *kind = "document";
  /// The log channel its errors go to.
  const char *channel = "assets";
  /// Reads `root` into the document `out` points at, or refuses it and
  /// leaves `out` unchanged.
  bool (*read)(const core::JsonParser &parser, const core::JsonValue &root,
               void *out) noexcept = nullptr;
  /// Writes the document's members into the object `writer` has open;
  /// false, writing nothing, when the document is not valid.
  bool (*write)(core::JsonWriter &writer, const void *document) noexcept =
      nullptr;
};

/// Reads the JSON document at `virtualPath` into `out` through the codec;
/// false, with an Error naming the kind, the path and the reason, when it
/// cannot be read, is not JSON, or the reader refuses it. Main thread.
bool load_json_document(const char *virtualPath, const JsonDocumentCodec &codec,
                        void *out) noexcept;

/// Writes `document` to `virtualPath` through the codec, a staged sibling
/// and an atomic replace, with the unread members of the file it replaces
/// carried over; `scratch` is a document of the same kind the reader may
/// fill and discard while finding them. False, with an Error, on an
/// invalid document or a failed write, which leaves the previous file.
/// Main thread.
bool save_json_document(const char *virtualPath, const JsonDocumentCodec &codec,
                        const void *document, void *scratch) noexcept;

} // namespace engine::runtime
