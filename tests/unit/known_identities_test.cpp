// Pins the record of which identity each of a project's files had (#1649):
// what is written is read back, whatever the paths are called, and the same
// identities give the same bytes; what the file cannot hold is left out; a
// record that is not there says nothing, and one that is not whole, or of
// another version, is refused with a Warning and nothing known, so a damaged
// one never makes an original a copy; and one that cannot be written leaves
// nothing behind.

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "engine/content/known_identities.h"
#include "engine/core/logging.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests;

constexpr const char *kFolder = "known_identities_test";
constexpr const char *kFile = "known_identities_test/identities.txt";

constexpr ct::AssetGuid kCoin{0x11111111222233ffULL, 0x4444555566667777ULL};
constexpr ct::AssetGuid kGem{0xa0a0a0a0b0b0c0c0ULL, 0xd0d0e0e0e0e0e0e0ULL};

/// The lines of the two below, which every refused record is made from.
constexpr const char *kCoinLine =
    "11111111-2222-33ff-4444-555566667777 0123456789abcdef kit/coin.png\n";
constexpr const char *kGemLine =
    "a0a0a0a0-b0b0-c0c0-d0d0-e0e0e0e0e0e0 0000000000000007 kit/gem.png\n";

ct::KnownIdentities coin_and_gem() {
  return {ct::KnownIdentity{"kit/coin.png", kCoin, 0x0123456789abcdefULL},
          ct::KnownIdentity{"kit/gem.png", kGem, 7U}};
}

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

/// Counts the log's warnings while it lives.
struct WarningCount final {
  int warnings = 0;

  WarningCount() {
    static_cast<void>(engine::core::log_register_sink(&count, this));
  }
  WarningCount(const WarningCount &) = delete;
  WarningCount &operator=(const WarningCount &) = delete;
  ~WarningCount() { engine::core::log_unregister_sink(&count, this); }

private:
  static void count(engine::core::LogLevel level, const char *, const char *,
                    void *userData) noexcept {
    if (level == engine::core::LogLevel::Warning) {
      ++static_cast<WarningCount *>(userData)->warnings;
    }
  }
};

void check_layout() {
  g_tests.check(ct::write_known_identities(kFile, coin_and_gem()) &&
                    (read_text() == std::string("engine.identities 1 2\n") +
                                        kCoinLine + kGemLine),
                "a line for each path, below the version and the count");
  g_tests.check(ct::write_known_identities(kFile, {}) &&
                    (read_text() == "engine.identities 1 0\n"),
                "none is a record too");
}

void check_round_trip() {
  const WarningCount log{};
  g_tests.check(ct::read_known_identities(kFile).empty() && (log.warnings == 0),
                "an empty record is read as one");
  ct::KnownIdentities known = coin_and_gem();
  known.push_back({"kit - Copy", kCoin, 0U});
  known.push_back({"kit/ two  spaces ", kGem, 1U});
  known.push_back({"M\xc3\xbcnze/\xe9\x87\x91\xe8\xb2\xa8.gltf", kGem, 2U});
  known.push_back({std::string(3000U, 'd') + "/x", kGem, 3U});
  known.push_back({"a#b\r.png", kGem, ~std::uint64_t{0U}});
  ct::sort_known_identities(&known);
  g_tests.check((known.front().path == "M\xc3\xbcnze/\xe9\x87\x91\xe8\xb2\xa8"
                                       ".gltf") &&
                    (known[1].path == "a#b\r.png"),
                "in the order of their bytes, capitals first");
  g_tests.check(ct::write_known_identities(kFile, known) &&
                    (ct::read_known_identities(kFile) == known) &&
                    (log.warnings == 0),
                "every path is read back as it was, whatever is in it");
  bool found = true;
  for (const ct::KnownIdentity &identity : known) {
    const ct::KnownIdentity *at = ct::find_known_identity(known, identity.path);
    found = found && (at != nullptr) && (*at == identity);
  }
  g_tests.check(found && (ct::find_known_identity(known, "kit") == nullptr) &&
                    (ct::find_known_identity(known, "") == nullptr) &&
                    (ct::find_known_identity(known, "zoo") == nullptr) &&
                    (ct::find_known_identity({}, "kit") == nullptr),
                "each is found by its path, and nothing by another");
}

void check_what_is_left_out() {
  ct::KnownIdentities known = coin_and_gem();
  known.push_back({"kit/two\nlines.png", kGem, 8U});
  known.push_back({"kit/without.png", ct::kNilAssetGuid, 9U});
  known.insert(known.begin(), {"", kCoin, 10U});
  g_tests.check(ct::write_known_identities(kFile, known) &&
                    (ct::read_known_identities(kFile) == coin_and_gem()),
                "a path with a line break, one without an identity and none "
                "are left out");
}

void check_refused(const std::string &text, const char *what) {
  const WarningCount log{};
  g_tests.check(write_text(text) && ct::read_known_identities(kFile).empty() &&
                    (log.warnings == 1),
                what);
}

void check_refusals() {
  const std::string two = "engine.identities 1 2\n";
  const std::string one = "engine.identities 1 1\n";
  const std::string coin = kCoinLine;
  const std::string gem = kGemLine;
  check_refused("", "a file with nothing in it");
  check_refused(coin + gem, "one without its first line");
  check_refused("engine.identities 2 2\n" + coin + gem, "another version");
  check_refused("engine.identities 1 \n", "no count");
  check_refused("engine.identities 1 two\n" + coin + gem, "a count in words");
  check_refused("engine.identities 1 -1\n", "a count below none");
  check_refused(one + coin + gem, "more than it counts");
  check_refused(two + coin, "fewer than it counts");
  check_refused(two + coin + gem.substr(0U, gem.size() - 1U),
                "one that ends within its last line");
  check_refused("engine.identities 1 1", "and one within its first");
  check_refused(two + gem + coin, "paths out of order");
  check_refused(two + coin + coin, "one path twice");
  check_refused(one + "x" + coin.substr(1U), "an identity that is none");
  check_refused(one + "00000000-0000-0000-0000-000000000000" + coin.substr(36U),
                "the nil identity");
  check_refused(one + coin.substr(0U, 37U) + "x" + coin.substr(38U),
                "a number that is none");
  check_refused(one + coin.substr(0U, 36U) + "_" + coin.substr(37U),
                "no space after the identity");
  check_refused(one + coin.substr(0U, 53U) + "_" + coin.substr(54U),
                "no space after the number");
  check_refused(one + coin.substr(0U, 54U) + "\n", "a line without a path");
  check_refused(one + "\n", "an empty line");
  check_refused("engine.identities 1 1\r\n" + coin, "another line end");
  g_tests.check(write_text(two + coin + gem) &&
                    (ct::read_known_identities(kFile) == coin_and_gem()),
                "while what they were made from is read");
}

void check_no_file() {
  std::error_code ec{};
  fs::remove(kFile, ec);
  const WarningCount log{};
  g_tests.check(ct::read_known_identities(kFile).empty() && (log.warnings == 0),
                "no file is no record, and nothing to warn of");
  fs::create_directory(kFile, ec);
  g_tests.check(!ec && ct::read_known_identities(kFile).empty() &&
                    (log.warnings == 1) &&
                    !ct::write_known_identities(kFile, coin_and_gem()),
                "a folder in its place is neither read nor replaced");
  fs::remove(kFile, ec);
  const char *nowhere = "known_identities_test/none/identities.txt";
  g_tests.check(!ct::write_known_identities(nowhere, coin_and_gem()) &&
                    !fs::exists("known_identities_test/none", ec) &&
                    fs::is_empty(kFolder, ec),
                "without its folder it is not written, and leaves nothing");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging()) {
    g_tests.fail("initialize logging");
    return g_tests.finish("known identities tests");
  }
  std::error_code ec{};
  fs::remove_all(kFolder, ec);
  fs::create_directories(kFolder, ec);
  check_layout();
  check_round_trip();
  check_what_is_left_out();
  check_refusals();
  check_no_file();
  fs::remove_all(kFolder, ec);
  engine::core::shutdown_logging();
  return g_tests.finish("known identities tests");
}
