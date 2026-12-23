// Pins how a copy is told from what it was copied of (#1649): an identity stays
// with whichever paths had it, and with the one it moved to when none has it
// any more; every other path that holds it is a copy, and gets back what it
// had before the copy was put over it; an identity that nothing is known of,
// or whose former holder cannot be looked at, tells of no copy.

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <utility>

#include "../test_harness.h"
#include "copied_identities.h"

namespace {

namespace ct = engine::content;

engine::tests::TestContext g_tests;

/// Paths, each with the identity of that number.
using Paths = std::initializer_list<std::pair<const char *, std::uint64_t>>;

ct::KnownIdentities identities(Paths paths) {
  ct::KnownIdentities listed{};
  for (const auto &[path, number] : paths) {
    listed.push_back(
        ct::KnownIdentity{path, ct::AssetGuid{number, number}, 0U});
  }
  ct::sort_known_identities(&listed);
  return listed;
}

/// What is told of `present`: "<path> of <original>" for each copy, with
/// ", was <number>" for one that had an identity, then "? <path>" for each
/// path nothing can be told of yet, all joined by "; ".
std::string told(Paths known, Paths present, Paths unread = {}) {
  const ct::CopiedIdentities found = ct::find_copied_identities(
      identities(known), identities(present), identities(unread));
  std::string text{};
  for (const ct::CopiedIdentity &copy : found.copies) {
    text += (text.empty() ? "" : "; ") + copy.path + " of " + copy.original;
    if (ct::asset_guid_is_valid(copy.former)) {
      text += ", was " + std::to_string(copy.former.low);
    }
  }
  for (const std::string &path : found.untold) {
    text += (text.empty() ? "? " : "; ? ") + path;
  }
  return text;
}

void check(const std::string &text, const char *expected, const char *what) {
  if (text != expected) {
    std::printf("told \"%s\", not \"%s\"\n", text.c_str(), expected);
  }
  g_tests.check(text == expected, what);
}

void check_what_is_no_copy() {
  check(told({}, {}), "", "nothing is no copy");
  check(told({}, {{"a", 1U}, {"b", 1U}}), "",
        "of two that were nowhere before, neither");
  check(told({{"c", 2U}}, {{"a", 1U}, {"b", 1U}, {"c", 2U}}), "",
        "nor when others were");
  check(told({{"a", 1U}, {"b", 1U}}, {{"a", 1U}, {"b", 1U}}), "",
        "nor two that both had it");
  check(told({{"a", 1U}}, {{"b", 1U}}), "", "one that moved");
  check(told({{"a", 1U}, {"b", 2U}}, {{"a", 2U}, {"b", 1U}}), "",
        "two that took one another's places");
  check(told({{"a", 1U}, {"b", 2U}}, {{"b", 1U}}), "",
        "and one that took the place of another");
}

void check_copies() {
  check(told({{"kit/coin", 1U}}, {{"kit/coin", 1U}, {"kit - Copy/coin", 1U}}),
        "kit - Copy/coin of kit/coin", "what had it before is the original");
  check(told({{"b", 1U}}, {{"a", 1U}, {"b", 1U}, {"c", 1U}}), "a of b; c of b",
        "whatever the copies are called");
  check(told({{"a", 1U}, {"b", 1U}}, {{"a", 1U}, {"b", 1U}, {"c", 1U}}),
        "c of a", "a third is one, of the first of two that both had it");
  check(told({{"a", 2U}, {"b", 1U}},
             {{"a", 2U}, {"b", 1U}, {"c", 1U}, {"d", 2U}, {"e", 3U}}),
        "c of b; d of a", "each of the one it came with, by path");
}

void check_moved_and_copied() {
  check(told({{"old", 1U}}, {{"z - Copy", 1U}, {"z", 1U}}), "z - Copy of z",
        "the shorter name is the one it moved to");
  check(told({{"old", 1U}}, {{"c", 1U}, {"b", 1U}, {"d", 1U}}),
        "c of b; d of b", "and of names as long the first");
  // Renamed at one time, copied back to its old name at the next.
  check(told({{"coin_old", 1U}}, {{"coin", 1U}, {"coin_old", 1U}}),
        "coin of coin_old", "where it was last counts, not where it once was");
}

void check_copies_over_others() {
  check(told({{"a", 1U}, {"b", 2U}}, {{"a", 1U}, {"b", 1U}}), "b of a, was 2",
        "a path keeps its identity when a copy replaces it");
  check(told({{"a", 1U}, {"b", 2U}}, {{"a", 1U}, {"b", 1U}, {"c", 2U}}),
        "b of a", "unless that one moved elsewhere");
  check(told({{"a", 1U}, {"b", 2U}, {"c", 2U}},
             {{"a", 1U}, {"b", 1U}, {"c", 1U}}),
        "b of a, was 2; c of a", "and two paths never get the same one");
  check(told({{"a", 1U}, {"b", 2U}, {"c", 3U}},
             {{"a", 1U}, {"b", 1U}, {"c", 1U}}),
        "b of a, was 2; c of a, was 3", "each path has its own again");
  check(told({{"a", 1U}, {"b", 2U}, {"c", 2U}}, {{"a", 1U}, {"b", 1U}},
             {{"c", 2U}}),
        "b of a", "one that cannot be looked at still holds what it had");
}

void check_what_cannot_be_told() {
  check(told({{"far/a", 1U}}, {{"b", 1U}}, {{"far/a", 1U}}), "? b",
        "it may have moved out of where nobody can look");
  check(told({{"far/a", 1U}}, {{"c", 1U}, {"b", 1U}}, {{"far/a", 1U}}),
        "? b; ? c", "or been copied from there");
  check(
      told({{"a", 1U}, {"far/a", 1U}}, {{"a", 1U}, {"b", 1U}}, {{"far/a", 1U}}),
      "b of a", "but not when another that had it is still there");
}

} // namespace

int main() {
  check_what_is_no_copy();
  check_copies();
  check_moved_and_copied();
  check_copies_over_others();
  check_what_cannot_be_told();
  return g_tests.finish("copied identities tests");
}
