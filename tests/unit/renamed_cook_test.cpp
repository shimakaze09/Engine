// Verifies what the asset packer makes of a cooked set that was renamed whole
// outside the engine, whose stamp still has the names its files had (#1637):
// its outputs, their identities, its documents and what a cook that did not
// finish wrote of them are read by the names they have now; it is cooked
// again, as current as it is, and is then up to date; what its next cook no
// longer makes is deleted only where the file still holds what was cooked;
// an asset of the author's own at one of the new names is none of its
// outputs, and one of its files the rename left under its old name is, which
// that cook brings along, or else is refused; and the files that have its old
// names, another model's by now, are neither read, renamed nor deleted for it.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "cooked_documents.h"
#include "engine/content/asset_identity.h"
#include "engine/content/document_mark.h"
#include "engine/core/hash.h"
#include "packer_shared.h"

#include "../model_files.h"
#include "../test_harness.h"

#ifdef _WIN32
#include <share.h>
#endif

namespace {

namespace fs = std::filesystem;
using engine::content::document_content_hash;
using engine::tools::document_was_changed;
using engine::tools::RecordedDocument;
using engine::tools::RecordedDocuments;

engine::tests::TestContext g_tests{};

const std::string kDir = "renamed_cook_test_dir";
const std::string kSourceGuid = "3c9e7a10-5b2d-4f6e-8a1c-7d4b2e9f0a61";
const std::string kOwnGuid = "0f1d5c2a-6b7e-4a39-9c84-51e2d7f6a803";
constexpr const char *kPlatform = "TestPlat";
constexpr std::uint64_t kSourceHash = 0x1122334455667788ULL;
constexpr std::uint64_t kSettings = 0x99AABBCCDDEEFF00ULL;
const std::string kCooked = "{\n  \"roughness\": 0.5\n}\n";
const std::string kAuthored = "{\n  \"roughness\": 0.25\n}\n";

std::string in_dir(const std::string &name) { return kDir + "/" + name; }

bool put(const std::string &name, const std::string &bytes) {
  std::ofstream out(in_dir(name), std::ios::binary);
  out << bytes;
  out.close();
  return out.good();
}

bool is_there(const std::string &name) {
  std::error_code ec{};
  return fs::exists(in_dir(name), ec);
}

engine::core::AssetGuid guid_of(const std::string &text) {
  engine::core::AssetGuid guid{};
  static_cast<void>(engine::content::parse_asset_guid(text.c_str(), &guid));
  return guid;
}

/// Writes the stamp of a cook of the model `stem`.gltf, which made its mesh,
/// its skeleton and the material Red, and left Wood to an asset of its own.
bool stamp(const std::string &stem) {
  const std::string model = in_dir(stem + ".gltf");
  const std::string mesh = in_dir(stem + ".mesh");
  const std::string red = in_dir(stem + ".Red.mat");
  const CookSource source{model.c_str(), guid_of(kSourceGuid)};
  CookOutputs outputs{{in_dir(stem + ".skel"), mesh, red}, {}, {}};
  outputs.documents.push_back(CookedDocument{
      red, engine::content::document_origin({source.guid, stem}, red),
      document_content_hash(kCooked), std::nullopt, 0});
  outputs.blocked.push_back(
      BlockedDocument{in_dir(stem + ".Wood.mat"), guid_of(kOwnGuid)});
  return write_cook_stamp(mesh.c_str(), &source, kSourceHash, {}, kSettings,
                          kPlatform, outputs);
}

/// A folder that holds the cooked model cart.gltf and nothing else.
bool start_over() {
  std::error_code ec{};
  fs::remove_all(kDir, ec);
  fs::create_directories(kDir, ec);
  const std::optional<std::string> red = engine::content::marked_document(
      kCooked, engine::content::document_origin({guid_of(kSourceGuid), "cart"},
                                                in_dir("cart.Red.mat")));
  const bool written =
      red.has_value() && put("cart.gltf", "a model") &&
      put("cart.gltf.meta",
          "{\"schemaVersion\":1,\"guid\":\"" + kSourceGuid + "\"}\n") &&
      put("cart.mesh", "mesh") && put("cart.skel", "skeleton") &&
      put("cart.Red.mat", *red) && stamp("cart");
  g_tests.check(written, "a cooked model can be written");
  return written;
}

/// start_over, then all of it renamed.
bool start_renamed(const std::string &to) {
  const bool renamed =
      start_over() && engine::tests::rename_files_named_after(kDir, "cart", to);
  g_tests.check(renamed, "and renamed");
  return renamed;
}

bool needs_cook(const std::string &stem) {
  return should_repack(in_dir(stem + ".mesh").c_str(), kSourceHash, {},
                       kSettings, kPlatform, true);
}

std::vector<OutputRecord> stamped_outputs(const std::string &stem) {
  std::uint64_t sourceHash = 0U;
  std::vector<DependencyDigest> dependencies{};
  std::vector<OutputRecord> outputs{};
  g_tests.check(read_cook_stamp(in_dir(stem + ".mesh").c_str(), &sourceHash,
                                &dependencies, nullptr, nullptr, &outputs,
                                nullptr, nullptr),
                "the stamp reads");
  return outputs;
}

RecordedDocuments recorded_documents(const std::string &stem) {
  RecordedDocuments recorded{};
  g_tests.check(engine::tools::read_recorded_documents(
                    in_dir(stem + ".gltf").c_str(),
                    in_dir(stem + ".mesh").c_str(), &recorded),
                "the records read");
  return recorded;
}

/// start_renamed("tank"), but for its file cart.`left`, which kept its name.
bool start_with_one_left(const std::string &left) {
  if (!start_renamed("tank")) {
    return false;
  }
  std::error_code ec{};
  fs::rename(in_dir("tank." + left), in_dir("cart." + left), ec);
  g_tests.check(!ec, "all but one of its files");
  return !ec;
}

/// What the file `name` holds; empty when it is not there.
std::string held(const std::string &name) {
  std::ifstream in(in_dir(name), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

/// A sidecar that makes the file beside it an asset of its author's own.
const std::string kOwnMeta =
    "{\"schemaVersion\":1,\"guid\":\"" + kOwnGuid + "\"}\n";

bool brings_left_behind() {
  return bring_left_behind(in_dir("tank.mesh").c_str());
}

/// Whether a path the packer reads is that of the file `name` in the folder.
bool is_file(const std::string &path, const std::string &name) {
  return normalized_os_path(path) == normalized_os_path(in_dir(name));
}

/// To a name that holds the first one and a dot too, which its outputs could
/// be named after as well.
void check_reading_the_stamp() {
  for (const std::string to : {"tank", "cart.old"}) {
    if (!start_renamed(to)) {
      return;
    }
    const std::vector<OutputRecord> outputs = stamped_outputs(to);
    g_tests.check(
        (outputs.size() == 3U) && is_file(outputs[0].path, to + ".skel") &&
            is_file(outputs[1].path, to + ".mesh") &&
            is_file(outputs[2].path, to + ".Red.mat") && outputs[2].document &&
            stamped_outputs_hold(in_dir(to + ".mesh").c_str()),
        "each output has its new name");
    const CookSource source{"any/name.gltf", guid_of(kSourceGuid)};
    g_tests.check(cooked_outputs_stem(source, in_dir(to + ".mesh").c_str()) ==
                      to,
                  "and is named after all of the mesh's");
  }
}

void check_cooking_again() {
  if (!start_over()) {
    return;
  }
  g_tests.check(!needs_cook("cart"), "as cooked, the set is up to date");
  g_tests.check(engine::tests::rename_files_named_after(kDir, "cart", "tank") &&
                    needs_cook("tank"),
                "renamed, it is not, though every file is as it was");
  g_tests.check(stamp("tank") && !needs_cook("tank"),
                "and is once a cook has written its stamp again");
}

/// Another model has the old names, one of its files the very bytes that the
/// renamed one's had.
void check_stale_outputs() {
  if (!start_renamed("tank") || !put("cart.mesh", "another mesh") ||
      !put("cart.skel", "skeleton") || !put("cart.Red.mat", kAuthored)) {
    g_tests.fail("another model's files could be written");
    return;
  }
  const std::string mesh = in_dir("tank.mesh");
  g_tests.check(remove_stale_outputs(mesh.c_str(), {mesh}) &&
                    !is_there("tank.skel") && is_there("tank.mesh") &&
                    is_there("tank.Red.mat"),
                "what the next cook does not make goes, a document aside");
  g_tests.check(is_there("cart.mesh") && is_there("cart.skel") &&
                    is_there("cart.Red.mat"),
                "and nothing that has the names it had");
  g_tests.check(put("tank.skel", "from elsewhere") &&
                    remove_stale_outputs(mesh.c_str(), {mesh}) &&
                    is_there("tank.skel"),
                "a file its cook did not write stays");
}

void check_documents() {
  if (!start_renamed("tank") || !put("cart.Red.mat", kAuthored)) {
    g_tests.fail("another model's document could be written");
    return;
  }
  const RecordedDocuments recorded = recorded_documents("tank");
  if ((recorded.documents.size() != 1U) || (recorded.blocked.size() != 1U)) {
    g_tests.fail("the stamp gives one document, and one that is blocked");
    return;
  }
  const RecordedDocument &red = recorded.documents[0];
  g_tests.check(is_file(red.path, "tank.Red.mat") &&
                    (red.made == document_content_hash(kCooked)) &&
                    is_file(recorded.blocked[0].path, "tank.Wood.mat"),
                "both by the names they have now");
  g_tests.check(!document_was_changed(red),
                "the document is known for the cook's");
  g_tests.check(put("tank.Red.mat", kAuthored) && document_was_changed(red),
                "until its author changes it");
}

/// Its author has a material called as the renamed set's Red is now: whoever
/// renames the files leaves it, and Red is deleted or keeps its old name.
void check_an_own_asset_at_a_new_name() {
  if (!start_renamed("tank") || !put("tank.Red.mat", kAuthored) ||
      !put("tank.Red.mat.meta", kOwnMeta)) {
    g_tests.fail("an asset of the author's own could be written");
    return;
  }
  const std::vector<OutputRecord> outputs = stamped_outputs("tank");
  g_tests.check((outputs.size() == 2U) &&
                    is_file(outputs[0].path, "tank.skel") &&
                    is_file(outputs[1].path, "tank.mesh"),
                "an asset of its own at a new name is none of the outputs");
  g_tests.check(recorded_documents("tank").documents.empty(),
                "nor a document the cook made");
  g_tests.check(put("cart.Red.mat", kAuthored) && brings_left_behind() &&
                    (held("cart.Red.mat") == kAuthored) &&
                    is_there("tank.Red.mat.meta"),
                "and the set's own, left behind, does not take its place");
  g_tests.check(recorded_documents("tank").documents.empty(),
                "nor is it read under the name it has");
}

/// The rename left one of the files out.
void check_what_was_left_behind() {
  if (!start_with_one_left("Red.mat") || !put("cart.Red.mat", kAuthored)) {
    g_tests.fail("the author could change a material");
    return;
  }
  const std::vector<OutputRecord> outputs = stamped_outputs("tank");
  g_tests.check(
      (outputs.size() == 3U) && is_file(outputs[2].path, "cart.Red.mat") &&
          is_file(outputs[2].renamedPath, "tank.Red.mat") &&
          outputs[0].renamedPath.empty() && outputs[1].renamedPath.empty(),
      "an output left behind is read where it is");
  g_tests.check(brings_left_behind() && !is_there("cart.Red.mat") &&
                    (held("tank.Red.mat") == kAuthored),
                "and brought along, though its author changed it");
  const RecordedDocuments recorded = recorded_documents("tank");
  g_tests.check((recorded.documents.size() == 1U) &&
                    is_file(recorded.documents[0].path, "tank.Red.mat") &&
                    document_was_changed(recorded.documents[0]),
                "to be known for a document its author changed");

  g_tests.check(start_with_one_left("skel") && brings_left_behind() &&
                    !is_there("cart.skel") && (held("tank.skel") == "skeleton"),
                "so is an output that is no document");
  g_tests.check(start_with_one_left("skel") &&
                    put("cart.skel", "from elsewhere") &&
                    brings_left_behind() && !is_there("tank.skel") &&
                    (held("cart.skel") == "from elsewhere"),
                "but no file that its cook did not write");
}

/// What keeps a file that has an old name where it is.
void check_what_is_not_brought_along() {
  g_tests.check(start_with_one_left("Red.mat") &&
                    put("tank.Red.mat.meta", kOwnMeta) &&
                    brings_left_behind() && is_there("cart.Red.mat") &&
                    !is_there("tank.Red.mat"),
                "a sidecar at the new name, which would make it another asset");
  g_tests.check(start_with_one_left("Red.mat") &&
                    put("cart.Red.mat.meta", kOwnMeta) &&
                    brings_left_behind() && is_there("cart.Red.mat") &&
                    !is_there("tank.Red.mat"),
                "one beside it, which says that it is one");
  for (const char *record : {".cookstamp", ".cookjournal"}) {
    g_tests.check(start_with_one_left("skel") &&
                      put("cart.mesh" + std::string(record), "") &&
                      brings_left_behind() && is_there("cart.skel") &&
                      !is_there("tank.skel"),
                  "another cook that has the old names");
  }
  g_tests.check(start_over() &&
                    bring_left_behind(in_dir("cart.mesh").c_str()) &&
                    is_there("cart.Red.mat") &&
                    bring_left_behind(in_dir("none.mesh").c_str()),
                "and nothing is renamed of a set that was not, or of none");
}

/// Windows renames no file that another program has open.
void check_what_cannot_be_brought_along() {
#ifdef _WIN32
  if (!start_with_one_left("Red.mat") || !put("cart.Red.mat", kAuthored)) {
    g_tests.fail("the author could change a material");
    return;
  }
  std::FILE *open = _fsopen(in_dir("cart.Red.mat").c_str(), "rb", _SH_DENYNO);
  if (open == nullptr) {
    g_tests.fail("another program could open it");
    return;
  }
  g_tests.check(!brings_left_behind(),
                "a file that cannot get its new name is a failure");
  std::fclose(open);
  g_tests.check((held("cart.Red.mat") == kAuthored) &&
                    !is_there("tank.Red.mat"),
                "which leaves it as it was");
  g_tests.check(brings_left_behind() && !is_there("cart.Red.mat") &&
                    (held("tank.Red.mat") == kAuthored),
                "for the next cook to bring along");
#endif
}

std::string wrote(const std::string &text, const std::string &name) {
  return std::string("WROTE ") +
         engine::core::hex_u64(document_content_hash(text)).text + " " + name +
         "\n";
}

/// The journal of a cook that did not finish before the rename came along with
/// the set, or one that did not since has the new names.
void check_the_journal() {
  if (!start_renamed("tank")) {
    return;
  }
  for (const char *name : {"cart.Red.mat", "tank.Red.mat"}) {
    g_tests.check(put("tank.mesh.cookjournal", wrote(kAuthored, name)),
                  "a cook stops before it has written its stamp");
    const RecordedDocuments recorded = recorded_documents("tank");
    g_tests.check(
        recorded.unfinished && (recorded.documents.size() == 1U) &&
            is_file(recorded.documents[0].path, "tank.Red.mat") &&
            (recorded.documents[0].journaled ==
             std::vector<std::uint64_t>{document_content_hash(kAuthored)}),
        "what it wrote is known by either name");
  }
  std::error_code ec{};
  g_tests.check(
      put("tank.mesh.cookjournal", wrote(kAuthored, "cart.Red.mat") +
                                       wrote(kAuthored, "tank.Blue.mat")) &&
          fs::remove(in_dir("tank.mesh.cookstamp"), ec),
      "without a stamp nothing says what the names were");
  const RecordedDocuments recorded = recorded_documents("tank");
  g_tests.check(
      (recorded.documents.size() == 1U) &&
          is_file(recorded.documents[0].path, "tank.Blue.mat"),
      "and a file named after another model is not taken for its own");
}

} // namespace

int main() {
  check_reading_the_stamp();
  check_cooking_again();
  check_stale_outputs();
  check_documents();
  check_an_own_asset_at_a_new_name();
  check_what_was_left_behind();
  check_what_is_not_brought_along();
  check_what_cannot_be_brought_along();
  check_the_journal();
  std::error_code ec{};
  fs::remove_all(kDir, ec);
  return g_tests.finish("renamed cook tests");
}
