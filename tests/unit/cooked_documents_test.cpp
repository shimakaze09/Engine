// Verifies the rule the asset packer writes a cook's documents by (#1644):
// what a stamp of any schema that records relative paths, and the journal
// of a cook that did not finish, say of them, a malformed line skipped and
// an unreadable record refused; a file being its author's as soon as its
// mark does not hold and its text, line ends aside, is none a cook
// recorded; what becomes of one a cook makes -- cooked, kept, blocked by an
// asset of its own, failed -- with what the stamp will say, before anything
// is written; when the documents alone call for a cook; the journal
// written first, so a cook that stops half way is run again (#1647); a file
// its author saved while the source was cooked staying; a changed document
// the source no longer makes staying an output, an unchanged one going, and
// names that differ in letter case alone being one file where the file
// system says so; and a stamp giving back the documents it was written
// with, which --verify does not hold to their hash.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "cooked_documents.h"
#include "engine/content/asset_identity.h"
#include "engine/content/document_mark.h"
#include "engine/core/hash.h"
#include "packer_shared.h"

#include "../test_harness.h"

namespace {

namespace fs = std::filesystem;
using engine::tools::DocumentOutcome;
using engine::tools::DocumentWriter;
using engine::tools::RecordedDocument;
using engine::tools::RecordedDocuments;

engine::tests::TestContext g_tests{};

const std::string kDir = "cooked_documents_test_dir";
const std::string kSource = kDir + "/cart.gltf";
const std::string kMesh = kDir + "/cart.mesh";
const std::string kRed = kDir + "/cart.Red.mat";
const std::string kWood = kDir + "/cart.Wood.mat";

/// What a cook made of the document last time, what it makes now, and what
/// its author made of it.
const std::string kLast = "{\n  \"roughness\": 0.75\n}\n";
const std::string kNow = "{\n  \"roughness\": 0.5\n}\n";
const std::string kAuthored = "{\n  \"roughness\": 0.25\n}\n";

const std::string kSourceGuid = "3c9e7a10-5b2d-4f6e-8a1c-7d4b2e9f0a61";
const std::string kOwnGuid = "0f1d5c2a-6b7e-4a39-9c84-51e2d7f6a803";
const std::string kNilGuid = "00000000-0000-0000-0000-000000000000";

/// The exit code given for a document that cannot be written.
constexpr int kWriteFailed = 25;

void put(const std::string &path, const std::string &bytes) {
  std::ofstream out(path, std::ios::binary);
  out << bytes;
}

void write_sidecar(const std::string &path, const std::string &guid) {
  put(path + ".meta", "{\"schemaVersion\":1,\"guid\":\"" + guid + "\"}\n");
}

/// A scratch folder with the source alone.
void start_over() {
  std::error_code ec{};
  fs::remove_all(kDir, ec);
  fs::create_directories(kDir, ec);
  put(kSource, "a model");
  write_sidecar(kSource, kSourceGuid);
}

bool is_there(const std::string &path) {
  std::error_code ec{};
  return fs::exists(path, ec);
}

std::string bytes_of(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

std::uint64_t hash_of(const std::string &bytes) {
  std::uint64_t hash = engine::core::kFnv1a64Offset;
  for (const char c : bytes) {
    hash = engine::core::fnv1a_64_append(hash, static_cast<std::uint8_t>(c));
  }
  return hash;
}

/// `text`, whose line ends are LF, with CR LF ones.
std::string crlf(const std::string &text) {
  std::string out{};
  for (const char c : text) {
    out += (c == '\n') ? std::string("\r\n") : std::string(1U, c);
  }
  return out;
}

/// The line of a cook record saying `key` of `bytes` at `path`.
std::string record_line(const char *key, const std::string &bytes,
                        const std::string &path) {
  return std::string(key) + " " + engine::core::hex_u64(hash_of(bytes)).text +
         " " + path + "\n";
}

engine::core::AssetGuid guid_of(const std::string &text) {
  engine::core::AssetGuid guid{};
  static_cast<void>(engine::content::parse_asset_guid(text.c_str(), &guid));
  return guid;
}

std::uint64_t origin_of(const std::string &path) {
  return engine::content::document_origin({guid_of(kSourceGuid), "cart"}, path);
}

/// `text` as a cook of the source writes it at `path`.
std::string marked(const std::string &text, const std::string &path = kRed) {
  const std::optional<std::string> with =
      engine::content::marked_document(text, origin_of(path));
  g_tests.check(with.has_value(), "the document takes a mark");
  return with.has_value() ? *with : std::string{};
}

/// The record of a document whose last cook made the first of `texts` at
/// `path`, those that stopped since the others.
RecordedDocument record_of(const std::string &path,
                           const std::vector<std::string> &texts) {
  RecordedDocument document{
      normalized_os_path(path), origin_of(path), hash_of(texts.front()), {}};
  for (std::size_t i = 1U; i < texts.size(); ++i) {
    document.journaled.push_back(hash_of(texts[i]));
  }
  return document;
}

/// What a source with no cook before says of its documents.
RecordedDocuments nothing_recorded() {
  RecordedDocuments recorded{};
  recorded.source = {guid_of(kSourceGuid), "cart"};
  return recorded;
}

RecordedDocuments recorded_red(const std::vector<std::string> &texts) {
  RecordedDocuments recorded = nothing_recorded();
  recorded.documents.push_back(record_of(kRed, texts));
  return recorded;
}

/// What became of kNow as kRed.
struct Outcome final {
  DocumentOutcome outcome = DocumentOutcome::Failed;
  CookOutputs outputs{};
};

Outcome add_red(const RecordedDocuments &recorded) {
  Outcome result{};
  DocumentWriter writer(recorded, &result.outputs);
  result.outcome = writer.add(kRed, kNow.data(), kNow.size(), kWriteFailed);
  return result;
}

/// Whether kRed is the one output, a document the stamp gives the hash of
/// kNow, and is to be written or not.
bool lists_red(const CookOutputs &outputs, bool written) {
  if ((outputs.paths != std::vector<std::string>{kRed}) ||
      (outputs.documents.size() != 1U) || !outputs.blocked.empty()) {
    return false;
  }
  const CookedDocument &red = outputs.documents[0];
  return (red.path == kRed) && (red.origin == origin_of(kRed)) &&
         (red.hash == hash_of(kNow)) &&
         (red.text == (written ? std::optional<std::string>(marked(kNow))
                               : std::nullopt)) &&
         (red.writeFailed == kWriteFailed);
}

bool lists_nothing(const CookOutputs &outputs) {
  return outputs.paths.empty() && outputs.documents.empty();
}

RecordedDocuments read_records() {
  RecordedDocuments recorded{};
  g_tests.check(engine::tools::read_recorded_documents(
                    kSource.c_str(), kMesh.c_str(), &recorded),
                "the records read");
  return recorded;
}

/// What a stamp holding `text` records, by the documents' names.
std::string read_names(const std::string &text) {
  put(kMesh + ".cookstamp", text);
  const RecordedDocuments recorded = read_records();
  std::string names{};
  for (const RecordedDocument &document : recorded.documents) {
    names += fs::path(document.path).filename().string() + " ";
  }
  for (const BlockedDocument &document : recorded.blocked) {
    names += "blocked:" + fs::path(document.path).filename().string() + " ";
  }
  return names;
}

void check_reading_a_stamp() {
  start_over();
  const RecordedDocuments none = read_records();
  g_tests.check(none.documents.empty() && none.blocked.empty() &&
                    !none.stamped && !none.unfinished && !none.onlyRenamed,
                "no stamp records no document");
  g_tests.check((none.source.guid == guid_of(kSourceGuid)) &&
                    (none.source.base == "cart"),
                "whose documents are meant is known all the same");
  g_tests.check(read_names("").empty() && read_names("SCHEMA 5\n").empty(),
                "nor does an empty one");

  const std::string mesh = record_line("OUTPUT", "mesh", "cart.mesh");
  const std::string red = record_line("OUTPUT", kLast, "cart.Red.mat");
  const std::string prefab = record_line("OUTPUT", kLast, "cart.prefab");
  const std::string wood = "BLOCKED " + kOwnGuid + " cart.Wood.mat\n";
  g_tests.check(read_names("SCHEMA 5\n" + red) == "cart.Red.mat ", "one");
  g_tests.check(
      read_names("SCHEMA 5\n" + mesh + red +
                 record_line("OUTPUT", "png", ".thumbnails/cart.mesh.png") +
                 prefab + wood) ==
          "cart.Red.mat cart.prefab blocked:cart.Wood.mat ",
      "several, and neither the mesh nor its picture");
  const RecordedDocuments recorded = read_records();
  g_tests.check((recorded.documents.size() == 2U) &&
                    (recorded.documents[0].path == normalized_os_path(kRed)) &&
                    (recorded.documents[0].origin == origin_of(kRed)) &&
                    (recorded.documents[0].made == hash_of(kLast)) &&
                    recorded.documents[0].journaled.empty(),
                "each by its path beside the stamp and its recorded hash");
  g_tests.check((recorded.blocked.size() == 1U) &&
                    (recorded.blocked[0].path == normalized_os_path(kWood)) &&
                    (recorded.blocked[0].guid == guid_of(kOwnGuid)),
                "and a blocked one by the identity that has its path");
  g_tests.check(read_names(crlf("SCHEMA 5\n" + red + wood)) ==
                    "cart.Red.mat blocked:cart.Wood.mat ",
                "a stamp a checkout gave CR LF line ends reads the same");

  g_tests.check((read_names("SCHEMA 4\n" + red) == "cart.Red.mat ") &&
                    (read_names("SCHEMA 99\n" + red) == "cart.Red.mat "),
                "a schema this build's cook replaces is read");
  g_tests.check(read_names("SCHEMA 3\n" + red).empty() &&
                    read_names(red).empty() &&
                    read_names("SCHEMA nonsense\n" + red).empty(),
                "one whose paths are not the stamp's own is not");

  g_tests.check(
      read_names("SCHEMA 5\nOUTPUT nonsense\nOUTPUT 0123 cart.a.mat\n"
                 "OUTPUT 000000000000000g cart.b.mat\n"
                 "OUTPUT 0000000000000001cart.c.mat\n"
                 "OUTPUT 0000000000000001 \nOUTPUT 0000000000000001\n"
                 "OUTPUT 0000000000000001 ../cart.d.mat\n"
                 "OUTPUT 0000000000000001 /cart.e.mat\n"
                 "OUTPUT 0000000000000001 C:/cart.f.mat\n"
                 "BLOCKED \nBLOCKED cart.prefab\nBLOCKED nonsense cart.prefab\n"
                 "BLOCKED " +
                 kOwnGuid + " ../cart.prefab\nBLOCKED " + kOwnGuid +
                 " cart.mesh\n" + red) == "cart.Red.mat ",
      "a malformed line, or one that leaves the folder, is skipped");
}

/// The journal adds what a cook that stopped had written, or was about to,
/// to what the stamp says.
void check_reading_a_journal() {
  start_over();
  const std::string journal = engine::tools::cook_journal_path(kMesh);
  put(journal,
      "# a cook stopped\n" + record_line("WROTE", kNow, "cart.Red.mat") +
          record_line("WROTE", kNow, "cart.Red.mat") +
          record_line("WROTE", kNow, "../cart.Wood.mat") + "WROTE nonsense\n");
  RecordedDocuments recorded = read_records();
  g_tests.check(!recorded.stamped && recorded.unfinished &&
                    (recorded.documents.size() == 1U) &&
                    !recorded.documents[0].made.has_value() &&
                    (recorded.documents[0].journaled ==
                     std::vector<std::uint64_t>{hash_of(kNow)}),
                "a first cook that stopped left no stamp");
  g_tests.check(engine::tools::documents_need_cook(recorded),
                "and is cooked again");
  put(kRed, kAuthored);
  write_sidecar(kRed, kOwnGuid);
  g_tests.check(read_records().documents.empty(),
                "a file with a .meta where it was about to write is no "
                "document of it");
  put(kMesh + ".cookstamp",
      "SCHEMA 5\n" + record_line("OUTPUT", kLast, "cart.Red.mat"));
  recorded = read_records();
  g_tests.check(recorded.stamped && recorded.unfinished &&
                    (recorded.documents.size() == 1U) &&
                    (recorded.documents[0].made == hash_of(kLast)) &&
                    (recorded.documents[0].journaled ==
                     std::vector<std::uint64_t>{hash_of(kNow)}),
                "one after it leaves what the stamp says beside its own");

  engine::tools::remove_cook_journal(kMesh.c_str());
  recorded = read_records();
  g_tests.check(!is_there(journal) && !recorded.unfinished &&
                    !engine::tools::documents_need_cook(recorded),
                "a cook that finished has none");

  // Whether the author changed a document cannot be told then.
  for (const std::string &path : {kMesh + ".cookstamp", journal}) {
    start_over();
    std::error_code ec{};
    fs::create_directory(path, ec);
    g_tests.check(!engine::tools::read_recorded_documents(
                      kSource.c_str(), kMesh.c_str(), &recorded),
                  "a record that is there and cannot be read is refused");
  }
}

void check_telling_a_change() {
  start_over();
  const RecordedDocument red = record_of(kRed, {kLast});
  g_tests.check(!engine::tools::document_was_changed(red),
                "a file that is gone was not changed");
  // As a cook wrote it before there was a mark, and as the editor saves a
  // prefab without a change.
  for (const std::string &bytes : {kLast, crlf(kLast)}) {
    put(kRed, bytes);
    g_tests.check(!engine::tools::document_was_changed(red),
                  "what the stamp says is unchanged, whatever its line ends");
  }
  for (const std::string &text : {kLast, kNow}) {
    put(kRed, marked(text));
    g_tests.check(!engine::tools::document_was_changed(red),
                  "so is a file whose mark holds, whatever the stamp says");
  }
  for (const std::string &bytes :
       {kAuthored, kNow, kLast + "\r", std::string{},
        marked(kLast, kWood) + "\n", marked(kNow, kWood)}) {
    put(kRed, bytes);
    g_tests.check(engine::tools::document_was_changed(red),
                  "any other text is a change, another document's too");
  }
  std::string edited = marked(kLast);
  edited.replace(edited.find("0.75"), 4U, "0.70");
  put(kRed, edited);
  g_tests.check(engine::tools::document_was_changed(red),
                "and a change that left the mark in the file");
  put(kRed, kNow);
  g_tests.check(
      !engine::tools::document_was_changed(record_of(kRed, {kLast, kNow})),
      "what a cook that stopped made is a cook's too");
  std::error_code ec{};
  fs::remove(kRed, ec);
  fs::create_directory(kRed, ec);
  g_tests.check(engine::tools::document_was_changed(red),
                "what cannot be read is not shown to be a cook's");
}

/// The files a cook gives its document: none, a cook's own, and its own as
/// it is now; nothing is written yet.
void check_cooked() {
  start_over();
  const Outcome absent = add_red(nothing_recorded());
  g_tests.check((absent.outcome == DocumentOutcome::Cooked) &&
                    lists_red(absent.outputs, true) && !is_there(kRed),
                "a document with no file is to be written");

  for (const std::string &bytes :
       {kLast, crlf(kLast), marked(kLast), marked(kAuthored)}) {
    put(kRed, bytes);
    const Outcome unchanged = add_red(recorded_red({kLast}));
    g_tests.check((unchanged.outcome == DocumentOutcome::Cooked) &&
                      lists_red(unchanged.outputs, true) &&
                      (bytes_of(kRed) == bytes),
                  "a cook's own is to be replaced");
  }
  put(kRed, "stopped");
  g_tests.check(
      lists_red(add_red(recorded_red({kLast, "stopped"})).outputs, true),
      "so is that of a cook that stopped");
  for (const std::string &bytes : {marked(kLast), marked(kAuthored)}) {
    put(kRed, bytes);
    const Outcome found = add_red(nothing_recorded());
    g_tests.check((found.outcome == DocumentOutcome::Cooked) &&
                      lists_red(found.outputs, true),
                  "and one no stamp lists");
  }

  for (const std::string &bytes : {kNow, crlf(kNow)}) {
    put(kRed, bytes);
    const Outcome unmarked = add_red(nothing_recorded());
    g_tests.check((unmarked.outcome == DocumentOutcome::Cooked) &&
                      lists_red(unmarked.outputs, true),
                  "a file that holds the document already is given its mark");
  }
  for (const std::string &bytes : {marked(kNow), crlf(marked(kNow))}) {
    put(kRed, bytes);
    const Outcome current = add_red(nothing_recorded());
    g_tests.check((current.outcome == DocumentOutcome::Cooked) &&
                      lists_red(current.outputs, false),
                  "and left alone once it has that");
  }
}

/// The files a cook keeps, whether or not a stamp lists them.
void check_kept() {
  start_over();
  for (const std::string &bytes : {kAuthored, marked(kAuthored, kWood)}) {
    put(kRed, bytes);
    for (const RecordedDocuments &recorded :
         {nothing_recorded(), recorded_red({kLast}), recorded_red({kNow}),
          recorded_red({kLast, "stopped"})}) {
      const Outcome changed = add_red(recorded);
      g_tests.check((changed.outcome == DocumentOutcome::Kept) &&
                        lists_red(changed.outputs, false),
                    "a changed one stays, listed by what the source makes");
    }
  }
  write_sidecar(kRed, kOwnGuid);
  const Outcome listed = add_red(recorded_red({kLast}));
  g_tests.check((listed.outcome == DocumentOutcome::Kept) &&
                    lists_red(listed.outputs, false),
                "and so does one a stamp lists with a .meta");
}

/// An asset of its own at a document's path stays and is no output.
void check_blocked() {
  start_over();
  for (const std::string &bytes : {kAuthored, kNow, marked(kNow)}) {
    put(kRed, bytes);
    for (const std::string &guid : {kOwnGuid, kNilGuid}) {
      if (guid == kNilGuid) {
        put(kRed + ".meta", "not a sidecar");
      } else {
        write_sidecar(kRed, guid);
      }
      const Outcome own = add_red(nothing_recorded());
      g_tests.check((own.outcome == DocumentOutcome::Blocked) &&
                        lists_nothing(own.outputs) &&
                        (own.outputs.blocked.size() == 1U) &&
                        (own.outputs.blocked[0].path == kRed) &&
                        (own.outputs.blocked[0].guid == guid_of(guid)) &&
                        (bytes_of(kRed) == bytes),
                    "whatever it holds, its .meta readable or not");
    }
  }

  RecordedDocuments recorded{};
  g_tests.check(!engine::tools::documents_need_cook(recorded),
                "nothing was blocked");
  const std::string path = normalized_os_path(kRed);
  recorded.blocked.push_back(BlockedDocument{path, guid_of(kNilGuid)});
  g_tests.check(!engine::tools::documents_need_cook(recorded),
                "one whose .meta cannot be read still has the path");
  write_sidecar(kRed, kOwnGuid);
  g_tests.check(engine::tools::documents_need_cook(recorded),
                "repaired, it is to be named by its identity");
  recorded.blocked[0].guid = guid_of(kOwnGuid);
  g_tests.check(!engine::tools::documents_need_cook(recorded),
                "an asset of its own still has the path");
  write_sidecar(kRed, "11111111-6b7e-4a39-9c84-51e2d7f6a803");
  g_tests.check(engine::tools::documents_need_cook(recorded),
                "another asset has it");
  std::error_code ec{};
  fs::remove(kRed + ".meta", ec);
  g_tests.check(engine::tools::documents_need_cook(recorded),
                "it is no asset of its own any more");
  write_sidecar(kRed, kOwnGuid);
  fs::remove(kRed, ec);
  g_tests.check(engine::tools::documents_need_cook(recorded),
                "the path is free");
}

/// The source is cooked again though nothing it reads has changed when a
/// document's file is a cook's, but not the last one's.
void check_needing_a_cook() {
  start_over();
  const RecordedDocuments recorded = recorded_red({kNow});
  const auto needed = [&recorded]() {
    return engine::tools::documents_need_cook(recorded);
  };
  g_tests.check(!needed(), "that a file is gone is for the stamp to notice");
  for (const std::string &bytes : {kNow, marked(kNow), crlf(marked(kNow)),
                                   kAuthored, marked(kAuthored, kWood)}) {
    put(kRed, bytes);
    g_tests.check(!needed(), "nothing is to be done for the last cook's, "
                             "marked or not, or for an author's");
  }
  put(kRed, marked(kLast));
  g_tests.check(needed(), "one of an earlier cook, as a checkout or an undone "
                          "change leaves it, is to be made anew");
}

/// A cook that is about to replace a stamp's outputs says so first, so one
/// that stops at any point after that is run again.
void check_beginning() {
  start_over();
  const std::string journal = engine::tools::cook_journal_path(kMesh);
  g_tests.check(
      (engine::tools::begin_cook_journal(kMesh.c_str(), read_records()) == 0) &&
          !is_there(journal),
      "a first cook has no stamp to mislead");
  put(kRed, kLast);
  put(kWood, kAuthored);
  put(kMesh + ".cookstamp", "SCHEMA 5\n" +
                                record_line("OUTPUT", kLast, "cart.Red.mat") +
                                record_line("OUTPUT", kLast, "cart.Wood.mat"));
  const RecordedDocuments before = read_records();
  g_tests.check(
      !engine::tools::documents_need_cook(before) &&
          (engine::tools::begin_cook_journal(kMesh.c_str(), before) == 0),
      "one after it begins");
  const RecordedDocuments stopped = read_records();
  g_tests.check(
      engine::tools::documents_need_cook(stopped) &&
          (stopped.documents.size() == 2U) &&
          !engine::tools::document_was_changed(stopped.documents[0]) &&
          engine::tools::document_was_changed(stopped.documents[1]),
      "stopped there, it is run again, and knows whose each file is");

  engine::tools::remove_cook_journal(kMesh.c_str());
  std::error_code ec{};
  fs::create_directory(journal, ec);
  g_tests.check(engine::tools::begin_cook_journal(kMesh.c_str(), before) != 0,
                "one that cannot say so does not begin");
}

/// Whether the journal is there after a cook began and its importer failed,
/// the mesh then holding `mesh` where the stamp says "mesh".
bool journal_after_failure(const std::string &mesh) {
  const RecordedDocuments recorded = read_records();
  g_tests.check(engine::tools::begin_cook_journal(kMesh.c_str(), recorded) == 0,
                "the cook begins");
  put(kMesh, mesh);
  engine::tools::settle_failed_cook(kMesh.c_str(), recorded);
  return is_there(engine::tools::cook_journal_path(kMesh));
}

void check_failing() {
  start_over();
  put(kMesh, "mesh");
  put(kRed, kAuthored);
  put(kMesh + ".cookstamp", "SCHEMA 5\n" +
                                record_line("OUTPUT", "mesh", "cart.mesh") +
                                record_line("OUTPUT", kLast, "cart.Red.mat") +
                                record_line("OUTPUT", kLast, "cart.Wood.mat"));
  g_tests.check(!journal_after_failure("mesh"),
                "a cook that failed before it replaced anything leaves the "
                "folder as it was, whatever its author did to the documents");
  g_tests.check(journal_after_failure("another mesh"),
                "one that replaced the mesh is run again");
  g_tests.check(journal_after_failure("mesh"),
                "and stays so until a cook finishes, though one more fails "
                "with the mesh back as it was");
}

/// Adds kNow at each of `paths` for a cook after `recorded`.
CookOutputs add_all(const RecordedDocuments &recorded,
                    const std::vector<std::string> &paths) {
  CookOutputs outputs{};
  DocumentWriter writer(recorded, &outputs);
  for (const std::string &path : paths) {
    static_cast<void>(writer.add(path, kNow.data(), kNow.size(), kWriteFailed));
  }
  return outputs;
}

/// The journal says what each document is to hold before the first is
/// written, and the stamp what it holds until then, so what a cook that
/// stops leaves is a cook's still.
void check_writing() {
  start_over();
  const std::string journal = engine::tools::cook_journal_path(kMesh);
  const RecordedDocuments none = nothing_recorded();
  CookOutputs outputs = add_all(none, {kRed, kWood});
  g_tests.check(
      (engine::tools::write_documents(kMesh.c_str(), none, &outputs) == 0) &&
          (bytes_of(kRed) == marked(kNow)) &&
          (bytes_of(kWood) == marked(kNow, kWood)) && is_there(journal),
      "both are written, and the journal waits for the stamp");
  engine::tools::remove_cook_journal(kMesh.c_str());

  std::error_code ec{};
  const fs::file_time_type old =
      fs::last_write_time(kRed, ec) - std::chrono::hours(1);
  fs::last_write_time(kRed, old, ec);
  const fs::file_time_type before = fs::last_write_time(kRed, ec);
  outputs = add_all(none, {kRed, kWood});
  g_tests.check(
      (engine::tools::write_documents(kMesh.c_str(), none, &outputs) == 0) &&
          (fs::last_write_time(kRed, ec) == before) && !ec &&
          !is_there(journal),
      "nothing to write writes nothing, the journal neither");

  // The second one's folder is not there, so the cook stops between them.
  start_over();
  put(kRed, kLast);
  put(kMesh + ".cookstamp",
      "SCHEMA 5\n" + record_line("OUTPUT", kLast, "cart.Red.mat"));
  const RecordedDocuments recorded = read_records();
  const std::string lost = kDir + "/no_such_folder/cart.Wood.mat";
  outputs = add_all(recorded, {kRed, lost});
  g_tests.check(engine::tools::write_documents(kMesh.c_str(), recorded,
                                               &outputs) == kWriteFailed,
                "a document that cannot be written fails with its own code");
  RecordedDocuments after = read_records();
  g_tests.check((bytes_of(kRed) == marked(kNow)) && after.unfinished &&
                    (after.documents.size() == 2U) &&
                    !engine::tools::document_was_changed(after.documents[0]),
                "the one before it is the cook's, though no stamp says so");
  // The same again, stopped before it wrote the first one.
  put(kRed, kLast);
  after = read_records();
  g_tests.check(!engine::tools::document_was_changed(after.documents[0]),
                "and so is what it was about to replace");

  // The journal's own path is taken, so nothing is written at all.
  start_over();
  put(kRed, kLast);
  fs::create_directory(journal, ec);
  put(journal + "/member", "occupied");
  outputs = add_all(recorded, {kRed});
  g_tests.check((engine::tools::write_documents(kMesh.c_str(), recorded,
                                                &outputs) != 0) &&
                    (bytes_of(kRed) == kLast),
                "without its journal a cook writes no document");
}

/// The names of the files in the scratch folder, sorted.
std::string file_names() {
  std::vector<std::string> names{};
  std::error_code ec{};
  for (fs::directory_iterator it(kDir, ec), end; !ec && (it != end);
       it.increment(ec)) {
    names.push_back(it->path().filename().string());
  }
  std::sort(names.begin(), names.end());
  std::string joined{};
  for (const std::string &name : names) {
    joined += name + " ";
  }
  return joined;
}

/// An author saves a document while the source cooks: after the cook
/// decided to replace it, before it does.
void check_saving_meanwhile() {
  start_over();
  put(kRed, marked(kLast));
  const RecordedDocuments recorded = recorded_red({kLast});
  CookOutputs outputs = add_all(recorded, {kRed, kWood});
  put(kRed, kAuthored);
  put(kWood, kAuthored);
  g_tests.check((engine::tools::write_documents(kMesh.c_str(), recorded,
                                                &outputs) == 0) &&
                    (bytes_of(kRed) == kAuthored) &&
                    (bytes_of(kWood) == kAuthored),
                "what they saved stays, over a cook's file and in a free "
                "place");
  g_tests.check((outputs.documents.size() == 2U) &&
                    !outputs.documents[0].text.has_value() &&
                    !outputs.documents[1].text.has_value() &&
                    (outputs.documents[0].hash == hash_of(kNow)),
                "listed as any the cook kept");
  g_tests.check(file_names() == "cart.Red.mat cart.Wood.mat cart.gltf "
                                "cart.gltf.meta cart.mesh.cookjournal ",
                "and nothing else is left of the cook's");

  // Another cook's work, and a file that is gone, are no author's.
  start_over();
  put(kRed, marked(kLast));
  outputs = add_all(recorded, {kRed, kWood});
  std::error_code ec{};
  fs::remove(kRed, ec);
  put(kWood, marked(kLast, kWood));
  g_tests.check((engine::tools::write_documents(kMesh.c_str(), recorded,
                                                &outputs) == 0) &&
                    (bytes_of(kRed) == marked(kNow)) &&
                    (bytes_of(kWood) == marked(kNow, kWood)),
                "one deleted meanwhile, or cooked, is written");

  start_over();
  outputs = add_all(recorded, {kRed});
  fs::create_directory(kRed, ec);
  g_tests.check((engine::tools::write_documents(kMesh.c_str(), recorded,
                                                &outputs) == kWriteFailed) &&
                    fs::is_directory(kRed, ec),
                "one that cannot be read by now fails the cook");
}

/// What cannot be read, or cannot be marked, fails with nothing listed.
void check_failed() {
  start_over();
  for (const std::string text : {"", "{}", "{\n}\n", "no document"}) {
    CookOutputs outputs{};
    const RecordedDocuments none = nothing_recorded();
    DocumentWriter writer(none, &outputs);
    g_tests.check((writer.add(kRed, text.data(), text.size(), kWriteFailed) ==
                   DocumentOutcome::Failed) &&
                      lists_nothing(outputs),
                  "a text with no place for a mark");
  }
  std::error_code ec{};
  fs::create_directory(kRed, ec);
  const Outcome folder = add_red(recorded_red({kLast}));
  g_tests.check((folder.outcome == DocumentOutcome::Failed) &&
                    lists_nothing(folder.outputs) && fs::is_directory(kRed, ec),
                "a path that is no file");
}

/// The names of the .mat files in the scratch folder, sorted.
std::string material_names() {
  std::vector<std::string> names{};
  std::error_code ec{};
  for (fs::directory_iterator it(kDir, ec), end; !ec && (it != end);
       it.increment(ec)) {
    if (it->path().extension() == ".mat") {
      names.push_back(it->path().filename().string());
    }
  }
  std::sort(names.begin(), names.end());
  std::string joined{};
  for (const std::string &name : names) {
    joined += name + " ";
  }
  return joined;
}

void check_retiring() {
  start_over();
  const std::string gone = kDir + "/cart.Gone.mat";
  const std::string made = kDir + "/cart.Made.mat";
  RecordedDocuments recorded = nothing_recorded();
  for (const std::string &path : {kRed, kWood, gone, made}) {
    recorded.documents.push_back(record_of(path, {kLast}));
  }
  put(kRed, kAuthored);
  put(kWood, kLast);
  put(made, kAuthored);
  CookOutputs outputs{};
  outputs.paths = {kMesh, made};
  g_tests.check(engine::tools::retire_documents(recorded, &outputs) &&
                    (material_names() == "cart.Made.mat cart.Red.mat "),
                "an unchanged one the cook did not make is deleted");
  g_tests.check((outputs.paths.size() == 3U) &&
                    (outputs.paths[2] == normalized_os_path(kRed)) &&
                    (outputs.documents.size() == 1U) &&
                    (outputs.documents[0].path == outputs.paths[2]) &&
                    (outputs.documents[0].hash == hash_of(kLast)) &&
                    !outputs.documents[0].text.has_value(),
                "and only a changed one joins its outputs");
}

/// A document renamed by letter case alone is the same file where the file
/// system folds case, and another one where it does not.
void check_respelled() {
  start_over();
  const std::string respelled = kDir + "/cart.RED.mat";
  put(kRed, kLast);
  const bool folds = is_there(respelled);
  for (const std::string &bytes : {kLast, kAuthored}) {
    start_over();
    put(kRed, bytes);
    const RecordedDocuments recorded = recorded_red({kLast});
    CookOutputs outputs = add_all(recorded, {respelled});
    g_tests.check((engine::tools::write_documents(kMesh.c_str(), recorded,
                                                  &outputs) == 0) &&
                      engine::tools::retire_documents(recorded, &outputs),
                  "it cooks");
    const bool changed = bytes == kAuthored;
    const std::string both = "cart.RED.mat cart.Red.mat ";
    g_tests.check(material_names() ==
                      ((changed && !folds) ? both : "cart.RED.mat "),
                  "the file has the new spelling");
    g_tests.check(
        bytes_of(respelled) ==
            ((changed && folds) ? kAuthored : marked(kNow, respelled)),
        "and is the author's still where it was theirs");
    g_tests.check(outputs.paths.size() == ((changed && !folds) ? 2U : 1U),
                  "one file is one output");
  }
}

/// Which names are one file is the file system's to say, for a letter
/// outside ASCII too; two hard links are two files, and deleting one leaves
/// the other.
void check_naming_one_file() {
  const auto path = [](const std::string &name) {
    return normalized_os_path(kDir + "/" + name);
  };
  const std::string upper = "cart.\xC3\x84hre.mat";
  const std::string lower = "cart.\xC3\xA4hre.mat";
  const std::string other = "cart.\xC3\xB6hre.mat";
  for (const auto &[a, b] :
       {std::pair<std::string, std::string>{"cart.Red.mat", "cart.RED.mat"},
        std::pair<std::string, std::string>{upper, lower},
        std::pair<std::string, std::string>{"cart.Red.mat", "cart.Rad.mat"},
        std::pair<std::string, std::string>{upper, other}}) {
    start_over();
    put(kDir + "/" + a, kLast);
    g_tests.check(
        names_same_file(path(a), path(a)) &&
            (names_same_file(path(a), path(b)) == is_there(kDir + "/" + b)),
        "two names are one file where either opens it");
  }
  std::error_code ec{};
  fs::create_hard_link(kDir + "/" + upper, kDir + "/" + other, ec);
  g_tests.check(ec || (is_there(kDir + "/" + other) &&
                       !names_same_file(path(upper), path(other))),
                "and two entries of one file are not one name");
}

/// A stamp gives back the documents it was written with, and certifies
/// everything but what they hold.
void check_stamp_round_trip() {
  start_over();
  put(kMesh, "mesh");
  put(kRed, kAuthored);
  CookOutputs outputs{};
  outputs.paths = {kMesh, kRed};
  outputs.documents.push_back(
      CookedDocument{kRed, origin_of(kRed), hash_of(kLast), {}, kWriteFailed});
  outputs.blocked.push_back(
      BlockedDocument{kDir + "/cart.prefab", guid_of(kOwnGuid)});
  outputs.blocked.push_back(BlockedDocument{kWood, guid_of(kNilGuid)});
  const std::vector<DependencyDigest> dependencies{};
  const auto stamp = [&dependencies, &outputs]() {
    return write_cook_stamp(kMesh.c_str(), nullptr, 1U, dependencies, 2U, "Any",
                            outputs);
  };
  g_tests.check(stamp(), "the stamp writes");
  const RecordedDocuments recorded = read_records();
  g_tests.check((recorded.documents.size() == 1U) &&
                    (recorded.documents[0].made == hash_of(kLast)) &&
                    (recorded.blocked.size() == 2U) &&
                    (recorded.blocked[0].guid == guid_of(kOwnGuid)) &&
                    (recorded.blocked[1].guid == guid_of(kNilGuid)),
                "it holds the hash given for a document, not the file's");
  const auto recooks = [&dependencies](bool verify) {
    return should_repack(kMesh.c_str(), 1U, dependencies, 2U, "Any", verify);
  };
  g_tests.check(!recooks(false) && !recooks(true),
                "a changed document is no reason to cook");
  put(kMesh, "another mesh");
  g_tests.check(!recooks(false) && recooks(true),
                "a changed mesh is one, verified");
  put(kMesh, "mesh");
  std::error_code ec{};
  fs::remove(kRed, ec);
  g_tests.check(recooks(false), "a document that is gone is one");
  g_tests.check(!stamp(), "and no stamp can be written without it");
}

} // namespace

int main() {
  check_reading_a_stamp();
  check_reading_a_journal();
  check_telling_a_change();
  check_cooked();
  check_kept();
  check_blocked();
  check_needing_a_cook();
  check_beginning();
  check_failing();
  check_writing();
  check_saving_meanwhile();
  check_failed();
  check_retiring();
  check_respelled();
  check_naming_one_file();
  check_stamp_round_trip();
  std::error_code ec{};
  fs::remove_all(kDir, ec);
  return g_tests.finish("cooked documents tests");
}
