// Implements the rule a cook writes its documents by (cooked_documents.h):
// reading what the stamp and the journal record of them, telling a cook's
// own file from an author's by its mark and its content hash, and writing,
// keeping or retiring each.

#include "cooked_documents.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_staleness.h"
#include "engine/content/cook_contract.h"
#include "engine/content/cook_stamp_names.h"
#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/hash.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/core/string_util.h"

namespace engine::tools {
namespace {

namespace fs = std::filesystem;

/// The first schema whose stamp records its paths relative to itself, so
/// they name the same files whatever directory the cook ran in.
constexpr unsigned long kFirstRelativeSchema = 4UL;

/// Exit code for a journal that cannot be written, a stamp's own.
constexpr int kJournalWriteFailed = 13;

/// What a person who finds the journal of an unfinished cook reads first.
constexpr const char *kJournalHeader =
    "# A cook stopped before it finished: cook the source again.\n";

/// Whether a cook is recorded to have made of `document` what hashes to
/// `content`.
bool is_recorded(const RecordedDocument &document, std::uint64_t content) {
  return (document.made == content) ||
         (std::find(document.journaled.begin(), document.journaled.end(),
                    content) != document.journaled.end());
}

/// Whether `file`, that of `document`, is a cook's own.
bool is_cooks_own(const content::DocumentFile &file,
                  const RecordedDocument &document) {
  return (file.read == core::FileReadResult::Ok) &&
         (mark_holds(file, document.origin) ||
          is_recorded(document, file.content));
}

/// Whether a file that `read` tells of is there and could not be read.
bool is_unreadable(core::FileReadResult read) {
  return (read != core::FileReadResult::Ok) &&
         (read != core::FileReadResult::Absent);
}

/// Whether `document` may take the place of `file`, which was looked for
/// at its path: there is none, or it is a cook's own, or what the cook
/// makes. `last` is what the cooks before recorded of the document, or
/// null.
bool may_replace(const content::DocumentFile &file,
                 const CookedDocument &document, const RecordedDocument *last) {
  if (file.read != core::FileReadResult::Ok) {
    return file.read == core::FileReadResult::Absent;
  }
  return (file.content == document.hash) || mark_holds(file, document.origin) ||
         ((last != nullptr) && is_recorded(*last, file.content));
}

/// Reads the lines of the cook record at `path`, line ends off; one that
/// is there and cannot be read is named on stderr.
core::FileReadResult read_record_lines(const std::string &path,
                                       std::vector<std::string> *lines) {
  core::NothrowBuffer<char> bytes{};
  std::size_t size = 0U;
  const core::FileReadResult read =
      core::read_whole_file(path.c_str(), &bytes, &size);
  if (is_unreadable(read)) {
    std::fprintf(stderr,
                 "error: cannot read %s, which tells what a cook wrote from "
                 "what its author changed\n",
                 path.c_str());
  }
  const std::string_view text(bytes.data(), size);
  for (std::size_t at = 0U; at < text.size();) {
    const std::size_t end = std::min(text.find('\n', at), text.size());
    std::string line(text.substr(at, end - at));
    if (!line.empty() && (line.back() == '\r')) {
      line.pop_back();
    }
    lines->push_back(line);
    at = end + 1U;
  }
  return read;
}

/// Splits `line` after `key` into `rest`; false for a line of another key.
bool take_key(const std::string &line, const char *key, std::string *rest) {
  const std::string prefix = std::string(key) + " ";
  if (line.rfind(prefix, 0U) != 0U) {
    return false;
  }
  *rest = line.substr(prefix.size());
  return true;
}

/// The names the records beside one output, its stamp and its journal, give
/// the documents cooked with it.
struct RecordNames final {
  /// Borrowed.
  const char *output = nullptr;
  content::StampedNames stamped;
};

/// Whether `name` is that of a file cooked with `output`: it starts with the
/// stem of `output` and a dot, in letters of either case.
bool is_named_after(const fs::path &output, const std::string &name) {
  const std::string start = output.stem().string() + ".";
  return (name.size() > start.size()) &&
         core::equals_ignoring_case(name.substr(0U, start.size()).c_str(),
                                    start.c_str());
}

/// Splits `text`, what follows a key in a record, into a value of `length`
/// characters and the path it is about, as it is listed; false for a malformed
/// line, and for a path outside the record's directory.
bool split_line(const std::string &text, std::size_t length, std::string *value,
                std::string *listed) {
  if ((text.size() <= (length + 1U)) || (text[length] != ' ')) {
    return false;
  }
  *value = text.substr(0U, length);
  *listed = text.substr(length + 1U);
  return content::cook_stamp_path_is_contained(listed->c_str());
}

/// split_line for a hash.
bool split_hash_line(const std::string &text, std::uint64_t *hash,
                     std::string *listed) {
  std::string digits{};
  return split_line(text, core::kHexU64Digits, &digits, listed) &&
         core::parse_hex_u64(digits.data(), digits.size(), hash);
}

/// Writes into `path` the normalized path of the document that is `current`
/// now, relative to the records of `output`. False for an output that is no
/// document, and for a file not named after `output`: after a rename outside
/// the engine that is another cook's, or was left behind and could not be
/// brought along (bring_left_behind).
bool document_path(const char *output, const std::string &current,
                   std::string *path) {
  if (!content::cook_output_is_document(current.c_str()) ||
      !is_named_after(output, fs::path(current).filename().string())) {
    return false;
  }
  *path = normalized_os_path(stamp_joined_path(output, current));
  return true;
}

/// What the file that a record names as `listed`, where a cook was to write
/// it, is called now.
std::string name_now(const RecordNames &names, const std::string &listed) {
  const std::string now = names.stamped.now(listed);
  // The journal of a cook begun since the rename has the new names.
  return now.empty() ? listed : now;
}

/// What `recorded` holds of the file `path` names; null when nothing.
const RecordedDocument *find_recorded(const RecordedDocuments &recorded,
                                      const std::string &path) {
  const std::string wanted = normalized_os_path(path);
  for (const RecordedDocument &document : recorded.documents) {
    if (names_same_file(document.path, wanted)) {
      return &document;
    }
  }
  return nullptr;
}

/// What `recorded` holds of the asset of its own that had the place of the
/// document at `path`; null when none had.
const BlockedDocument *find_blocked(const RecordedDocuments &recorded,
                                    const std::string &path) {
  const std::string wanted = normalized_os_path(path);
  for (const BlockedDocument &document : recorded.blocked) {
    if (names_same_file(document.path, wanted)) {
      return &document;
    }
  }
  return nullptr;
}

/// The record of the file `path` names, added to `recorded` when it holds
/// none.
RecordedDocument *take_record(RecordedDocuments *recorded,
                              const std::string &path) {
  const RecordedDocument *found = find_recorded(*recorded, path);
  if (found == nullptr) {
    recorded->documents.push_back(RecordedDocument{
        path, content::document_origin(recorded->source, path), {}, {}});
    return &recorded->documents.back();
  }
  return &recorded->documents[static_cast<std::size_t>(
      found - recorded->documents.data())];
}

/// Records that a cook made of the document at `path`, before its stamp,
/// what hashes to `hash`.
void record_journaled(RecordedDocuments *recorded, const std::string &path,
                      std::uint64_t hash) {
  RecordedDocument *document = take_record(recorded, path);
  if (!is_recorded(*document, hash)) {
    document->journaled.push_back(hash);
  }
}

/// The identity of the asset of its own at `path`, nil when its .meta
/// cannot be read; none when there is no file, or none with a .meta.
std::optional<core::AssetGuid> own_identity(const std::string &path) {
  std::error_code ec{};
  content::AssetSidecar sidecar{};
  const content::SidecarReadResult read =
      fs::is_regular_file(fs::path(path), ec)
          ? content::read_asset_sidecar(path.c_str(), &sidecar)
          : content::SidecarReadResult::Absent;
  if (read == content::SidecarReadResult::Absent) {
    return std::nullopt;
  }
  return (read == content::SidecarReadResult::Ok) ? sidecar.guid
                                                  : core::kNilAssetGuid;
}

/// Takes what a line of the stamp says of a document.
void take_stamp_line(const RecordNames &names, const std::string &line,
                     RecordedDocuments *out) {
  std::string rest{};
  std::string listed{};
  std::string path{};
  std::uint64_t hash = 0ULL;
  if (take_key(line, "OUTPUT", &rest)) {
    if (split_hash_line(rest, &hash, &listed) &&
        document_path(names.output, names.stamped.find(listed), &path)) {
      take_record(out, path)->made = hash;
    }
  } else if (take_key(line, "BLOCKED", &rest)) {
    std::string guid{};
    BlockedDocument document{};
    if (split_line(rest, content::kAssetGuidTextLength, &guid, &listed) &&
        document_path(names.output, name_now(names, listed), &document.path) &&
        content::parse_asset_guid(guid.c_str(), &document.guid)) {
      out->blocked.push_back(document);
    }
  }
}

/// Takes what a line of the journal says of a document. A file with a .meta
/// that no stamp lists is an asset its author put where a cook that stopped
/// was about to write.
void take_journal_line(const RecordNames &names, const std::string &line,
                       RecordedDocuments *out) {
  std::string rest{};
  std::string listed{};
  std::string path{};
  std::uint64_t hash = 0ULL;
  if (take_key(line, "WROTE", &rest) && split_hash_line(rest, &hash, &listed) &&
      document_path(names.output, name_now(names, listed), &path) &&
      ((find_recorded(*out, path) != nullptr) ||
       !own_identity(path).has_value())) {
    record_journaled(out, path, hash);
  }
}

/// Writes the journal of the cook that `outputs` are of
/// (content::kCookJournalSuffix): what it and the cooks before it that did
/// not finish made of each document, unless the stamp says it already.
bool write_journal(const char *outputPath, RecordedDocuments recorded,
                   const CookOutputs &outputs) {
  for (const CookedDocument &document : outputs.documents) {
    record_journaled(&recorded, normalized_os_path(document.path),
                     document.hash);
  }
  std::string journal(kJournalHeader);
  bool whole = true;
  for (const RecordedDocument &document : recorded.documents) {
    for (const std::uint64_t hash : document.journaled) {
      whole =
          whole && append_record_line(&journal, outputPath, "WROTE",
                                      core::hex_u64(hash).text, document.path);
    }
  }
  const std::string path = cook_journal_path(outputPath);
  if (whole && !write_text_file(path.c_str(), journal.data(), journal.size())) {
    std::fprintf(stderr, "error: failed to write %s\n", path.c_str());
    whole = false;
  }
  return whole;
}

/// Says on stderr that the file at `path` might be its author's, for all
/// that can be told.
void say_unreadable(const std::string &path) {
  std::fprintf(stderr,
               "error: cannot read %s to tell whether it was changed after "
               "it was cooked\n",
               path.c_str());
}

/// Warns that the author's file at `path` stays in a document's place,
/// `why` saying what the source has to do with it.
void warn_kept(const std::string &path, const char *why) {
  std::fprintf(stderr,
               "warning: kept %s as its author has it, %s; delete it and cook "
               "again to take the source's\n",
               path.c_str(), why);
}

/// Says that the author's file at `path` stays, as a warning unless they
/// know that the source makes `made` of it: `last`, what the cooks before
/// recorded of the document, or null, says so.
void say_kept(const std::string &path, std::uint64_t made,
              const RecordedDocument *last, bool onlyRenamed) {
  if ((last != nullptr) && (onlyRenamed || (last->made == made))) {
    std::printf("kept %s as its author has it\n", path.c_str());
  } else {
    warn_kept(path, "though the source makes another");
  }
}

/// Gives the file of `document` its text, or, when it is an author's by
/// now, leaves the document without one. False, said on stderr, when the
/// file cannot be read or written.
bool write_document(const RecordedDocuments &recorded,
                    CookedDocument *document) {
  core::AtomicFileWriter writer{};
  if (!writer.begin(document->path.c_str()) ||
      !writer.write(document->text->data(), document->text->size()) ||
      !writer.prepare()) {
    std::fprintf(stderr, "error: failed to write %s\n", document->path.c_str());
    return false;
  }
  const content::DocumentFile file =
      content::read_document_file(document->path);
  if (is_unreadable(file.read)) {
    say_unreadable(document->path);
    return false;
  }
  if (!may_replace(file, *document, find_recorded(recorded, document->path))) {
    warn_kept(document->path, "saved while the source was cooked");
    document->text.reset();
    return true;
  }
  if (!writer.commit()) {
    std::fprintf(stderr, "error: failed to write %s\n", document->path.c_str());
    return false;
  }
  return true;
}

} // namespace

bool read_recorded_documents(const char *sourcePath, const char *outputPath,
                             RecordedDocuments *out) {
  *out = RecordedDocuments{};
  out->source.guid = own_identity(sourcePath).value_or(core::kNilAssetGuid);
  out->source.base = fs::path(outputPath).stem().string();
  std::vector<std::string> stamp{};
  std::vector<std::string> journal{};
  const core::FileReadResult stampRead = read_record_lines(
      std::string(outputPath) + content::kCookStampSuffix, &stamp);
  const core::FileReadResult journalRead =
      read_record_lines(cook_journal_path(outputPath), &journal);
  if (is_unreadable(stampRead) || is_unreadable(journalRead)) {
    return false;
  }
  out->stamped = stampRead == core::FileReadResult::Ok;
  out->unfinished = journalRead == core::FileReadResult::Ok;
  const RecordNames names{outputPath, content::read_stamped_names(outputPath)};
  bool relative = false;
  std::string rest{};
  for (const std::string &line : stamp) {
    if (take_key(line, "SCHEMA", &rest)) {
      relative =
          std::strtoul(rest.c_str(), nullptr, 10) >= kFirstRelativeSchema;
    } else if (relative) {
      take_stamp_line(names, line, out);
    }
  }
  for (const std::string &line : journal) {
    take_journal_line(names, line, out);
  }
  return true;
}

bool documents_need_cook(const RecordedDocuments &recorded) {
  return recorded.unfinished ||
         std::any_of(recorded.blocked.begin(), recorded.blocked.end(),
                     [](const BlockedDocument &document) {
                       return own_identity(document.path) != document.guid;
                     }) ||
         std::any_of(recorded.documents.begin(), recorded.documents.end(),
                     [](const RecordedDocument &document) {
                       const content::DocumentFile file =
                           content::read_document_file(document.path);
                       return is_cooks_own(file, document) &&
                              (document.made != file.content);
                     });
}

bool document_was_changed(const RecordedDocument &document) {
  const content::DocumentFile file = content::read_document_file(document.path);
  return (file.read != core::FileReadResult::Absent) &&
         !is_cooks_own(file, document);
}

bool DocumentWriter::block(const std::string &path) {
  const std::optional<core::AssetGuid> identity = own_identity(path);
  if (!identity.has_value()) {
    return false;
  }
  const BlockedDocument *before = find_blocked(*m_recorded, path);
  m_outputs->blocked.push_back(BlockedDocument{path, *identity});
  if ((before != nullptr) && (before->guid == *identity)) {
    std::printf("kept %s: it is an asset of its own\n", path.c_str());
  } else {
    std::fprintf(stderr,
                 "warning: kept %s: it is an asset of its own, so the "
                 "source's was not written; rename one of them and cook "
                 "again to have both\n",
                 path.c_str());
  }
  return true;
}

DocumentOutcome DocumentWriter::add(const std::string &path, const char *text,
                                    std::size_t size, int writeFailed) {
  const content::DocumentFile file = content::read_document_file(path);
  if (is_unreadable(file.read)) {
    say_unreadable(path);
    return DocumentOutcome::Failed;
  }
  const RecordedDocument *last = find_recorded(*m_recorded, path);
  if ((last == nullptr) && block(path)) {
    return DocumentOutcome::Blocked;
  }
  const std::string made(text, size);
  const std::uint64_t origin =
      content::document_origin(m_recorded->source, path);
  std::optional<std::string> marked = content::marked_document(made, origin);
  if (!marked.has_value()) {
    std::fprintf(stderr,
                 "error: what the source makes of %s ends in no member a mark "
                 "could follow\n",
                 path.c_str());
    return DocumentOutcome::Failed;
  }
  CookedDocument document{path, origin, content::document_content_hash(made),
                          std::nullopt, writeFailed};
  const bool kept = !may_replace(file, document, last);
  if (!kept && (!mark_holds(file, origin) || (file.content != document.hash))) {
    document.text = std::move(marked);
  }
  if (kept) {
    say_kept(path, document.hash, last, m_recorded->onlyRenamed);
  } else if ((last == nullptr) &&
             (find_blocked(*m_recorded, path) != nullptr)) {
    std::fprintf(stderr,
                 "warning: %s is the source's again: the asset of its own "
                 "that was used in its place is not there any more\n",
                 path.c_str());
  }
  m_outputs->paths.push_back(path);
  m_outputs->documents.push_back(std::move(document));
  return kept ? DocumentOutcome::Kept : DocumentOutcome::Cooked;
}

int begin_cook_journal(const char *outputPath,
                       const RecordedDocuments &recorded) {
  return (!recorded.stamped ||
          write_journal(outputPath, recorded, CookOutputs{}))
             ? 0
             : kJournalWriteFailed;
}

void settle_failed_cook(const char *outputPath,
                        const RecordedDocuments &recorded) {
  if (recorded.stamped && !recorded.unfinished &&
      stamped_outputs_hold(outputPath)) {
    remove_cook_journal(outputPath);
  }
}

int write_documents(const char *outputPath, const RecordedDocuments &recorded,
                    CookOutputs *outputs) {
  const bool writes = std::any_of(
      outputs->documents.begin(), outputs->documents.end(),
      [](const CookedDocument &document) { return document.text.has_value(); });
  if (writes && !write_journal(outputPath, recorded, *outputs)) {
    return kJournalWriteFailed;
  }
  for (CookedDocument &document : outputs->documents) {
    if (document.text.has_value() && !write_document(recorded, &document)) {
      return document.writeFailed;
    }
  }
  return 0;
}

bool retire_documents(const RecordedDocuments &recorded, CookOutputs *outputs) {
  const std::vector<std::string> made(outputs->paths);
  for (const RecordedDocument &document : recorded.documents) {
    const auto output = std::find_if(
        made.begin(), made.end(), [&document](const std::string &path) {
          return names_same_file(document.path, normalized_os_path(path));
        });
    if (output != made.end()) {
      if (!respell_output(document.path, *output)) {
        return false;
      }
    } else if (document_was_changed(document)) {
      outputs->paths.push_back(document.path);
      outputs->documents.push_back(
          CookedDocument{document.path, document.origin,
                         document.made.has_value() ? *document.made
                                                   : document.journaled.back(),
                         std::nullopt, 0});
      std::printf("kept %s as its author has it, though its source no longer "
                  "makes it\n",
                  document.path.c_str());
    } else if (!remove_stale_output(document.path)) {
      return false;
    }
  }
  return true;
}

std::string cook_journal_path(const std::string &outputPath) {
  return outputPath + content::kCookJournalSuffix;
}

void remove_cook_journal(const char *outputPath) {
  const std::string path = cook_journal_path(outputPath);
  std::error_code ec{};
  fs::remove(fs::path(path), ec);
  if (ec) {
    std::fprintf(stderr,
                 "warning: cannot delete %s, so the next run cooks the source "
                 "again: %s\n",
                 path.c_str(), ec.message().c_str());
  }
}

} // namespace engine::tools
