// Pins what the outputs a cook stamp lists are called now (#1637): as listed
// beside the output the others are named after, whatever else the stamp holds;
// otherwise by the name of the output the stamp is beside, for a set renamed
// whole, to and from a name that holds a dot or that one of its own parts had,
// each file in the folder the stamp gives it; as listed again for a stamp that
// lists no such output or files of two names; and letter case, which makes two
// names of one only where the file system tells them apart. Pins where each
// output is then: under its new name, or, for one the rename left out, under
// the listed one while no other cook has that; and nowhere when an asset of its
// own has the new name, as a material or a prefab with a .meta is. Pins too
// what the source is called now that the record beside a cooked output names:
// as there, or renamed as the output was when that was named after it, and
// nothing when the output's name does not tell.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <system_error>
#include <utility>

#include "../test_harness.h"
#include "engine/content/cook_stamp_names.h"

namespace {

namespace fs = std::filesystem;
using engine::content::read_stamped_names;
using engine::content::RecordedNames;
using engine::content::source_now;
using engine::content::StampedNames;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "cook_stamp_names_root";

/// The lines of a stamp that lists `names` under `key`.
std::string listing(const char *key, std::initializer_list<const char *> names,
                    const char *lineEnd = "\n") {
  std::string text = std::string("SCHEMA 5") + lineEnd;
  for (const char *name : names) {
    text += std::string(key) + " 00000000000000a1 " + name + lineEnd;
  }
  return text;
}

/// Whether each first name of `pairs`, listed, is the second now.
bool are_now(
    const StampedNames &names,
    std::initializer_list<std::pair<const char *, const char *>> pairs) {
  for (const auto &[listed, now] : pairs) {
    if (names.now(listed) != now) {
      std::printf("%s is now '%s'\n", listed, names.now(listed).c_str());
      return false;
    }
  }
  return true;
}

void test_a_set_as_its_cook_left_it() {
  const std::string text =
      listing("OUTPUT", {"hero.skel", "hero.old.mesh", "hero.mesh",
                         "hero.Red.mat", ".thumbnails/hero.mesh.png"});
  for (const char *output : {"hero.mesh", "models/hero.mesh"}) {
    const StampedNames names(output, text);
    g_tests.check(!names.renamed() &&
                      are_now(names, {{"hero.Red.mat", "hero.Red.mat"},
                                      {"boss.mesh", "boss.mesh"}}),
                  "a stamp beside the output the others are named after lists "
                  "their names");
  }
}

void test_a_set_renamed_whole() {
  // A skeleton and a part come before the mesh they are all named after.
  const std::initializer_list<const char *> listed = {
      "hero.skel",
      "hero.Body.mesh",
      "hero.mesh",
      "hero.walk.anim",
      ".thumbnails/hero.mesh.png",
      "sub/hero.Red.mat"};
  for (const char *key : {"OUTPUT", "ASSET"}) {
    const StampedNames names("models/tank.mesh", listing(key, listed));
    g_tests.check(
        names.renamed() &&
            are_now(names,
                    {{"hero.mesh", "tank.mesh"},
                     {"hero.skel", "tank.skel"},
                     {"hero.Body.mesh", "tank.Body.mesh"},
                     {"hero.walk.anim", "tank.walk.anim"},
                     {".thumbnails/hero.mesh.png", ".thumbnails/tank.mesh.png"},
                     {"sub/hero.Red.mat", "sub/tank.Red.mat"}}),
        "each output has the name of its stamp where it had the first one's");
    g_tests.check(are_now(names, {{"heroic.mesh", ""},
                                  {"boss.mesh", ""},
                                  {"hero", ""},
                                  {"hero.", ""},
                                  {"", ""}}),
                  "and what is not named as they were is none of them");
  }
}

void test_a_name_with_a_dot() {
  g_tests.check(
      are_now(StampedNames("hero.old.mesh",
                           listing("OUTPUT", {"hero.mesh", "hero.Red.mat"})),
              {{"hero.mesh", "hero.old.mesh"},
               {"hero.Red.mat", "hero.old.Red.mat"}}),
      "a set whose name was made longer has the longer one");
  g_tests.check(are_now(StampedNames("hero.mesh",
                                     listing("OUTPUT", {"hero.old.mesh",
                                                        "hero.old.Red.mat"})),
                        {{"hero.old.mesh", "hero.mesh"},
                         {"hero.old.Red.mat", "hero.Red.mat"}}),
                "and one whose name was made shorter the shorter one");
  g_tests.check(
      are_now(StampedNames("hero.old.mesh",
                           listing("OUTPUT", {"hero.old.mesh", "hero.mesh"})),
              {{"hero.mesh", "hero.old.mesh"},
               {"hero.old.mesh", "hero.old.old.mesh"}}),
      "and one that has the name of one of its parts now is not "
      "taken for as it was");
}

void test_the_text_around_the_names() {
  const std::initializer_list<const char *> listed = {"hero.mesh",
                                                      "hero.Red.mat"};
  std::string unended = listing("OUTPUT", listed);
  unended.pop_back();
  const std::string others =
      "DEP_HASH 00000000000000a1 stone.png\n"
      "BLOCKED 3f1c7d52-94ab-4e08-b6d3-58a1c02e7f96 boss.Red.mat\n"
      "OUTPUT 1 a\nOUTPUT\n\n";
  for (const std::string &text :
       {listing("OUTPUT", listed, "\r\n"), unended,
        others + listing("OUTPUT", listed) + others}) {
    g_tests.check(
        are_now(StampedNames("tank.mesh", text),
                {{"hero.mesh", "tank.mesh"}, {"hero.Red.mat", "tank.Red.mat"}}),
        "its line ends, and lines of other things, change nothing");
  }
}

void test_a_stamp_whose_names_stand() {
  const std::pair<const char *, std::string> stamps[] = {
      {"tank.mesh", ""},
      {"tank.mesh", "SCHEMA 5\n"},
      {"tank.mesh", listing("OUTPUT", {"hero.skel", "hero.Red.mat"})},
      {"tank.mesh", listing("OUTPUT", {"hero.mesh", "boss.Red.mat"})},
      {"tank.mesh", listing("OUTPUT", {"sub/hero.mesh"})},
      {"tank.mesh", listing("OUTPUT", {".mesh"})},
      {"hero.anim", listing("OUTPUT", {"hero.c0.anim", "hero.c1.anim"})},
      {"bgfx_shaders", listing("OUTPUT", {"lit.vert.bin", "lit.frag.bin"})},
  };
  for (const auto &[output, text] : stamps) {
    const StampedNames names(output, text);
    g_tests.check(!names.renamed() &&
                      are_now(names, {{"hero.Red.mat", "hero.Red.mat"}}),
                  "without one output of its kind that all are named after, a "
                  "stamp's names are taken as they are");
  }
}

bool write_file(const fs::path &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

/// A folder of files on the disk, gone when the test ends.
struct DiskFolder final {
  fs::path root{kRoot};

  DiskFolder() {
    clear();
    std::error_code ec{};
    fs::create_directories(root, ec);
  }
  DiskFolder(const DiskFolder &) = delete;
  DiskFolder &operator=(const DiskFolder &) = delete;
  ~DiskFolder() { clear(); }

  void clear() const {
    std::error_code ec{};
    fs::remove_all(root, ec);
  }
};

void test_names_that_differ_in_letter_case() {
  const DiskFolder folder{};
  const fs::path output = folder.root / "Hero.mesh";
  const std::string text = listing("OUTPUT", {"hero.mesh", "hero.Red.mat"});
  g_tests.check(StampedNames(output, text).renamed(),
                "of a file that is not there nothing says it is the one "
                "listed");
  if (!write_file(output, "mesh")) {
    g_tests.fail("a file could be written");
    return;
  }
  std::error_code ec{};
  const bool oneFile = fs::exists(folder.root / "hero.mesh", ec);
  g_tests.check(StampedNames(output, text).renamed() == !oneFile,
                "in other letters the name is another one where the file "
                "system says so");
  g_tests.check(write_file(folder.root / "hero.mesh", "another's") &&
                    (StampedNames(output, text).renamed() == !oneFile),
                "whatever has the listed one");
}

void test_the_stamp_on_the_disk() {
  const DiskFolder folder{};
  const fs::path output = folder.root / "tank.mesh";
  g_tests.check(!read_stamped_names(output).renamed(),
                "without a stamp nothing was renamed");
  g_tests.check(write_file(folder.root / "tank.mesh.cookstamp",
                           listing("OUTPUT", {"hero.mesh", "hero.Red.mat"})) &&
                    are_now(read_stamped_names(output),
                            {{"hero.Red.mat", "tank.Red.mat"}}),
                "the stamp beside an output is read");
}

/// Whether what the stamp of tank.mesh lists as each first name of `pairs` is
/// found at the second.
bool are_at(
    const DiskFolder &folder,
    std::initializer_list<std::pair<const char *, const char *>> pairs) {
  const StampedNames names(
      folder.root / "tank.mesh",
      listing("OUTPUT", {"hero.mesh", "hero.Body.mesh", "hero.Red.mat",
                         "hero.prefab", "sub/hero.png"}));
  for (const auto &[listed, path] : pairs) {
    const std::string found = names.find(listed);
    if (found != path) {
      std::printf("%s is at '%s'\n", listed, found.c_str());
      return false;
    }
  }
  return true;
}

void test_where_the_files_of_a_renamed_set_are() {
  const DiskFolder folder{};
  std::error_code ec{};
  fs::create_directories(folder.root / "sub", ec);
  g_tests.check(are_at(folder, {{"hero.mesh", "tank.mesh"},
                                {"hero.Red.mat", "tank.Red.mat"},
                                {"boss.mesh", ""}}),
                "a file that is nowhere is expected under its new name, and "
                "one of another name is none of them");
  for (const char *name : {"tank.mesh", "hero.Body.mesh", "hero.Red.mat",
                           "hero.prefab", "sub/hero.png"}) {
    g_tests.check(write_file(folder.root / name, name),
                  "a file could be written");
  }
  g_tests.check(are_at(folder, {{"hero.mesh", "tank.mesh"},
                                {"hero.Body.mesh", "hero.Body.mesh"},
                                {"hero.Red.mat", "hero.Red.mat"},
                                {"hero.prefab", "hero.prefab"},
                                {"sub/hero.png", "sub/hero.png"}}),
                "what the rename left out is under the name it had");
  g_tests.check(write_file(folder.root / "tank.Body.mesh", "renamed") &&
                    are_at(folder, {{"hero.Body.mesh", "tank.Body.mesh"}}),
                "and not once a file has the new one");
  g_tests.check(write_file(folder.root / "hero.Red.mat.meta", "{}") &&
                    are_at(folder, {{"hero.Red.mat", "tank.Red.mat"},
                                    {"hero.prefab", "hero.prefab"}}),
                "nor is it that when it has an identity of its own");
  for (const char *record : {"hero.mesh.cookstamp", "hero.mesh.cookjournal"}) {
    g_tests.check(write_file(folder.root / record, "") &&
                      are_at(folder, {{"hero.prefab", "tank.prefab"}}) &&
                      fs::remove(folder.root / record, ec) &&
                      are_at(folder, {{"hero.prefab", "hero.prefab"}}),
                  "nor while another cook has the names listed");
  }
}

void test_a_new_name_that_was_taken() {
  const DiskFolder folder{};
  for (const char *name :
       {"tank.prefab", "tank.prefab.meta", "tank.mesh", "tank.mesh.meta"}) {
    g_tests.check(write_file(folder.root / name, name),
                  "a file could be written");
  }
  g_tests.check(
      are_at(folder, {{"hero.prefab", ""}, {"hero.mesh", "tank.mesh"}}),
      "an asset with a .meta is not what was cooked, of a type that "
      "gets one");
  g_tests.check(write_file(folder.root / "hero.prefab", "left") &&
                    are_at(folder, {{"hero.prefab", "hero.prefab"}}),
                "and what was cooked is where it kept away from it");
  std::error_code ec{};
  g_tests.check(fs::remove(folder.root / "tank.prefab", ec) &&
                    fs::remove(folder.root / "hero.prefab", ec) &&
                    are_at(folder, {{"hero.prefab", "tank.prefab"}}),
                "a .meta whose asset is gone takes nothing");
}

void test_finding_what_was_not_renamed() {
  const DiskFolder folder{};
  const std::string text = listing("OUTPUT", {"hero.mesh", "hero.prefab"});
  g_tests.check(write_file(folder.root / "hero.prefab", "own") &&
                    write_file(folder.root / "hero.prefab.meta", "{}"),
                "a file could be written");
  const StampedNames names(folder.root / "hero.mesh", text);
  g_tests.check((names.find("hero.prefab") == "hero.prefab") &&
                    (names.find("hero.gone.mat") == "hero.gone.mat"),
                "a stamp that has its cook's name still is taken at its word");
  // The name became longer: what is hero.old.mesh now was hero.mesh, and the
  // part that was hero.old.mesh is not there.
  const StampedNames longer(folder.root / "hero.old.mesh",
                            listing("OUTPUT", {"hero.mesh", "hero.old.mesh"}));
  g_tests.check(write_file(folder.root / "hero.old.mesh", "mesh") &&
                    (longer.find("hero.mesh") == "hero.old.mesh") &&
                    (longer.find("hero.old.mesh") == "hero.old.old.mesh"),
                "and a file that another of them is now is not one left out");
}

void test_the_source_a_record_names() {
  struct Case final {
    RecordedNames recorded{};
    const char *output = nullptr;
    const char *source = nullptr;
  };
  const Case cases[] = {
      // As the cook left them.
      {{"hero.mesh", "hero.gltf"}, "hero.mesh", "hero.gltf"},
      {{"hero.Body.mesh", "hero.glb"}, "kit/hero.Body.mesh", "hero.glb"},
      // Renamed together, by the mesh and by a part of it.
      {{"hero.mesh", "hero.gltf"}, "kit/tank.mesh", "tank.gltf"},
      {{"hero.Body.mesh", "hero.glb"}, "tank.Body.mesh", "tank.glb"},
      {{"hero.v1.mesh", "hero.v1.gltf"}, "hero.mesh", "hero.gltf"},
      {{"hero.mesh", "hero.gltf"}, "hero.v2.mesh", "hero.v2.gltf"},
      {{"hero.mesh", "hero.gltf"}, "Hero.mesh", "Hero.gltf"},
      {{"hero.mesh", "../models/hero.gltf"},
       "tank.mesh",
       "../models/tank.gltf"},
      // An output that was not named after its source says nothing of it.
      {{"relative.mesh", "hero.gltf"}, "relative.mesh", "hero.gltf"},
      {{"relative.mesh", "hero.gltf"}, "tank.mesh", "hero.gltf"},
      {{"", "hero.gltf"}, "tank.mesh", "hero.gltf"},
      // Nor does a name that has lost what the cook added to the source's.
      {{"hero.Body.mesh", "hero.gltf"}, "tank.mesh", ""},
      {{"hero.Body.mesh", "hero.gltf"}, "Body.mesh", ""},
      {{"hero.mesh", "hero.gltf"}, "tank", ""},
  };
  for (const Case &names : cases) {
    const std::string now = source_now(names.recorded, names.output);
    if (now != names.source) {
      std::printf("beside %s the source is '%s'\n", names.output, now.c_str());
    }
    g_tests.check(now == names.source,
                  "a source renamed with its output is found by the output's "
                  "name, and any other by its own");
  }
}

} // namespace

int main() {
  test_a_set_as_its_cook_left_it();
  test_a_set_renamed_whole();
  test_a_name_with_a_dot();
  test_the_text_around_the_names();
  test_a_stamp_whose_names_stand();
  test_names_that_differ_in_letter_case();
  test_the_stamp_on_the_disk();
  test_where_the_files_of_a_renamed_set_are();
  test_a_new_name_that_was_taken();
  test_finding_what_was_not_renamed();
  test_the_source_a_record_names();
  return g_tests.finish("cook_stamp_names_test");
}
