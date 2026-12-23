// Implements the record of a project's identities, declared in
// known_identities.h, as a record of lines (line_record.h), one for each path.

#include "engine/content/known_identities.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

#include "engine/content/line_record.h"
#include "engine/core/hash.h"
#include "engine/core/logging.h"

namespace engine::content {
namespace {

/// The record's title, its version included.
constexpr std::string_view kTitle = "engine.identities 1";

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

/// The identities that `lines` name; nothing unless each names one, in the
/// order of KnownIdentities.
std::optional<KnownIdentities>
parse_identities(const std::vector<std::string> &lines) {
  KnownIdentities known{};
  for (const std::string &line : lines) {
    KnownIdentity identity{};
    if (!parse_identity(line, &identity) ||
        (!known.empty() && !(known.back().path < identity.path))) {
      return std::nullopt;
    }
    known.push_back(std::move(identity));
  }
  return known;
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
  const std::optional<std::vector<std::string>> lines =
      read_line_record(osPath, kTitle);
  std::optional<KnownIdentities> known =
      lines.has_value() ? parse_identities(*lines) : std::nullopt;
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
  std::vector<std::string> lines{};
  lines.reserve(known.size());
  for (const KnownIdentity &identity : known) {
    char guid[kAssetGuidTextLength + 1U] = {};
    if (identity.path.empty() ||
        (identity.path.find('\n') != std::string::npos) ||
        !asset_guid_is_valid(identity.guid) ||
        !format_asset_guid(identity.guid, guid, sizeof(guid))) {
      continue;
    }
    lines.push_back(std::string(guid) + " " +
                    core::hex_u64(identity.signature).text + " " +
                    identity.path);
  }
  return write_line_record(osPath, kTitle, lines);
}

} // namespace engine::content
