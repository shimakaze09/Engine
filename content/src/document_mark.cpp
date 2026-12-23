// Implements the mark a cook signs its documents with (document_mark.h):
// laying it out as the last member of a document one of the engine's
// writers wrote, taking it off again, and the hashes it is made of.

#include "engine/content/document_mark.h"

#include <filesystem>
#include <string_view>

#include "engine/content/cook_contract.h"
#include "engine/core/hash.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/core/string_util.h"

namespace engine::content {
namespace {

/// How the engine's writers end a document, each member on a line of its
/// own (core::JsonLayout::Lines).
constexpr std::string_view kDocumentEnd = "\n}\n";

/// What the mark's member adds after the last one, up to its digits.
std::string mark_start() {
  return std::string(",\n  \"") + kCookedDocumentMarkKey + "\": \"";
}

/// What follows its digits.
std::string mark_end() { return std::string("\"").append(kDocumentEnd); }

std::uint64_t hash_text(const std::string &text) noexcept {
  std::uint64_t hash = core::kFnv1a64Offset;
  for (const char c : text) {
    hash = core::fnv1a_64_append(hash, static_cast<std::uint8_t>(c));
  }
  return hash;
}

std::string in_lower_case(std::string name) {
  for (char &c : name) {
    c = core::ascii_lower(c);
  }
  return name;
}

std::string with_lf_ends(std::string_view text) {
  std::string out{};
  out.reserve(text.size());
  for (std::size_t i = 0U; i < text.size(); ++i) {
    const bool endsLine =
        (text[i] == '\r') && ((i + 1U) < text.size()) && (text[i + 1U] == '\n');
    if (!endsLine) {
      out += text[i];
    }
  }
  return out;
}

/// Takes the mark off `text`, whose line ends are LF, which leaves the
/// document it was made for; none, with `text` as it was, when a cook's
/// mark is not what it ends in.
std::optional<std::uint64_t> take_mark(std::string *text) {
  const std::string start = mark_start();
  const std::string end = mark_end();
  const std::size_t length = start.size() + core::kHexU64Digits + end.size();
  if (text->size() < length) {
    return std::nullopt;
  }
  const std::size_t at = text->size() - length;
  std::uint64_t mark = 0ULL;
  if ((text->compare(at, start.size(), start) != 0) ||
      (text->compare(text->size() - end.size(), end.size(), end) != 0) ||
      !core::parse_hex_u64(text->data() + at + start.size(),
                           core::kHexU64Digits, &mark)) {
    return std::nullopt;
  }
  text->replace(at, length, kDocumentEnd);
  return mark;
}

/// The mark of the document `origin` names holding what hashes to
/// `content`.
std::uint64_t document_mark(std::uint64_t origin, std::uint64_t content) {
  return hash_text(std::string(core::hex_u64(origin).text) +
                   core::hex_u64(content).text);
}

} // namespace

std::uint64_t document_origin(const DocumentSource &source,
                              const std::string &path) {
  const std::string name =
      in_lower_case(std::filesystem::path(path).filename().string());
  const std::string base = in_lower_case(source.base);
  const std::string_view subName = cooked_sub_name(base, name);
  char guid[kAssetGuidTextLength + 1U] = {};
  static_cast<void>(format_asset_guid(source.guid, guid, sizeof(guid)));
  return hash_text(std::string(guid) + " " +
                   std::string(subName.empty() ? name : subName));
}

std::uint64_t document_content_hash(const std::string &text) {
  std::string document = with_lf_ends(text);
  static_cast<void>(take_mark(&document));
  return hash_text(document);
}

std::optional<std::string> marked_document(const std::string &text,
                                           std::uint64_t origin) {
  // A brace before the end is an object without a member for the mark's to
  // follow.
  const std::size_t end = kDocumentEnd.size();
  if ((text.size() <= (end + 1U)) ||
      (text.compare(text.size() - end, end, kDocumentEnd) != 0) ||
      (text[text.size() - end - 1U] == '{')) {
    return std::nullopt;
  }
  const std::uint64_t mark = document_mark(origin, document_content_hash(text));
  return text.substr(0U, text.size() - end) + mark_start() +
         core::hex_u64(mark).text + mark_end();
}

DocumentFile read_document_file(const std::string &path) {
  DocumentFile file{};
  core::NothrowBuffer<char> bytes{};
  std::size_t size = 0U;
  file.read = core::read_whole_file(path.c_str(), &bytes, &size);
  if (file.read == core::FileReadResult::Ok) {
    std::string text = with_lf_ends(std::string_view(bytes.data(), size));
    file.mark = take_mark(&text);
    file.content = hash_text(text);
  }
  return file;
}

bool mark_holds(const DocumentFile &file, std::uint64_t origin) {
  return (file.read == core::FileReadResult::Ok) &&
         (file.mark == document_mark(origin, file.content));
}

} // namespace engine::content
