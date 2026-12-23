// Verifies the mark the asset packer signs a cooked document with (#1644):
// laid out as the last member of a document the engine's writers wrote,
// where the JSON stays whole, and refused for a text with no place for it;
// the value pinned, since every cooked file on a disk carries one; holding
// for the file as it was written, CR LF line ends included, wherever its
// source is, whatever it is called and in whatever letter case, and for no
// file with a byte changed, another document's or another source's; and
// what cannot be read, or is not there, told apart from what holds none.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <string>
#include <system_error>

#include "document_mark.h"
#include "engine/content/asset_identity.h"
#include "engine/content/cook_contract.h"
#include "engine/core/hash.h"
#include "engine/core/json.h"
#include "packer_shared.h"

#include "../test_harness.h"

namespace {

namespace fs = std::filesystem;
using engine::tools::document_content_hash;
using engine::tools::document_origin;
using engine::tools::DocumentFile;
using engine::tools::DocumentSource;
using engine::tools::mark_holds;
using engine::tools::marked_document;
using engine::tools::read_document_file;

engine::tests::TestContext g_tests{};

const std::string kDir = "document_mark_test_dir";
const std::string kFile = kDir + "/cart.Red.mat";
const std::string kText = "{\n  \"roughness\": 0.5\n}\n";

engine::core::AssetGuid guid_of(const char *text) {
  engine::core::AssetGuid guid{};
  g_tests.check(engine::content::parse_asset_guid(text, &guid),
                "the GUID parses");
  return guid;
}

DocumentSource cart_source() {
  return {guid_of("3c9e7a10-5b2d-4f6e-8a1c-7d4b2e9f0a61"), "cart"};
}

std::uint64_t red_origin() { return document_origin(cart_source(), kFile); }

/// kText as a cook writes it at kFile.
std::string marked_text() {
  const std::optional<std::string> marked =
      marked_document(kText, red_origin());
  g_tests.check(marked.has_value(), "the document takes a mark");
  return marked.has_value() ? *marked : std::string{};
}

void put(const std::string &bytes) {
  std::ofstream out(kFile, std::ios::binary);
  out << bytes;
}

DocumentFile read_back(const std::string &bytes) {
  put(bytes);
  return read_document_file(kFile);
}

std::string crlf(const std::string &text) {
  std::string out{};
  for (const char c : text) {
    out += (c == '\n') ? std::string("\r\n") : std::string(1U, c);
  }
  return out;
}

std::uint64_t hash_of(const std::string &bytes) {
  std::uint64_t hash = engine::core::kFnv1a64Offset;
  for (const char c : bytes) {
    hash = engine::core::fnv1a_64_append(hash, static_cast<std::uint8_t>(c));
  }
  return hash;
}

void check_layout() {
  const std::string marked = marked_text();
  g_tests.check(marked == "{\n  \"roughness\": 0.5,\n"
                          "  \"cookedHash\": \"912cadeb782bd418\"\n}\n",
                "it is the last member, and its value never changes");
  engine::core::JsonParser parser{};
  engine::core::JsonValue value{};
  g_tests.check(parser.parse(marked.data(), marked.size()) &&
                    (parser.object_size(*parser.root()) == 2U) &&
                    parser.get_object_field(
                        *parser.root(), engine::content::kCookedDocumentMarkKey,
                        &value) &&
                    (value.type == engine::core::JsonValue::Type::String),
                "and the document is JSON still");
  for (const char *text :
       {"", "\n}\n", "{\n}\n", "{}", "{}\n", "{\n  \"a\": 1\n}",
        "{\n  \"a\": 1 }\n", "{\"a\":1}\n", "not a document"}) {
    g_tests.check(!marked_document(text, red_origin()).has_value(),
                  "a text laid out in another way takes none");
  }
}

/// The hash of a text is the one an unmarked file has always been recorded
/// by, so a stamp from before there was a mark still knows its documents.
void check_content_hash() {
  g_tests.check(document_content_hash(kText) == hash_of(kText),
                "that of its bytes");
  for (const std::string &text :
       {crlf(kText), marked_text(), crlf(marked_text())}) {
    g_tests.check(document_content_hash(text) == hash_of(kText),
                  "whatever its line ends, its mark left out");
  }
  for (const std::string &text : {kText + "\r", kText + "\n", std::string{}}) {
    g_tests.check(document_content_hash(text) != hash_of(kText),
                  "any other text has another");
  }
}

void check_holding() {
  const std::uint64_t origin = red_origin();
  const std::string marked = marked_text();
  for (const std::string &bytes : {marked, crlf(marked)}) {
    const DocumentFile file = read_back(bytes);
    g_tests.check((file.read == FileRead::Ok) && mark_holds(file, origin) &&
                      (file.content == hash_of(kText)),
                  "it holds in the file it was made for");
  }
  const DocumentFile unmarked = read_back(kText);
  g_tests.check((unmarked.read == FileRead::Ok) && !unmarked.mark.has_value() &&
                    !mark_holds(unmarked, origin) &&
                    (unmarked.content == hash_of(kText)),
                "a file without one holds none");

  bool any = false;
  for (std::size_t i = 0U; i < marked.size(); ++i) {
    std::string changed = marked;
    changed[i] = static_cast<char>(changed[i] ^ 1);
    any = any || mark_holds(read_back(changed), origin);
  }
  g_tests.check(!any, "nor does one with any byte changed");
  g_tests.check(!mark_holds(read_back(marked + "\n"), origin) &&
                    !mark_holds(read_back(marked + marked), origin) &&
                    !mark_holds(read_back(marked.substr(1U)), origin) &&
                    !mark_holds(read_back(""), origin),
                "or added, or gone");
}

void check_origin() {
  const DocumentSource cart = cart_source();
  const std::uint64_t red = red_origin();
  g_tests.check(document_origin(cart, "elsewhere/cart.Red.mat") == red,
                "a document is the same in another folder");
  g_tests.check(document_origin({cart.guid, "wagon"}, "wagon.Red.mat") == red,
                "and under its source's new name");
  g_tests.check(
      (document_origin(cart, "cart.red.mat") == red) &&
          (document_origin({cart.guid, "Cart"}, "cart.Red.mat") == red),
      "and when either name changed in letter case alone");
  const DocumentSource other{guid_of("0f1d5c2a-6b7e-4a39-9c84-51e2d7f6a803"),
                             "cart"};
  const DocumentSource nameless{{}, "cart"};
  g_tests.check((document_origin(cart, "cart.Blue.mat") != red) &&
                    (document_origin(cart, "cart.prefab") != red) &&
                    (document_origin(other, "cart.Red.mat") != red) &&
                    (document_origin(nameless, "cart.Red.mat") != red),
                "but not another of its documents, or another source's");
  const DocumentFile file = read_back(marked_text());
  g_tests.check(!mark_holds(file, document_origin(cart, "cart.Blue.mat")) &&
                    !mark_holds(file, document_origin(other, kFile)),
                "so a copy put in its place holds no mark");
}

void check_no_file() {
  std::error_code ec{};
  fs::remove(kFile, ec);
  const DocumentFile absent = read_document_file(kFile);
  fs::create_directory(kFile, ec);
  const DocumentFile folder = read_document_file(kFile);
  g_tests.check((absent.read == FileRead::Absent) &&
                    (folder.read == FileRead::Unreadable) &&
                    !mark_holds(absent, red_origin()) &&
                    !mark_holds(folder, red_origin()),
                "no file, and what is no file, hold none");
  fs::remove(kFile, ec);
  std::string bytes = "before";
  put(std::string("a\0b", 3U));
  g_tests.check((read_whole_file(kFile, &bytes) == FileRead::Ok) &&
                    (bytes == std::string("a\0b", 3U)),
                "a file is read whole, whatever it holds");
  put("");
  g_tests.check((read_whole_file(kFile, &bytes) == FileRead::Ok) &&
                    bytes.empty(),
                "and so is an empty one");
}

} // namespace

int main() {
  std::error_code ec{};
  fs::remove_all(kDir, ec);
  fs::create_directories(kDir, ec);
  check_layout();
  check_content_hash();
  check_holding();
  check_origin();
  check_no_file();
  fs::remove_all(kDir, ec);
  return g_tests.finish("document mark tests");
}
