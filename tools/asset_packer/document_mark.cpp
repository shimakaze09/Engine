// Implements the mark a cook signs its documents with (document_mark.h):
// laying it out as the last member of a document one of the engine's
// writers wrote, taking it off again, and the hashes it is made of.

#include "document_mark.h"

#include <filesystem>
#include <string_view>

#include "engine/content/asset_identity.h"
#include "engine/content/cook_contract.h"
#include "engine/core/hash.h"
#include "engine/core/string_util.h"

namespace engine::tools {
namespace {

/// How the engine's writers end a document, each member on a line of its
/// own (core::JsonLayout::Lines).
constexpr std::string_view kDocumentEnd = "\n}\n";

/// The digits of a hash as hex_text writes it.
constexpr std::size_t kHashDigits = 16U;

/// What the mark's member adds after the last one, up to its digits.
std::string mark_start() {
  return std::string(",\n  \"") + content::kCookedDocumentMarkKey + "\": \"";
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

std::string with_lf_ends(const std::string &text) {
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
  const std::size_t length = start.size() + kHashDigits + end.size();
  if (text->size() < length) {
    return std::nullopt;
  }
  const std::size_t at = text->size() - length;
  std::uint64_t mark = 0ULL;
  if ((text->compare(at, start.size(), start) != 0) ||
      (text->compare(text->size() - end.size(), end.size(), end) != 0) ||
      !parse_hex_text(text->substr(at + start.size(), kHashDigits), &mark)) {
    return std::nullopt;
  }
  text->replace(at, length, kDocumentEnd);
  return mark;
}

/// The mark of the document `origin` names holding what hashes to
/// `content`.
std::uint64_t document_mark(std::uint64_t origin, std::uint64_t content) {
  return hash_text(hex_text(origin) + hex_text(content));
}

} // namespace

std::uint64_t document_origin(const DocumentSource &source,
                              const std::string &path) {
  const std::string name =
      in_lower_case(std::filesystem::path(path).filename().string());
  const std::string subName = output_sub_name(in_lower_case(source.base), name);
  char guid[content::kAssetGuidTextLength + 1U] = {};
  static_cast<void>(
      content::format_asset_guid(source.guid, guid, sizeof(guid)));
  return hash_text(std::string(guid) + " " +
                   (subName.empty() ? name : subName));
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
  return text.substr(0U, text.size() - end) + mark_start() + hex_text(mark) +
         mark_end();
}

DocumentFile read_document_file(const std::string &path) {
  DocumentFile file{};
  std::string text{};
  file.read = read_whole_file(path, &text);
  if (file.read == FileRead::Ok) {
    text = with_lf_ends(text);
    file.mark = take_mark(&text);
    file.content = hash_text(text);
  }
  return file;
}

bool mark_holds(const DocumentFile &file, std::uint64_t origin) {
  return (file.read == FileRead::Ok) &&
         (file.mark == document_mark(origin, file.content));
}

} // namespace engine::tools
