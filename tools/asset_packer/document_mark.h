// Declares the mark a cook signs each document it writes with
// (content::kCookedDocumentMarkKey): the file's last member, a hash of
// everything before it, of the source it comes from and of which of the
// source's documents it is. A file whose mark holds is as a cook wrote it,
// whatever became of the stamp that listed it. An author's change leaves a
// mark that no longer holds, or none, and so does a copy of one document
// put in another's place.

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "engine/core/asset_identity.h"

#include "packer_shared.h"

namespace engine::tools {

/// Whose documents are meant: the source's .meta identity, nil when it has
/// none, and the name every output of its cook starts with.
struct DocumentSource final {
  core::AssetGuid guid{};
  std::string base{};
};

/// Which document of `source` the one at `path` is, as a mark says it.
/// Only what the file's name adds to the base counts, or all of a name that
/// does not start with it, so it is the same once the source has moved or
/// has another name. Letter case does not count: no two documents of a
/// source differ in it alone (derive_unique_clip_name), and a file system
/// may fold it.
std::uint64_t document_origin(const DocumentSource &source,
                              const std::string &path);

/// The hash of a document's text, its mark left out and each CR LF line
/// end, which a checkout may have given it, read as LF.
std::uint64_t document_content_hash(const std::string &text);

/// `text`, a document as the engine's writers lay one out, with the mark
/// of `origin` as its last member. None for a text laid out in another
/// way, which has no place for one.
std::optional<std::string> marked_document(const std::string &text,
                                           std::uint64_t origin);

/// What the file at a document's path holds.
struct DocumentFile final {
  FileRead read = FileRead::Absent;
  /// The hash of its text (document_content_hash).
  std::uint64_t content = 0ULL;
  /// Its mark; none when there is none where a cook writes it.
  std::optional<std::uint64_t> mark{};
};

DocumentFile read_document_file(const std::string &path);

/// Whether `file` is as a cook wrote the document `origin` names.
bool mark_holds(const DocumentFile &file, std::uint64_t origin);

} // namespace engine::tools
