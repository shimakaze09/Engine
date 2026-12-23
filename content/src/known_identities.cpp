// Implements the record of a project's identities, declared in
// known_identities.h: a line of text for each path, below one that says which
// version of the record it is and how many lines follow.

#include "engine/content/known_identities.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/hash.h"
#include "engine/core/logging.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/core/text_parse.h"

namespace engine::content {
namespace {

/// What the first line starts with, the version included; the count follows.
constexpr std::string_view kHeader = "engine.identities 1 ";

/// Takes the next line off `rest`, without its end; nothing when no whole line
/// is left.
std::optional<std::string_view> take_line(std::string_view *rest) noexcept {
  const std::size_t end = rest->find('\n');
  if (end == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view line = rest->substr(0U, end);
  rest->remove_prefix(end + 1U);
  return line;
}

/// Reads "<GUID> <signature, 16 hex digits> <path>".
bool parse_identity(std::string_view line, KnownIdentity *out) {
  constexpr std::size_t kSignatureAt = kAssetGuidTextLength + 1U;
  constexpr std::size_t kPathAt = kSignatureAt + core::kHexU64Digits + 1U;
  if ((line.size() <= kPathAt) || (line[kSignatureAt - 1U] != ' ') ||
      (line[kPathAt - 1U] != ' ')) {
    return false;
  }
  out->path = line.substr(kPathAt);
  const std::string guid(line.substr(0U, kAssetGuidTextLength));
  return parse_asset_guid(guid.c_str(), &out->guid) &&
         asset_guid_is_valid(out->guid) &&
         core::parse_hex_u64(line.data() + kSignatureAt, core::kHexU64Digits,
                             &out->signature);
}

/// The identities `text` holds; nothing unless it is one whole record.
std::optional<KnownIdentities> parse_record(std::string_view text) {
  const std::optional<std::string_view> header = take_line(&text);
  std::int64_t count = 0;
  if (!header.has_value() || !header->starts_with(kHeader) ||
      !core::parse_int64_token(
          std::string(header->substr(kHeader.size())).c_str(), &count)) {
    return std::nullopt;
  }
  KnownIdentities known{};
  while (!text.empty()) {
    const std::optional<std::string_view> line = take_line(&text);
    KnownIdentity identity{};
    if (!line.has_value() || !parse_identity(*line, &identity) ||
        (!known.empty() && !(known.back().path < identity.path))) {
      return std::nullopt;
    }
    known.push_back(std::move(identity));
  }
  return (static_cast<std::uint64_t>(count) == known.size())
             ? std::optional(std::move(known))
             : std::nullopt;
}

} // namespace

const KnownIdentity *find_known_identity(const KnownIdentities &known,
                                         const std::string &path) noexcept {
  const auto found = std::lower_bound(
      known.begin(), known.end(), path,
      [](const KnownIdentity &identity, const std::string &wanted) {
        return identity.path < wanted;
      });
  return ((found != known.end()) && (found->path == path)) ? &*found : nullptr;
}

void sort_known_identities(KnownIdentities *known) {
  std::sort(known->begin(), known->end(),
            [](const KnownIdentity &a, const KnownIdentity &b) {
              return a.path < b.path;
            });
}

KnownIdentities read_known_identities(const char *osPath) {
  core::NothrowBuffer<char> text{};
  std::size_t size = 0U;
  const core::FileReadResult read = core::read_whole_file(osPath, &text, &size);
  if (read == core::FileReadResult::Absent) {
    return {};
  }
  std::optional<KnownIdentities> known{};
  if (read == core::FileReadResult::Ok) {
    known = parse_record(std::string_view(text.data(), size));
  }
  if (!known.has_value()) {
    core::log_path_diagnostic(
        core::LogLevel::Warning, "assets", osPath,
        "does not read, so copies made since this project was last open cannot "
        "be told from their originals");
    return {};
  }
  return *std::move(known);
}

bool write_known_identities(const char *osPath, const KnownIdentities &known) {
  std::string lines{};
  std::size_t count = 0U;
  for (const KnownIdentity &identity : known) {
    char guid[kAssetGuidTextLength + 1U] = {};
    if (identity.path.empty() ||
        (identity.path.find('\n') != std::string::npos) ||
        !asset_guid_is_valid(identity.guid) ||
        !format_asset_guid(identity.guid, guid, sizeof(guid))) {
      continue;
    }
    lines.append(guid).append(" ");
    lines.append(core::hex_u64(identity.signature).text).append(" ");
    lines.append(identity.path).append("\n");
    ++count;
  }
  const std::string text =
      std::string(kHeader) + std::to_string(count) + "\n" + lines;
  return core::atomic_write_file(osPath, text.data(), text.size());
}

} // namespace engine::content
