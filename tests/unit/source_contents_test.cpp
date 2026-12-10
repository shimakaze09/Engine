// Verifies read_source_contents (engine/content/source_contents.h) on
// .cookmeta documents written here:
// - a record of imported and not-imported primitives reads whole, with its
//   omitted count and model prefab;
// - no file is Missing, a .cookmeta without the record NotRecorded, and a
//   document that is not JSON Malformed;
// - each malformed record (not an array, an entry without a mesh index,
//   one with both or neither of output and notImported, an output too
//   long to hold whole, a list longer than the cap, an omitted count that
//   is not a number) is Malformed and lists nothing;
// - a mesh name longer than the inspector shows is cut, not refused.

#include "engine/content/source_contents.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "engine/core/logging.h"

#include "../test_harness.h"

namespace {

namespace content = engine::content;
using State = content::SourceContents::State;

engine::tests::TestContext g_tests;
std::filesystem::path g_dir{};

std::string path_of(const char *name) {
  return (g_dir / name).string();
}

bool write_file(const char *name, const std::string &text) {
  FILE *file = nullptr;
#ifdef _WIN32
  if ((fopen_s(&file, path_of(name).c_str(), "wb") != 0) ||
      (file == nullptr)) {
    return false;
  }
#else
  file = std::fopen(path_of(name).c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
#endif
  const bool ok =
      std::fwrite(text.data(), 1U, text.size(), file) == text.size();
  return (std::fclose(file) == 0) && ok;
}

/// A .cookmeta whose record is `record` (the members after the list's
/// key, or nothing for no record).
std::string cookmeta(const std::string &record) {
  return "{\"schemaVersion\":2,\"typeTag\":\"mesh\"" +
         (record.empty() ? std::string() : "," + record) + "}";
}

State read(const char *name, content::SourceContents *out) {
  static_cast<void>(content::read_source_contents(path_of(name).c_str(), out));
  return out->state;
}

void check_valid(content::SourceContents *out) {
  g_tests.check(
      write_file("valid.cookmeta",
                 cookmeta("\"sourceContents\":["
                          "{\"mesh\":0,\"name\":\"Body\",\"primitive\":0,"
                          "\"material\":\"Skin\",\"output\":\"hero.mesh\"},"
                          "{\"mesh\":1,\"name\":\"Hat\",\"primitive\":2,"
                          "\"material\":\"Felt\",\"notImported\":\"not "
                          "selected\"}],"
                          "\"sourceContentsOmitted\":3,"
                          "\"modelPrefab\":\"hero.prefab\"")),
      "write the valid record");
  g_tests.check(read("valid.cookmeta", out) == State::Valid,
                "a well-formed record reads as Valid");
  const content::SourceContentsEntry &first = out->entries[0];
  const content::SourceContentsEntry &second = out->entries[1];
  g_tests.check((out->count == 2U) && (out->omitted == 3U) &&
                    (std::string(out->modelPrefab) == "hero.prefab"),
                "it lists both entries, the omitted count and the prefab");
  g_tests.check((first.mesh == 0U) && (first.primitive == 0U) &&
                    (std::string(first.meshName) == "Body") &&
                    (std::string(first.material) == "Skin") &&
                    (std::string(first.output) == "hero.mesh") &&
                    (first.notImported[0] == '\0'),
                "an imported primitive names its cooked file");
  g_tests.check((second.mesh == 1U) && (second.primitive == 2U) &&
                    (std::string(second.meshName) == "Hat") &&
                    (second.output[0] == '\0') &&
                    (std::string(second.notImported) == "not selected"),
                "a primitive left out says why");
}

void check_states(content::SourceContents *out) {
  g_tests.check(read("absent.cookmeta", out) == State::Missing,
                "no .cookmeta reads as Missing");
  g_tests.check(write_file("plain.cookmeta", cookmeta("")) &&
                    (read("plain.cookmeta", out) == State::NotRecorded),
                "a .cookmeta without the record reads as NotRecorded");
  g_tests.check(write_file("broken.cookmeta", "{\"sourceContents\":[") &&
                    (read("broken.cookmeta", out) == State::Malformed),
                "a document that is not JSON reads as Malformed");
}

void check_malformed(content::SourceContents *out) {
  const std::string entry =
      "{\"mesh\":0,\"primitive\":0,\"output\":\"a.mesh\"}";
  std::string tooMany = "\"sourceContents\":[";
  for (std::size_t i = 0U; i <= content::kMaxSourceContentsEntries; ++i) {
    tooMany += ((i == 0U) ? "" : ",") + entry;
  }
  tooMany += "]";
  const std::string longPath(content::kSourceContentsPathBytes, 'p');
  const std::string cases[] = {
      "\"sourceContents\":{}",
      "\"sourceContents\":[{\"primitive\":0,\"output\":\"a.mesh\"}]",
      "\"sourceContents\":[{\"mesh\":0,\"primitive\":0,\"output\":\"a.mesh\","
      "\"notImported\":\"x\"}]",
      "\"sourceContents\":[{\"mesh\":0,\"primitive\":0}]",
      "\"sourceContents\":[{\"mesh\":0,\"primitive\":0,\"output\":\"" +
          longPath + "\"}]",
      tooMany,
      "\"sourceContents\":[" + entry + "],\"sourceContentsOmitted\":\"x\"",
  };
  for (const std::string &record : cases) {
    g_tests.check(write_file("bad.cookmeta", cookmeta(record)) &&
                      (read("bad.cookmeta", out) == State::Malformed) &&
                      (out->count == 0U),
                  "a malformed record is refused and lists nothing");
  }
}

void check_long_name(content::SourceContents *out) {
  const std::string longName(content::kSourceContentsNameBytes * 2U, 'n');
  g_tests.check(
      write_file("long.cookmeta",
                 cookmeta("\"sourceContents\":[{\"mesh\":0,\"name\":\"" +
                          longName +
                          "\",\"primitive\":0,\"output\":\"a.mesh\"}]")) &&
          (read("long.cookmeta", out) == State::Valid) &&
          (std::string(out->entries[0].meshName) ==
           longName.substr(0U, content::kSourceContentsNameBytes - 1U)),
      "a long mesh name is cut to what the inspector shows");
}

} // namespace

int main() {
  std::error_code ec{};
  g_dir = std::filesystem::current_path(ec) / "source_contents_test";
  std::filesystem::remove_all(g_dir, ec);
  std::filesystem::create_directories(g_dir, ec);
  std::unique_ptr<content::SourceContents> out(
      new (std::nothrow) content::SourceContents());
  if (ec || (out == nullptr) || !engine::core::initialize_logging()) {
    return 1;
  }
  check_valid(out.get());
  check_states(out.get());
  check_malformed(out.get());
  check_long_name(out.get());
  engine::core::shutdown_logging();
  std::filesystem::remove_all(g_dir, ec);
  return g_tests.finish("source_contents");
}
