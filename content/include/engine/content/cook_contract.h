// Declares the cook contract shared by the asset packer (which writes cook
// stamps) and the runtime (which validates them before a load): the stamp
// text schema, the importer tool version, the stamp line limit and the
// rule a stamp-relative path must satisfy. One definition keeps the writer
// and the reader in agreement, so a bump on either side is a bump on both
// and a cooked tree from another tool is refused instead of silently
// loaded.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::content {

/// Layout version of the `.cookstamp` text: which key lines exist and
/// what they mean. Schema 3 carried the TOOL_VERSION, PLATFORM and OUTPUT
/// manifest lines with paths recorded exactly as the packer was invoked
/// (working-directory relative). Schema 4 records every DEP_HASH and
/// OUTPUT path relative to the stamp's own directory with `/` separators,
/// so a stamp certifies the same files from any working directory, and
/// an OUTPUT path must stay inside that directory. The one
/// exception is a DEP_HASH on another volume than the stamp, which has
/// no relative form — Windows drives share no root — and is recorded by
/// its normalized absolute path: still the same file from any working
/// directory, and a dependency is only read, never removed. One the source
/// names that was not there has kAbsentDependencyHash. Schema 5
/// records the producer: SOURCE_GUID, and an ASSET line with the local id
/// of each output that is a runtime asset form. An OUTPUT hash is that of
/// the file's bytes, except for a document (cook_output_is_document),
/// which may be its author's: its hash is that of the text the cook made
/// of it, whatever the file holds, without the mark a cook signs it with
/// (kCookedDocumentMarkKey). An OUTPUT or ASSET path ends in the name the
/// cook gave the file; every reader asks StampedNames (cook_stamp_names.h)
/// where that is now, since the files and their stamp may have been
/// renamed together outside the engine. One more line is the packer's alone,
/// and a reader skips a line it does not know: BLOCKED, the identity of the
/// asset of its own that holds a document's path. A stamp declaring a
/// higher schema was written by a newer packer whose lines this reader
/// cannot interpret, so it certifies nothing here; a lower or absent
/// schema is a legacy stamp that recooks.
inline constexpr std::uint32_t kCookStampSchema = 5U;

/// Importer contract version baked into every cook stamp: bump whenever
/// the cooked output format or import semantics change, so existing
/// outputs recook once instead of silently keeping stale bytes, and the
/// runtime refuses a stamp from any other version until the tree is
/// recooked. Stamps written before this key existed read as version 0 in
/// the packer and always recook. Version 4 pairs with schema 4's
/// stamp-relative paths.
inline constexpr std::uint32_t kCookToolVersion = 4U;

/// Layout version of a cooked mesh's `.cookmeta` record. Version 3
/// records its source, output and dependency paths relative to the
/// record's own directory with `/` separators (an absolute path only for
/// a file on another volume), so the record names the same files from any
/// working directory and a cooked set moved together with its source
/// stays true without a rewrite. One renamed together with its source
/// outside the engine keeps the names both had, so a reader asks source_now
/// (cook_stamp_names.h) for the source's. Version 2 recorded the paths
/// relative to the working directory the packer happened to run in; they
/// are not read.
inline constexpr std::uint32_t kCookedRecordSchema = 3U;

/// The suffix a cooked output's stamp adds to the output's path: the cook
/// writes `<output>.cookstamp` last, as the commit of everything it
/// certifies.
inline constexpr const char *kCookStampSuffix = ".cookstamp";

/// The suffix of the journal a cook keeps beside its stamp from before it
/// writes over an output the last stamp lists, or writes the first of its
/// documents, until its own stamp is written, with a "WROTE <hash> <path>"
/// line for each document it makes, unless the last stamp gives it that
/// hash. A cook that fails before it replaced anything takes it back, so
/// one that is there says a cook stopped part way: the source is cooked
/// again, although the last stamp's inputs may be what they were, and the
/// files it names are found though no stamp lists them. Only the packer
/// reads what is in it; that it is there also tells who made a file no stamp
/// lists (asset_provenance.h).
inline constexpr const char *kCookJournalSuffix = ".cookjournal";

/// The file a program that generates sources writes last beside them, which
/// lists each with its size and hash. The packer cooks nothing that it lists
/// with others: the generator was stopped part way, or somebody edited the
/// file since.
inline constexpr const char *kGeneratedManifestName = "generated.manifest";

/// The key of the mark a cook signs a document (cook_output_is_document)
/// with: the last member of the file, 16 hex digits hashed from the rest of
/// it, the source and the document's name after the source's. While it
/// holds, the file is as a cook wrote it (document_mark.h), so the next cook
/// may replace it, and it is given no identity of its own. A loader looks the
/// key up without using it, so as not to report it as one nobody knows, and a
/// writer that carries what it does not know carries it: a document saved
/// with a change in it has a mark that no longer holds.
inline constexpr const char *kCookedDocumentMarkKey = "cookedHash";

/// The hash a stamp gives a dependency that was not there at the cook, as an
/// image that a glTF names and nobody has copied yet: the file that comes to be
/// there hashes to another number, so the source is cooked again with it.
inline constexpr std::uint64_t kAbsentDependencyHash = 0U;

/// Longest stamp line the writer emits and either reader accepts,
/// terminator included. A path that would not fit is refused at write
/// time and a line that does not fit at read time is a corrupt stamp;
/// neither side ever truncates a path.
inline constexpr std::size_t kMaxCookStampLineBytes = 1024U;

/// True when a schema-4 stamp path can be joined under the stamp's
/// directory without leaving it: non-empty, relative (no root, no drive),
/// and without a `.` or `..` segment. Both readers apply it to OUTPUT
/// paths before touching the file; the packer applies it to the paths it
/// records.
inline bool cook_stamp_path_is_contained(const char *path) noexcept {
  if ((path == nullptr) || (path[0] == '\0') || (path[0] == '/') ||
      (path[0] == '\\')) {
    return false;
  }
  if ((path[1] == ':') && (((path[0] >= 'A') && (path[0] <= 'Z')) ||
                           ((path[0] >= 'a') && (path[0] <= 'z')))) {
    return false;
  }
  const char *segment = path;
  for (const char *cursor = path;; ++cursor) {
    const bool atSeparator =
        (*cursor == '/') || (*cursor == '\\') || (*cursor == '\0');
    if (atSeparator) {
      const std::size_t length = static_cast<std::size_t>(cursor - segment);
      if ((length == 0U) ||
          ((length == 1U) && (segment[0] == '.')) ||
          ((length == 2U) && (segment[0] == '.') && (segment[1] == '.'))) {
        return false;
      }
      if (*cursor == '\0') {
        return true;
      }
      segment = cursor + 1;
    }
  }
}

} // namespace engine::content
