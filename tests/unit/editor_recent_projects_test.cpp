// Verifies what the project hub says of a recent project: the initials its
// badge shows, in Latin and in Chinese; how long ago it was opened, at each
// step from "Just now" to a date; and the folder a new project is suggested
// in, which passes over the editor's own sample and a folder that is gone
// and ends at the user's documents.

#include "../test_harness.h"
#include "editor_recent_projects.h"
#include "engine/core/local_time.h"
#include "engine/core/platform.h"

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>

namespace {

namespace fs = std::filesystem;
using namespace engine::editor;
using engine::tests::TestContext;

std::string initials(const char *name) {
  char out[16] = "unset";
  project_initials(name, out, sizeof(out));
  return out;
}

void check_initials(TestContext &t) {
  t.check(initials("Space Shooter") == "SS", "two words give two letters");
  t.check(initials("coin_run") == "CR",
          "'_' splits words, and both are raised");
  t.check(initials("Night-Market Tycoon") == "NM",
          "'-' splits too, and a third word adds nothing");
  t.check(initials("island") == "I", "one word gives one letter");
  t.check(initials("  spaced  out ") == "SO", "the splits around words go");
  // "My game" in Chinese, one word, and "my" before "project" in Chinese.
  t.check(initials("\xE6\x88\x91\xE7\x9A\x84\xE6\xB8\xB8\xE6\x88\x8F") ==
              "\xE6\x88\x91",
          "a Chinese name gives its first character whole");
  t.check(initials("my \xE9\xA1\xB9\xE7\x9B\xAE") == "M\xE9\xA1\xB9",
          "beside a Latin one too");
  t.check(initials("").empty() && initials(nullptr).empty() &&
              initials(" -_ ").empty(),
          "a name with no letters gives none");
  t.check(initials("\xFF\xFE").empty(), "nor does one that is not UTF-8");

  char small[4] = "xyz";
  project_initials("\xE9\xA1\xB9 \xE7\x9B\xAE", small, sizeof(small));
  t.check(small[0] == '\0', "initials that do not fit whole are not cut");
}

std::string since(long long seconds) {
  // Any fixed moment serves: the text depends on the difference alone,
  // until it is a date.
  constexpr std::time_t kNow = 1'700'000'000;
  char out[32] = "unset";
  describe_time_since(kNow - static_cast<std::time_t>(seconds), kNow, out,
                      sizeof(out));
  return out;
}

void check_time_since(TestContext &t) {
  struct Case final {
    long long seconds;
    const char *text;
  };
  constexpr Case kCases[] = {
      {0, "Just now"},        {59, "Just now"},        {60, "1 minute ago"},
      {119, "1 minute ago"},  {120, "2 minutes ago"},  {3599, "59 minutes ago"},
      {3600, "1 hour ago"},   {86399, "23 hours ago"}, {86400, "1 day ago"},
      {604799, "6 days ago"}, {-100, "Just now"},
  };
  for (const Case &c : kCases) {
    const std::string text = since(c.seconds);
    char what[96] = {};
    std::snprintf(what, sizeof(what), "%lld seconds ago reads \"%s\"",
                  c.seconds, c.text);
    t.check(text == c.text, what);
  }

  // From a week on, the local date, whose month the C library names the
  // same way.
  constexpr std::time_t kNow = 1'700'000'000;
  constexpr std::time_t kWeekAgo = kNow - 604800;
  const std::tm day = engine::core::local_time(kWeekAgo);
  char month[32] = {};
  std::strftime(month, sizeof(month), "%b %Y", &day);
  char expected[64] = {};
  std::snprintf(expected, sizeof(expected), "%d %s", day.tm_mday, month);
  t.check(since(604800) == expected, "a week ago is a date");

  char unknown[8] = "unset";
  describe_time_since(0, kNow, unknown, sizeof(unknown));
  t.check(unknown[0] == '\0', "a time that is not known says nothing");
}

/// The folder suggested beside `sample`, or "(none)".
std::string suggested(const fs::path &sample) {
  char out[kMaxRecentPathLength] = "unset";
  return suggest_project_location(sample.string().c_str(), out, sizeof(out))
             ? fs::path(out).generic_string()
             : "(none)";
}

/// Puts the project document `name` in the folder `parent` on top of the
/// list, there or not.
void open_project(const fs::path &parent, const char *name) {
  const fs::path document = parent / name / (std::string(name) + ".project");
  recent_list_add(&recent_projects(), document.string().c_str());
}

void check_location(TestContext &t, const fs::path &scratch) {
  char documents[kMaxRecentPathLength] = {};
  const bool hasDocuments =
      engine::core::platform_get_documents_dir(documents, sizeof(documents));
  const std::string fallback =
      hasDocuments ? fs::path(documents).generic_string() : "(none)";
  std::error_code ec{};
  const fs::path work = scratch / "work";
  const fs::path samples = scratch / "samples";
  const fs::path sample = samples / "island";
  fs::create_directories(work / "Game", ec);
  fs::create_directories(sample, ec);

  t.check(suggested(sample) == fallback,
          "with no recent project it is the documents folder");
  open_project(samples, "island");
  t.check(suggested(sample) == fallback,
          "the folder of the editor's own sample is not suggested");
  t.check(suggested("") == samples.generic_string(),
          "unless it is no sample of the editor's");
  open_project(work, "Game");
  open_project(samples, "island");
  t.check(suggested(sample) == work.generic_string(),
          "the project opened before it is taken instead");
  open_project(scratch / "gone", "Lost");
  t.check(suggested(sample) == work.generic_string(),
          "so it is over a project whose folder is gone");
  recent_list_add(&recent_projects(), (work / "Game").string().c_str());
  t.check(suggested(sample) == work.generic_string(),
          "a project listed by its directory is beside it all the same");

  char tiny[2] = "u";
  t.check(!suggest_project_location(sample.string().c_str(), tiny, 1U) &&
              (tiny[0] == '\0'),
          "a folder that does not fit is not cut");
}

} // namespace

int main() {
  TestContext t;
  std::error_code ec{};
  const fs::path scratch =
      fs::temp_directory_path(ec) / "engine_editor_recent_projects_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  if (ec) {
    t.fail("make a scratch folder");
    return t.finish("editor_recent_projects");
  }
  recent_lists_set_directory_override_for_tests(
      (scratch / "store").string().c_str());
  recent_projects_reset();
  check_initials(t);
  check_time_since(t);
  check_location(t, scratch);
  recent_projects_reset();
  recent_lists_set_directory_override_for_tests("");
  fs::remove_all(scratch, ec);
  return t.finish("editor_recent_projects");
}
