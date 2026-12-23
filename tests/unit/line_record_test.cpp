// Pins the record of lines that an editor keeps between sessions (#150): what
// is written is read back, whatever a line holds, under the title and count its
// first line gives; one that is not there has no lines, and one that is damaged
// in any way, cut short, or of another title is told apart from that; and one
// that cannot be written leaves the previous record, or nothing, behind.

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "../test_harness.h"
#include "engine/content/line_record.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests;

constexpr const char *kFolder = "line_record_test";
constexpr const char *kFile = "line_record_test/record.txt";
constexpr const char *kTitle = "test.lines 1";

using Lines = std::vector<std::string>;

bool write_text(const std::string &text) {
  std::ofstream out(kFile, std::ios::binary);
  out << text;
  return out.good();
}

std::string read_text() {
  std::ifstream in(kFile, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

void check_round_trip() {
  g_tests.check(ct::write_line_record(kFile, kTitle, {"a b", "", "c"}) &&
                    (read_text() == "test.lines 1 3\na b\n\nc\n"),
                "the title, how many lines there are, and each of them");
  g_tests.check(ct::read_line_record(kFile, kTitle) == Lines{"a b", "", "c"},
                "are read back, an empty line too");
  const Lines odd = {"test.lines 1 3", " \t", "\xE6\x9C\xA8/\"x\".png", "\r"};
  g_tests.check(ct::write_line_record(kFile, kTitle, odd) &&
                    (ct::read_line_record(kFile, kTitle) == odd),
                "and so is whatever else a line holds");
  g_tests.check(ct::write_line_record(kFile, kTitle, {}) &&
                    (read_text() == "test.lines 1 0\n") &&
                    (ct::read_line_record(kFile, kTitle) == Lines{}),
                "a record of no lines is one too");
}

void check_absent() {
  std::error_code ec{};
  fs::remove(kFile, ec);
  g_tests.check(ct::read_line_record(kFile, kTitle) == Lines{},
                "a record that was never written has no lines");
}

void check_refused(const char *name, const std::string &text) {
  g_tests.check(write_text(text) &&
                    !ct::read_line_record(kFile, kTitle).has_value(),
                name);
}

void check_damaged() {
  g_tests.check(write_text("test.lines 1 2\na\nb\n") &&
                    (ct::read_line_record(kFile, kTitle) == Lines{"a", "b"}),
                "what each refused record is made from is read");
  check_refused("an empty file is no record", "");
  check_refused("one of another title is refused", "test.other 1 2\na\nb\n");
  check_refused("one of another version is", "test.lines 2 2\na\nb\n");
  check_refused("one whose version only starts the same is",
                "test.lines 12 2\na\nb\n");
  check_refused("one that does not count its lines is", "test.lines 1\na\nb\n");
  check_refused("one that counts them in words is", "test.lines 1 two\na\nb\n");
  check_refused("one with a line too few is", "test.lines 1 2\na\n");
  check_refused("one with a line too many is", "test.lines 1 2\na\nb\nc\n");
  check_refused("one that counts less than none is", "test.lines 1 -1\n");
  check_refused("one whose last line was cut is", "test.lines 1 2\na\nb");
  check_refused("one that is only a part of its first line is",
                "test.lines 1 0");
}

void check_not_written() {
  g_tests.check(!ct::write_line_record("line_record_test/none/record.txt",
                                       kTitle, {"a"}) &&
                    !fs::exists("line_record_test/none"),
                "a folder that is not there takes no record");
  std::error_code ec{};
  fs::remove(kFile, ec);
  fs::create_directories(fs::path(kFile) / "in the way", ec);
  g_tests.check(!ec && !ct::write_line_record(kFile, kTitle, {"a"}) &&
                    fs::is_directory(kFile, ec) &&
                    (std::distance(fs::directory_iterator(kFolder, ec),
                                   fs::directory_iterator{}) == 1),
                "one that cannot take its place leaves what is there, and "
                "nothing of its own");
  g_tests.check(!ct::read_line_record(kFile, kTitle).has_value(),
                "and what is there is no record");
}

} // namespace

int main() {
  std::error_code ec{};
  fs::remove_all(kFolder, ec);
  fs::create_directories(kFolder, ec);
  check_round_trip();
  check_absent();
  check_damaged();
  check_not_written();
  fs::remove_all(kFolder, ec);
  return g_tests.finish("line_record_test");
}
