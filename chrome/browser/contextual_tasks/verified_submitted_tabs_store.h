// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_VERIFIED_SUBMITTED_TABS_STORE_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_VERIFIED_SUBMITTED_TABS_STORE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"

class GURL;
class PrefService;

namespace url_deduplication {
class URLDeduplicationHelper;
}  // namespace url_deduplication

namespace contextual_tasks {

// Stores verified `context_id -> {HMAC-SHA256(context_id || canonical_url_key),
// timestamp}` entries for tabs submitted by Chrome so reopened threads can
// resolve open tabs across restarts for up to 60 minutes without persisting
// plaintext URLs on disk. Off-the-record instances keep both entries and their
// HMAC secret strictly in memory.
class VerifiedSubmittedTabsStore {
 public:
  static constexpr base::TimeDelta kVerifiedSubmittedTabTtl = base::Minutes(60);
  static constexpr base::TimeDelta kMaxFutureClockSkew = base::Minutes(5);
  static constexpr size_t kMaxEntries = 100;
  static constexpr size_t kHmacKeySizeBytes = 32;
  static constexpr size_t kUrlHmacSizeBytes = 32;

  // `pref_service` may be null for in-memory-only usage. When non-null and
  // `!is_off_the_record`, `pref_service` is retained and must outlive `this`.
  VerifiedSubmittedTabsStore(PrefService* pref_service, bool is_off_the_record);
  VerifiedSubmittedTabsStore(const VerifiedSubmittedTabsStore&) = delete;
  VerifiedSubmittedTabsStore& operator=(const VerifiedSubmittedTabsStore&) =
      delete;
  ~VerifiedSubmittedTabsStore();

  // Records that Chrome submitted `url` under `context_id` at `timestamp`.
  // No-ops if `context_id` is 0, `url` is invalid, `timestamp` is null,
  // `timestamp` predates the last `ClearAll()`, or `timestamp` is expired or
  // beyond the future clock-skew tolerance.
  void Record(int64_t context_id,
              const GURL& url,
              base::Time timestamp = base::Time::Now());

  // Returns whether `context_id` has an unexpired verified entry.
  bool HasContextId(int64_t context_id);

  // Returns whether `context_id` has an unexpired verified entry whose stored
  // HMAC matches `open_tab_url`. Callers pass browser-owned open-tab URLs.
  bool MatchesUrl(int64_t context_id, const GURL& open_tab_url);

  // Removes the entry associated with `context_id`. No-ops if `context_id` is
  // 0.
  void Remove(int64_t context_id);

  // Removes entries whose submission timestamp falls in
  // `[delete_begin, delete_end)` and whose stored HMAC matches any valid URL in
  // `urls`. Clears and rotates the HMAC secret if no entries remain.
  void RemoveMatchingUrls(base::span<const GURL> urls,
                          base::Time delete_begin = base::Time::Min(),
                          base::Time delete_end = base::Time::Max());

  // Removes entries whose submission timestamp falls in
  // `[delete_begin, delete_end)` and records a cleared watermark for that range
  // so pre-clear sessions cannot resurrect wiped entries. Delegates to
  // `ClearAll()` for all-time ranges and rotates the HMAC secret if no entries
  // remain.
  void ClearBetween(base::Time delete_begin, base::Time delete_end);

  // Clears all in-memory entries and the HMAC key, records the clear watermark,
  // and clears backing prefs for persistent profiles.
  void ClearAll();

  // Clears the backing prefs on `pref_service` without instantiating a store.
  // Passing `nullptr` is a no-op.
  static void ClearPrefs(PrefService* pref_service);

  // Clears persisted entries in `[delete_begin, delete_end)` on `pref_service`
  // without instantiating a long-lived store. Rotates the HMAC secret when no
  // entries remain or when all time is cleared. Passing `nullptr` is a no-op.
  static void ClearPrefsBetween(PrefService* pref_service,
                                base::Time delete_begin,
                                base::Time delete_end);

  // Removes persisted entries matching `urls` in `[delete_begin, delete_end)`
  // on `pref_service` without instantiating a long-lived store. Passing
  // `nullptr` is a no-op.
  static void RemoveMatchingUrlsFromPrefs(
      PrefService* pref_service,
      base::span<const GURL> urls,
      base::Time delete_begin = base::Time::Min(),
      base::Time delete_end = base::Time::Max());

 private:
  struct Entry {
    std::array<uint8_t, kUrlHmacSizeBytes> url_hmac;
    base::Time timestamp;
  };

  bool IsPersistent() const;
  void LoadFromPrefs();
  void SaveToPrefs() const;
  void PersistOrClearIfEmpty();
  bool PruneExpiredEntries(base::Time now);
  bool IsTimestampCleared(base::Time timestamp) const;
  void EvictOldestIfOverLimit();
  void EnsureHmacKey();
  void ClearHmacKey();
  std::string CanonicalizeUrl(const GURL& url) const;
  std::array<uint8_t, kUrlHmacSizeBytes> ComputeUrlHmac(int64_t context_id,
                                                        const GURL& url) const;
  bool VerifyUrlHmac(
      int64_t context_id,
      std::string_view canonical_key,
      base::span<const uint8_t, kUrlHmacSizeBytes> expected_hmac) const;

  // Null for off-the-record or non-persistent stores (in-memory-only mode).
  // When non-null, must outlive `this`.
  const raw_ptr<PrefService> pref_service_;
  std::unique_ptr<url_deduplication::URLDeduplicationHelper>
      deduplication_helper_;
  // Empty until lazily generated on the first `Record()` (or after
  // `ClearAll()`); otherwise has size `kHmacKeySizeBytes`.
  std::vector<uint8_t> hmac_key_;
  // Timestamp of the most recent `ClearAll()` call; entries predating this time
  // are rejected so active pre-clear sessions cannot resurrect wiped data.
  base::Time last_cleared_at_;
  // Half-open `[begin, end)` ranges cleared by `ClearBetween()` within the
  // active TTL window; entries inside any range are rejected on `Record()`.
  std::vector<std::pair<base::Time, base::Time>> cleared_ranges_;
  // Maps `context_id` to its bound URL HMAC digest and submission timestamp,
  // bounded to at most `kMaxEntries` entries.
  base::flat_map<int64_t, Entry> entries_;
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_VERIFIED_SUBMITTED_TABS_STORE_H_
