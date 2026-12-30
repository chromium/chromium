// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/verified_submitted_tabs_store.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/json/values_util.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/contextual_tasks/public/utils.h"
#include "components/prefs/pref_service.h"
#include "components/url_deduplication/url_deduplication_helper.h"
#include "crypto/hash.h"
#include "crypto/hmac.h"
#include "crypto/random.h"
#include "crypto/secure_util.h"
#include "url/gurl.h"

namespace contextual_tasks {

namespace {

static_assert(VerifiedSubmittedTabsStore::kUrlHmacSizeBytes ==
              crypto::hash::kSha256Size);

constexpr char kUrlHmacKey[] = "url_hmac";
constexpr char kTimestampKey[] = "ts";

bool IsAllTimeRange(base::Time delete_begin, base::Time delete_end) {
  return (delete_begin.is_null() || delete_begin == base::Time::Min()) &&
         (delete_end.is_null() || delete_end == base::Time::Max());
}

base::Time NormalizeDeleteEnd(base::Time delete_end) {
  return delete_end.is_null() ? base::Time::Max() : delete_end;
}

struct ParsedPersistedEntry {
  int64_t context_id = 0;
  std::array<uint8_t, VerifiedSubmittedTabsStore::kUrlHmacSizeBytes> url_hmac;
  base::Time timestamp;
};

// Parses and validates one persisted `(context_id, {url_hmac, ts})` entry.
std::optional<ParsedPersistedEntry> ParsePersistedEntry(
    std::string_view key,
    const base::Value& value) {
  int64_t context_id = 0;
  if (!base::StringToInt64(key, &context_id) || context_id == 0 ||
      base::NumberToString(context_id) != key || !value.is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& entry_dict = value.GetDict();
  const std::optional<std::string_view> url_hmac =
      entry_dict.FindStr(kUrlHmacKey);
  if (!url_hmac.has_value() || url_hmac->empty()) {
    return std::nullopt;
  }
  const std::optional<std::vector<uint8_t>> decoded_hmac =
      base::Base64Decode(*url_hmac);
  if (!decoded_hmac.has_value() ||
      decoded_hmac->size() != VerifiedSubmittedTabsStore::kUrlHmacSizeBytes) {
    return std::nullopt;
  }
  const base::Value* ts_value = entry_dict.Find(kTimestampKey);
  const std::optional<base::Time> timestamp =
      ts_value ? base::ValueToTime(*ts_value) : std::nullopt;
  if (!timestamp.has_value()) {
    return std::nullopt;
  }
  ParsedPersistedEntry parsed;
  parsed.context_id = context_id;
  base::span(parsed.url_hmac).copy_from(*decoded_hmac);
  parsed.timestamp = *timestamp;
  return parsed;
}

}  // namespace

VerifiedSubmittedTabsStore::VerifiedSubmittedTabsStore(
    PrefService* pref_service,
    bool is_off_the_record)
    : pref_service_(is_off_the_record ? nullptr : pref_service),
      deduplication_helper_(CreateURLDeduplicationHelperForContextualTask()) {
  if (IsPersistent()) {
    LoadFromPrefs();
  }
}

VerifiedSubmittedTabsStore::~VerifiedSubmittedTabsStore() {
  ClearHmacKey();
}

void VerifiedSubmittedTabsStore::Record(int64_t context_id,
                                        const GURL& url,
                                        base::Time timestamp) {
  // Reject incomplete inputs before touching stored entries or key material.
  if (context_id == 0 || !url.is_valid() || timestamp.is_null()) {
    return;
  }

  // Prune expired entries first, then skip recording timestamps outside the
  // active TTL/clock-skew window or covered by a prior clear watermark
  // (flushing any pruned entries to prefs).
  const base::Time now = base::Time::Now();
  const bool pruned = PruneExpiredEntries(now);
  if (timestamp > now + kMaxFutureClockSkew ||
      now - timestamp >= kVerifiedSubmittedTabTtl ||
      IsTimestampCleared(timestamp)) {
    if (pruned) {
      PersistOrClearIfEmpty();
    }
    return;
  }

  // Lazily generate the per-profile secret on first write and persist the
  // context-bound HMAC digest under `context_id`, evicting the oldest entries
  // past the cap.
  EnsureHmacKey();

  entries_[context_id] = Entry{.url_hmac = ComputeUrlHmac(context_id, url),
                               .timestamp = timestamp};
  EvictOldestIfOverLimit();
  if (IsPersistent()) {
    SaveToPrefs();
  }
}

bool VerifiedSubmittedTabsStore::HasContextId(int64_t context_id) {
  if (context_id == 0 || hmac_key_.empty()) {
    return false;
  }

  // Prune expired entries on read so stale pref entries and empty keys are
  // cleaned up eagerly.
  if (PruneExpiredEntries(base::Time::Now())) {
    PersistOrClearIfEmpty();
  }

  return entries_.contains(context_id);
}

bool VerifiedSubmittedTabsStore::MatchesUrl(int64_t context_id,
                                            const GURL& open_tab_url) {
  if (context_id == 0 || !open_tab_url.is_valid() || hmac_key_.empty()) {
    return false;
  }

  // Prune expired entries on read so stale pref entries and empty keys are
  // cleaned up eagerly.
  if (PruneExpiredEntries(base::Time::Now())) {
    PersistOrClearIfEmpty();
  }

  // Look up `context_id` before verifying the HMAC to avoid crypto work on
  // unknown IDs.
  const auto it = entries_.find(context_id);
  if (it == entries_.end()) {
    return false;
  }

  return VerifyUrlHmac(context_id, CanonicalizeUrl(open_tab_url),
                       it->second.url_hmac);
}

void VerifiedSubmittedTabsStore::Remove(int64_t context_id) {
  if (context_id == 0) {
    return;
  }

  if (entries_.erase(context_id) > 0) {
    PersistOrClearIfEmpty();
  }
}

void VerifiedSubmittedTabsStore::RemoveMatchingUrls(base::span<const GURL> urls,
                                                    base::Time delete_begin,
                                                    base::Time delete_end) {
  const base::Time effective_end = NormalizeDeleteEnd(delete_end);
  if (urls.empty() || hmac_key_.empty() || entries_.empty() ||
      delete_begin >= effective_end) {
    return;
  }

  // Canonicalize all valid candidate URLs once before scanning entries.
  std::vector<std::string> canonical_keys;
  canonical_keys.reserve(urls.size());
  for (const GURL& url : urls) {
    if (url.is_valid()) {
      canonical_keys.push_back(CanonicalizeUrl(url));
    }
  }
  if (canonical_keys.empty()) {
    return;
  }

  const bool pruned = PruneExpiredEntries(base::Time::Now());
  const size_t erased = base::EraseIf(entries_, [&](const auto& entry) {
    const base::Time timestamp = entry.second.timestamp;
    if (timestamp < delete_begin || timestamp >= effective_end) {
      return false;
    }
    return std::ranges::any_of(
        canonical_keys, [&](const std::string& canonical_key) {
          return VerifyUrlHmac(entry.first, canonical_key,
                               entry.second.url_hmac);
        });
  });

  // Rotate and wipe the HMAC secret once all entries are gone; otherwise
  // persist surviving entries with the existing key.
  if (entries_.empty() || erased > 0 || pruned) {
    PersistOrClearIfEmpty();
  }
}

void VerifiedSubmittedTabsStore::ClearBetween(base::Time delete_begin,
                                              base::Time delete_end) {
  if (IsAllTimeRange(delete_begin, delete_end)) {
    ClearAll();
    return;
  }

  const base::Time effective_end = NormalizeDeleteEnd(delete_end);
  if (delete_begin >= effective_end) {
    return;
  }

  const base::Time now = base::Time::Now();
  const bool pruned = PruneExpiredEntries(now);
  const size_t erased = base::EraseIf(entries_, [&](const auto& entry) {
    const base::Time timestamp = entry.second.timestamp;
    return timestamp >= delete_begin && timestamp < effective_end;
  });

  // Record a cleared watermark clamped to `now` so active pre-clear sessions
  // cannot re-persist deleted timestamps while new submissions remain allowed.
  const base::Time watermark_end = std::min(effective_end, now);
  if (delete_begin < watermark_end) {
    cleared_ranges_.emplace_back(delete_begin, watermark_end);
  }

  // Rotate and wipe the HMAC secret when the range leaves no entries; keep the
  // key intact when out-of-range entries survive.
  if (entries_.empty() || erased > 0 || pruned) {
    PersistOrClearIfEmpty();
  }
}

void VerifiedSubmittedTabsStore::ClearAll() {
  entries_.clear();
  ClearHmacKey();
  cleared_ranges_.clear();
  last_cleared_at_ = base::Time::Now();
  if (IsPersistent()) {
    ClearPrefs(pref_service_);
  }
}

// static
void VerifiedSubmittedTabsStore::ClearPrefs(PrefService* pref_service) {
  if (!pref_service) {
    return;
  }
  pref_service->ClearPref(kContextualTasksVerifiedSubmittedTabs);
  pref_service->ClearPref(kContextualTasksVerifiedTabsHmacKey);
}

// static
void VerifiedSubmittedTabsStore::ClearPrefsBetween(PrefService* pref_service,
                                                   base::Time delete_begin,
                                                   base::Time delete_end) {
  if (!pref_service) {
    return;
  }
  if (IsAllTimeRange(delete_begin, delete_end)) {
    ClearPrefs(pref_service);
    return;
  }
  // Avoid instantiating a store when no entries are persisted; still clear any
  // orphaned secret.
  if (pref_service->GetDict(kContextualTasksVerifiedSubmittedTabs).empty()) {
    if (!pref_service->GetString(kContextualTasksVerifiedTabsHmacKey).empty()) {
      ClearPrefs(pref_service);
    }
    return;
  }

  VerifiedSubmittedTabsStore store(pref_service, /*is_off_the_record=*/false);
  store.ClearBetween(delete_begin, delete_end);
}

// static
void VerifiedSubmittedTabsStore::RemoveMatchingUrlsFromPrefs(
    PrefService* pref_service,
    base::span<const GURL> urls,
    base::Time delete_begin,
    base::Time delete_end) {
  if (!pref_service || urls.empty() ||
      pref_service->GetDict(kContextualTasksVerifiedSubmittedTabs).empty()) {
    return;
  }

  VerifiedSubmittedTabsStore store(pref_service, /*is_off_the_record=*/false);
  store.RemoveMatchingUrls(urls, delete_begin, delete_end);
}

bool VerifiedSubmittedTabsStore::IsPersistent() const {
  return pref_service_ != nullptr;
}

void VerifiedSubmittedTabsStore::LoadFromPrefs() {
  // Require a valid 32-byte secret; discard stored entries when the secret is
  // missing or malformed so future lookups start from a clean key.
  const std::string& encoded_key =
      pref_service_->GetString(kContextualTasksVerifiedTabsHmacKey);
  std::optional<std::vector<uint8_t>> decoded_key =
      encoded_key.empty() ? std::nullopt : base::Base64Decode(encoded_key);
  if (!decoded_key.has_value() || decoded_key->size() != kHmacKeySizeBytes) {
    ClearPrefs(pref_service_);
    return;
  }
  hmac_key_ = std::move(*decoded_key);

  bool modified = false;
  for (const auto [key, value] :
       pref_service_->GetDict(kContextualTasksVerifiedSubmittedTabs)) {
    std::optional<ParsedPersistedEntry> parsed =
        ParsePersistedEntry(key, value);
    if (!parsed.has_value()) {
      modified = true;
      continue;
    }
    entries_[parsed->context_id] =
        Entry{.url_hmac = parsed->url_hmac, .timestamp = parsed->timestamp};
  }

  // Enforce TTL and entry-count bounds on startup, wiping the secret if no
  // valid entries remain.
  if (PruneExpiredEntries(base::Time::Now())) {
    modified = true;
  }
  if (entries_.size() > kMaxEntries) {
    EvictOldestIfOverLimit();
    modified = true;
  }
  if (modified || entries_.empty()) {
    PersistOrClearIfEmpty();
  }
}

void VerifiedSubmittedTabsStore::SaveToPrefs() const {
  // Never persist entries without an active secret.
  if (hmac_key_.empty()) {
    ClearPrefs(pref_service_);
    return;
  }

  base::DictValue dict;
  for (const auto& [context_id, entry] : entries_) {
    base::DictValue entry_dict;
    entry_dict.Set(kUrlHmacKey, base::Base64Encode(entry.url_hmac));
    entry_dict.Set(kTimestampKey, base::TimeToValue(entry.timestamp));
    dict.Set(base::NumberToString(context_id), std::move(entry_dict));
  }
  pref_service_->SetString(kContextualTasksVerifiedTabsHmacKey,
                           base::Base64Encode(hmac_key_));
  pref_service_->SetDict(kContextualTasksVerifiedSubmittedTabs,
                         std::move(dict));
}

void VerifiedSubmittedTabsStore::PersistOrClearIfEmpty() {
  // Wipe the HMAC secret and backing prefs whenever no entries remain so
  // future writes rotate to a fresh secret.
  if (entries_.empty()) {
    ClearHmacKey();
    if (IsPersistent()) {
      ClearPrefs(pref_service_);
    }
    return;
  }
  if (IsPersistent()) {
    SaveToPrefs();
  }
}

bool VerifiedSubmittedTabsStore::PruneExpiredEntries(base::Time now) {
  // Drop cleared-range watermarks that have already aged past the TTL so the
  // tracking vector stays bounded.
  std::erase_if(cleared_ranges_, [now](const auto& range) {
    return now - range.second >= kVerifiedSubmittedTabTtl;
  });

  // Expire entries past the 60-minute snapshot window or skewed too far into
  // the future.
  const size_t erased = base::EraseIf(entries_, [now](const auto& entry) {
    const base::Time timestamp = entry.second.timestamp;
    return timestamp > now + kMaxFutureClockSkew ||
           now - timestamp >= kVerifiedSubmittedTabTtl;
  });
  return erased > 0;
}

bool VerifiedSubmittedTabsStore::IsTimestampCleared(
    base::Time timestamp) const {
  if (!last_cleared_at_.is_null() && timestamp < last_cleared_at_) {
    return true;
  }
  return std::ranges::any_of(cleared_ranges_, [timestamp](const auto& range) {
    return timestamp >= range.first && timestamp < range.second;
  });
}

void VerifiedSubmittedTabsStore::EvictOldestIfOverLimit() {
  while (entries_.size() > kMaxEntries) {
    auto oldest = std::ranges::min_element(
        entries_, {}, [](const auto& entry) { return entry.second.timestamp; });
    entries_.erase(oldest);
  }
}

void VerifiedSubmittedTabsStore::EnsureHmacKey() {
  if (hmac_key_.size() == kHmacKeySizeBytes) {
    return;
  }
  hmac_key_.resize(kHmacKeySizeBytes);
  crypto::RandBytes(hmac_key_);
}

void VerifiedSubmittedTabsStore::ClearHmacKey() {
  if (!hmac_key_.empty()) {
    crypto::SecureZeroBuffer(hmac_key_);
    hmac_key_.clear();
  }
}

std::string VerifiedSubmittedTabsStore::CanonicalizeUrl(const GURL& url) const {
  // Canonicalize with the shared contextual-task deduplication key and fall
  // back to the ref-stripped URL spec when deduplication yields an empty key.
  std::string canonical_key =
      deduplication_helper_->ComputeURLDeduplicationKey(url, /*title=*/"");
  if (canonical_key.empty()) {
    canonical_key = url.GetWithoutRef().spec();
  }
  return canonical_key;
}

std::array<uint8_t, VerifiedSubmittedTabsStore::kUrlHmacSizeBytes>
VerifiedSubmittedTabsStore::ComputeUrlHmac(int64_t context_id,
                                           const GURL& url) const {
  // Bind the fixed-width `context_id` before the canonical URL so identical
  // URLs submitted under different context IDs persist unlinkable digests.
  crypto::hmac::HmacSigner signer(crypto::hash::HashKind::kSha256, hmac_key_);
  signer.Update(base::I64ToLittleEndian(context_id));
  const std::string canonical_key = CanonicalizeUrl(url);
  signer.Update(base::as_byte_span(canonical_key));
  std::array<uint8_t, kUrlHmacSizeBytes> digest;
  signer.Finish(digest);
  return digest;
}

bool VerifiedSubmittedTabsStore::VerifyUrlHmac(
    int64_t context_id,
    std::string_view canonical_key,
    base::span<const uint8_t, kUrlHmacSizeBytes> expected_hmac) const {
  // Verify the context-bound digest in constant time via `HmacVerifier`.
  crypto::hmac::HmacVerifier verifier(crypto::hash::HashKind::kSha256,
                                      hmac_key_);
  verifier.Update(base::I64ToLittleEndian(context_id));
  verifier.Update(base::as_byte_span(canonical_key));
  return verifier.Finish(expected_hmac);
}

}  // namespace contextual_tasks
