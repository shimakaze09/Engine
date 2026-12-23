// Declares the rule a cook writes its documents by: the outputs an author
// edits too (content::cook_output_is_document), a model's materials and
// its prefab. A cook replaces or removes one only while the file is a
// cook's own: its mark holds (content's document_mark.h), or it holds what
// the cook stamp, or the journal of a cook that did not finish, says one
// made. Anything else at its path is the author's, and stays.
//
// begin_cook_journal comes before the importer writes anything. The
// importer hands each document to a DocumentWriter, which decides what
// becomes of it. Once the rest of the cook is written, write_documents
// writes them, each after a last look at the file it replaces, and
// retire_documents retires those the source no longer makes; the stamp
// follows, and remove_cook_journal.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "engine/content/document_mark.h"

#include "packer_shared.h"

namespace engine::tools {

/// One document the cooks before this one recorded.
struct RecordedDocument final {
  /// Joined under the stamp's directory and normalized
  /// (normalized_os_path), so equal paths name one file.
  std::string path{};
  /// Which of the source's documents it is (content::document_origin).
  std::uint64_t origin = 0ULL;
  /// The content hash of what the last cook that finished made of it, as
  /// the stamp says; none for one that only a journal names.
  std::optional<std::uint64_t> made{};
  /// That of every other text a cook that did not finish made of it.
  std::vector<std::uint64_t> journaled{};
};

/// What the cooks before this one recorded of an output's documents.
struct RecordedDocuments final {
  /// The source that is cooked, with the identity its .meta gave it when this
  /// was read.
  content::DocumentSource source{};
  /// One for each file.
  std::vector<RecordedDocument> documents{};
  std::vector<BlockedDocument> blocked{};
  /// Whether the output has a stamp.
  bool stamped = false;
  /// Whether the last cook did not finish, so what is there may be a part
  /// of its work.
  bool unfinished = false;
  /// For what a rename carried to the source's new name, the primary
  /// output it was cooked with under the old one; else empty.
  std::string renamedFrom{};
  /// Whether the name is all that changed since that cook, so a prefab,
  /// which names its source, is another now without anything to tell its
  /// author.
  bool onlyRenamed = false;
};

/// Reads what the stamp and the journal of `outputPath`, which
/// `sourcePath` cooks to, record of its documents, nothing when there is
/// neither. Each has the name it has now, after a rename outside the engine
/// (content::StampedNames). A stamp of any schema that records its paths
/// relative to itself is read, one this build's read_cook_stamp refuses
/// included. Skipped are a malformed line, one about a file outside the
/// stamp's directory or not named after the output, which is no document of
/// its cook, and one for a file with a .meta, an asset of its own and no
/// cook's: any of the journal's, and one of the stamp's that had its name
/// before the rest of the set was given it. False, said on stderr, when the
/// stamp or the journal is there and cannot be read.
bool read_recorded_documents(const char *sourcePath, const char *outputPath,
                             RecordedDocuments *out);

/// Whether the source is to be cooked again although nothing it reads has
/// changed: the last cook did not finish, a document's file is a cook's
/// but not what the last one made of it, or the path of a document it did
/// not write is free by now, or holds an asset of another identity.
bool documents_need_cook(const RecordedDocuments &recorded);

/// Whether the file at `document.path` is there and is no cook's own. True
/// for a file that cannot be read, since nothing shows it is.
bool document_was_changed(const RecordedDocument &document);

/// What becomes of a document a cook makes.
enum class DocumentOutcome : std::uint8_t {
  /// The file is a cook's own, which gives it the document unless it holds
  /// that already.
  Cooked,
  /// The author's file stays, an output of the cook in the document's
  /// place.
  Kept,
  /// The author's file stays and is no output: it has a .meta, so it is an
  /// asset of its own, and what references it must not find the source's.
  Blocked,
  /// The file cannot be read, so might be the author's, or the text is no
  /// document that can carry a mark; stderr says which.
  Failed,
};

/// Takes the documents of one cook, adding each to the cook's outputs.
class DocumentWriter final {
public:
  /// `recorded` is what the cooks before say. Both are borrowed, for as
  /// long as the writer is used.
  DocumentWriter(const RecordedDocuments &recorded,
                 CookOutputs *outputs) noexcept
      : m_recorded(&recorded), m_outputs(outputs) {}

  /// Decides what becomes of the `size` bytes at `text`, what the source
  /// makes of the document at `path`, without writing anything. An
  /// author's file stays: stdout says so, and stderr, as a warning, when
  /// it leaves out something the source did not make before. A warning
  /// also says when the document takes a place that an asset of its own
  /// had. `writeFailed` is the packer's exit code should write_documents
  /// fail to write it.
  DocumentOutcome add(const std::string &path, const char *text,
                      std::size_t size, int writeFailed);

  /// The source whose documents these are, with the identity it had when the
  /// cook began. Borrowed from `recorded`.
  [[nodiscard]] const content::DocumentSource &source() const noexcept {
    return m_recorded->source;
  }

private:
  bool block(const std::string &path);

  const RecordedDocuments *m_recorded;
  CookOutputs *m_outputs;
};

/// Writes the journal of a cook that is about to replace the outputs a
/// stamp lists, or nothing when there is no stamp. Until the cook has
/// written its own, that one is beside outputs it may no longer describe,
/// and would call them up to date as soon as its inputs are what they
/// were. Returns 0, or the packer's exit code after naming on stderr what
/// could not be written.
int begin_cook_journal(const char *outputPath,
                       const RecordedDocuments &recorded);

/// Takes that journal back after the importer failed, which is before the
/// cook wrote a document, when the cook replaced nothing: every other
/// output the stamp lists holds what the stamp records, so it is as true
/// as it was, and the folder is as the cook found it. The journal of an
/// earlier cook that did not finish stays.
void settle_failed_cook(const char *outputPath,
                        const RecordedDocuments &recorded);

/// Writes every document of `outputs` that is still to be written, each
/// whole or not at all, after the journal beside the stamp of `outputPath`
/// names them all, so the next cook finds those a cook stopped from here
/// on leaves behind. A file its author saved since DocumentWriter::add
/// stays, with a warning, and its document is none to write any more: each
/// is looked at again once its replacement is on storage beside it, so
/// that only a save between that look and the rename right after it is
/// lost. Returns 0, or the packer's exit code after naming on stderr what
/// could not be read or written.
int write_documents(const char *outputPath, const RecordedDocuments &recorded,
                    CookOutputs *outputs);

/// Settles every document `recorded` holds that this cook did not make. One
/// its author changed stays an output, so what references it still finds
/// it, one nobody changed is deleted, and one that is an output of this
/// cook under another letter case takes the output's spelling. False, with
/// the reason on stderr, when a file cannot be deleted or renamed.
bool retire_documents(const RecordedDocuments &recorded, CookOutputs *outputs);

/// The journal of the cook that writes `outputPath`
/// (content::kCookJournalSuffix).
std::string cook_journal_path(const std::string &outputPath);

/// Deletes the journal once the stamp is written, so the cook has
/// finished. One that cannot be deleted costs the next run a cook, which a
/// warning says.
void remove_cook_journal(const char *outputPath);

} // namespace engine::tools
