// Implements how copies are told from their originals, declared in
// copied_identities.h, over lists ordered by identity, so a project of any size
// takes no more than their sorting.

#include "copied_identities.h"

#include <algorithm>
#include <iterator>
#include <set>

namespace engine::content {
namespace {

/// Identities in the order of their GUIDs, those of one in that of their paths.
using ByGuid = std::vector<const KnownIdentity *>;

ByGuid by_guid(const KnownIdentities &identities) {
  ByGuid ordered{};
  ordered.reserve(identities.size());
  for (const KnownIdentity &identity : identities) {
    ordered.push_back(&identity);
  }
  std::stable_sort(ordered.begin(), ordered.end(),
                   [](const KnownIdentity *a, const KnownIdentity *b) {
                     return asset_guid_precedes(a->guid, b->guid);
                   });
  return ordered;
}

bool has(const ByGuid &ordered, const AssetGuid &guid) noexcept {
  const auto found = std::lower_bound(
      ordered.begin(), ordered.end(), guid,
      [](const KnownIdentity *identity, const AssetGuid &wanted) {
        return asset_guid_precedes(identity->guid, wanted);
      });
  return (found != ordered.end()) && ((*found)->guid == guid);
}

/// The path of `holders` that the asset which left its own moved to.
const KnownIdentity *moved_to(const ByGuid &holders) {
  return *std::min_element(holders.begin(), holders.end(),
                           [](const KnownIdentity *a, const KnownIdentity *b) {
                             return a->path.size() < b->path.size();
                           });
}

/// What find_copied_identities goes by.
struct Before final {
  const KnownIdentities &known;
  ByGuid had{};
  ByGuid unread{};

  bool had_it(const KnownIdentity &identity) const noexcept {
    const KnownIdentity *was = find_known_identity(known, identity.path);
    return (was != nullptr) && (was->guid == identity.guid);
  }
};

/// Tells the copies among `holders`, every path that holds one identity now.
void tell_holders(const Before &before, const ByGuid &holders,
                  CopiedIdentities *out) {
  const AssetGuid &guid = holders.front()->guid;
  ByGuid stay{};
  std::copy_if(holders.begin(), holders.end(), std::back_inserter(stay),
               [&before](const KnownIdentity *identity) {
                 return before.had_it(*identity);
               });
  if (stay.empty() && has(before.unread, guid)) {
    for (const KnownIdentity *identity : holders) {
      out->untold.push_back(identity->path);
    }
    return;
  }
  if (stay.empty() && !has(before.had, guid)) {
    return;
  }
  if (stay.empty()) {
    stay.push_back(moved_to(holders));
  }
  for (const KnownIdentity *identity : holders) {
    if (std::find(stay.begin(), stay.end(), identity) == stay.end()) {
      out->copies.push_back(
          CopiedIdentity{identity->path, stay.front()->path, {}});
    }
  }
}

/// Gives each copy the identity its path had before, unless another path holds
/// that one: of two copies whose paths had the same, the first gets it.
void find_former(const Before &before, const ByGuid &present,
                 std::vector<CopiedIdentity> *copies) {
  std::set<AssetGuid, decltype(&asset_guid_precedes)> given(
      &asset_guid_precedes);
  for (CopiedIdentity &copy : *copies) {
    const KnownIdentity *was = find_known_identity(before.known, copy.path);
    if ((was != nullptr) && !has(present, was->guid) &&
        !has(before.unread, was->guid) && given.insert(was->guid).second) {
      copy.former = was->guid;
    }
  }
}

} // namespace

CopiedIdentities find_copied_identities(const KnownIdentities &known,
                                        const KnownIdentities &present,
                                        const KnownIdentities &unread) {
  CopiedIdentities told{};
  const Before before{known, by_guid(known), by_guid(unread)};
  const ByGuid now = by_guid(present);
  for (auto first = now.begin(); first != now.end();) {
    const auto last =
        std::find_if(first, now.end(), [first](const KnownIdentity *identity) {
          return !(identity->guid == (*first)->guid);
        });
    tell_holders(before, ByGuid(first, last), &told);
    first = last;
  }
  std::sort(told.copies.begin(), told.copies.end(),
            [](const CopiedIdentity &a, const CopiedIdentity &b) {
              return a.path < b.path;
            });
  std::sort(told.untold.begin(), told.untold.end());
  find_former(before, now, &told.copies);
  return told;
}

} // namespace engine::content
