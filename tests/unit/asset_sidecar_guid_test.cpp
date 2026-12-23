// Pins the two calls that touch a sidecar's identity and nothing else (#1649):
// the identity alone is read without a word in the log, whatever else is wrong
// with the sidecar, and another takes its place with every other byte as it
// was, in one another program wrote too; a nil identity, a sidecar that does
// not read and one that is not there are each refused, and the disk stays as it
// was. The call that reads all of a sidecar does log what is wrong with it,
// with its path in the record.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_sidecar_guid_test_root";
constexpr const char *kAsset = "asset_sidecar_guid_test_root/coin.png";

constexpr const char *kOldText = "8C3F6E21-0B9D-4A57-92E4-D1A75F08B6C3";
constexpr const char *kNewText = "0f1e2d3c-4b5a-4978-8695-a4b3c2d1e0f1";

ct::AssetGuid guid_of(const char *text) {
  ct::AssetGuid guid{};
  g_tests.check(ct::parse_asset_guid(text, &guid), "an identity is one");
  return guid;
}

/// The text of a sidecar with the identity `guid`, not as this build writes
/// one: another order, layout and line end, and members it does not read, at
/// the top and in a block.
std::string foreign_text(const std::string &guid) {
  return "{\"future\": {\"guid\": \"mine\"},\r\n"
         "\t\"labels\": [\"gold\"],  \"guid\" :\"" +
         guid +
         "\",\r\n \"importSettings\": {\"wrap\": \"clamp\", \"later\": 1},"
         "\r\n\"schemaVersion\": 1}";
}

bool write_sidecar_text(const std::string &text) {
  std::ofstream out(std::string(kAsset) + ".meta", std::ios::binary);
  out << text;
  return out.good();
}

std::string sidecar_text() {
  std::ifstream in(std::string(kAsset) + ".meta", std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

/// Counts what the log is told while it lives.
struct LineCount final {
  int lines = 0;

  LineCount() {
    static_cast<void>(engine::core::log_register_sink(&count, this));
  }
  LineCount(const LineCount &) = delete;
  LineCount &operator=(const LineCount &) = delete;
  ~LineCount() { engine::core::log_unregister_sink(&count, this); }

private:
  static void count(engine::core::LogLevel, const char *, const char *,
                    void *userData) noexcept {
    ++static_cast<LineCount *>(userData)->lines;
  }
};

void check_replaced() {
  const ct::AssetGuid before = guid_of(kOldText);
  const ct::AssetGuid own = guid_of(kNewText);
  const LineCount log{};
  g_tests.check(write_sidecar_text(foreign_text(kOldText)) &&
                    (ct::asset_sidecar_guid(kAsset) == before),
                "the identity can be asked for alone");
  g_tests.check(ct::replace_asset_sidecar_guid(kAsset, own) &&
                    (sidecar_text() == foreign_text(kNewText)) &&
                    (ct::asset_sidecar_guid(kAsset) == own),
                "another takes its place, and every other byte stays");
  // Its first character is written as an escape.
  g_tests.check(write_sidecar_text(foreign_text(
                    "\\u0038c3f6e21-0b9d-4a57-92e4-d1a75f08b6c3")) &&
                    (ct::asset_sidecar_guid(kAsset) == before) &&
                    ct::replace_asset_sidecar_guid(kAsset, own) &&
                    (sidecar_text() == foreign_text(kNewText)),
                "however the one before it was written");
  g_tests.check(log.lines == 0,
                "and none of it is told, unread members included");
}

void check_this_builds_own() {
  ct::AssetSidecar sidecar{};
  sidecar.guid = guid_of(kOldText);
  sidecar.hasTextureImport = true;
  const bool written = ct::write_asset_sidecar(kAsset, sidecar);
  const std::string before = sidecar_text();
  sidecar.guid = guid_of(kNewText);
  g_tests.check(written && ct::replace_asset_sidecar_guid(kAsset, sidecar.guid),
                "one this build wrote is given another");
  const std::string after = sidecar_text();
  g_tests.check(!before.empty() && !(after == before) &&
                    ct::write_asset_sidecar(kAsset, sidecar) &&
                    (sidecar_text() == after),
                "and has the bytes it would have been written with");
}

void check_refused() {
  const ct::AssetGuid own = guid_of(kNewText);
  const LineCount log{};
  g_tests.check(
      write_sidecar_text(foreign_text(kOldText)) &&
          !ct::replace_asset_sidecar_guid(kAsset, ct::kNilAssetGuid) &&
          (sidecar_text() == foreign_text(kOldText)),
      "no identity takes the place of one");
  for (const char *text :
       {"", "{ \"guid\": \"", "{\"schemaVersion\": 1}",
        "{\"guid\": \"none\", \"schemaVersion\": 1}",
        "{\"guid\": \"0f1e2d3c-4b5a-4978-8695-a4b3c2d1e0f1\", "
        "\"schemaVersion\": 99}"}) {
    g_tests.check(write_sidecar_text(text) &&
                      !ct::replace_asset_sidecar_guid(kAsset, own) &&
                      (sidecar_text() == text) &&
                      !ct::asset_guid_is_valid(ct::asset_sidecar_guid(kAsset)),
                  "a sidecar that does not read is left, and tells none");
  }
  std::error_code ec{};
  fs::remove(std::string(kAsset) + ".meta", ec);
  g_tests.check(!ct::replace_asset_sidecar_guid(kAsset, own) &&
                    fs::is_empty(kRoot, ec) &&
                    !ct::asset_guid_is_valid(ct::asset_sidecar_guid(kAsset)),
                "none is written where there was none");
  g_tests.check(!ct::replace_asset_sidecar_guid(nullptr, own) &&
                    !ct::replace_asset_sidecar_guid("", own) &&
                    !ct::asset_guid_is_valid(ct::asset_sidecar_guid(nullptr)) &&
                    !ct::asset_guid_is_valid(ct::asset_sidecar_guid("")),
                "nor for no path at all");
  g_tests.check(log.lines == 0, "and the log is told of none of it");
}

void keep_record(const engine::core::Diagnostic &record,
                 void *userData) noexcept {
  *static_cast<engine::core::Diagnostic *>(userData) = record;
}

void check_told() {
  engine::core::Diagnostic told{};
  static_cast<void>(
      engine::core::log_register_diagnostic_sink(&keep_record, &told));
  ct::AssetSidecar sidecar{};
  const bool refused = write_sidecar_text("{\"schemaVersion\": 1}") &&
                       (ct::read_asset_sidecar(kAsset, &sidecar) ==
                        ct::SidecarReadResult::Malformed);
  engine::core::log_unregister_diagnostic_sink(&keep_record, &told);
  const std::string path = std::string(kAsset) + ".meta";
  g_tests.check(refused && (told.level == engine::core::LogLevel::Error) &&
                    (path == told.path) &&
                    (path + ": has no guid field" == told.message),
                "reading all of a sidecar tells what is wrong, and where");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging()) {
    g_tests.fail("initialize logging");
    return g_tests.finish("asset sidecar identity tests");
  }
  std::error_code ec{};
  fs::remove_all(kRoot, ec);
  fs::create_directories(kRoot, ec);
  check_replaced();
  check_this_builds_own();
  check_refused();
  check_told();
  fs::remove_all(kRoot, ec);
  engine::core::shutdown_logging();
  return g_tests.finish("asset sidecar identity tests");
}
