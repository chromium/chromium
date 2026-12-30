// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/verified_submitted_tabs_store.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"
#include "base/json/json_writer.h"
#include "base/json/values_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace contextual_tasks {
namespace {

class VerifiedSubmittedTabsStoreTest : public testing::Test {
 protected:
  void SetUp() override {
    prefs_.registry()->RegisterStringPref(kContextualTasksVerifiedTabsHmacKey,
                                          "");
    prefs_.registry()->RegisterDictionaryPref(
        kContextualTasksVerifiedSubmittedTabs);
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple prefs_;
};

TEST_F(VerifiedSubmittedTabsStoreTest, RecordHasContextIdAndMatchesUrl) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL url("https://example.com/article?utm_source=test#section");
  const GURL equivalent_url("https://example.com/article?utm_source=test");
  const GURL other_url("https://example.com/other");

  EXPECT_FALSE(store.HasContextId(42));
  EXPECT_FALSE(store.MatchesUrl(42, url));

  store.Record(42, url);
  EXPECT_TRUE(store.HasContextId(42));
  EXPECT_TRUE(store.MatchesUrl(42, url));
  EXPECT_TRUE(store.MatchesUrl(42, equivalent_url));

  EXPECT_FALSE(store.HasContextId(99));
  EXPECT_FALSE(store.HasContextId(0));
  EXPECT_FALSE(store.MatchesUrl(99, url));
  EXPECT_FALSE(store.MatchesUrl(42, other_url));
  EXPECT_FALSE(store.MatchesUrl(0, url));
  EXPECT_FALSE(store.MatchesUrl(42, GURL()));

  // Re-recording the same `context_id` replaces its bound URL HMAC.
  store.Record(42, other_url);
  EXPECT_TRUE(store.HasContextId(42));
  EXPECT_FALSE(store.MatchesUrl(42, url));
  EXPECT_TRUE(store.MatchesUrl(42, other_url));

  // Invalid inputs are ignored by Record().
  store.Record(0, url);
  store.Record(77, GURL());
  EXPECT_FALSE(store.HasContextId(0));
  EXPECT_FALSE(store.HasContextId(77));
  EXPECT_FALSE(store.MatchesUrl(0, url));
  EXPECT_FALSE(store.MatchesUrl(77, GURL()));
}

TEST_F(VerifiedSubmittedTabsStoreTest, ExpiresAfterTtlAndRejectsFutureSkew) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL url("https://example.com/ttl");

  store.Record(1, url);
  task_environment_.FastForwardBy(base::Minutes(59));
  EXPECT_TRUE(store.HasContextId(1));
  EXPECT_TRUE(store.MatchesUrl(1, url));

  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(store.HasContextId(1));
  EXPECT_FALSE(store.MatchesUrl(1, url));
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());

  // Seed a future-skewed entry directly in prefs beyond the 5-minute tolerance.
  store.Record(2, url);
  base::DictValue dict =
      prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).Clone();
  ASSERT_EQ(dict.size(), 1u);
  base::DictValue* entry_dict = dict.FindDict("2");
  ASSERT_NE(entry_dict, nullptr);
  entry_dict->Set("ts",
                  base::TimeToValue(base::Time::Now() + base::Minutes(6)));
  prefs_.SetDict(kContextualTasksVerifiedSubmittedTabs, std::move(dict));

  VerifiedSubmittedTabsStore reloaded(&prefs_, /*is_off_the_record=*/false);
  EXPECT_FALSE(reloaded.HasContextId(2));
  EXPECT_FALSE(reloaded.MatchesUrl(2, url));
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
}

TEST_F(VerifiedSubmittedTabsStoreTest,
       RecordUsesProvidedTimestampAndRejectsOutOfWindowTimestamps) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL url("https://example.com/upload-ts");
  const base::Time now = base::Time::Now();

  // Invalid, already-expired, and future-skewed timestamps are ignored.
  store.Record(11, url, base::Time());
  store.Record(12, url, now - base::Minutes(60));
  store.Record(13, url, now + base::Minutes(6));
  EXPECT_FALSE(store.HasContextId(11));
  EXPECT_FALSE(store.HasContextId(12));
  EXPECT_FALSE(store.HasContextId(13));
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());

  // Recording with an upload timestamp 55 minutes in the past expires 5 minutes
  // later (60 minutes from upload, not from the Record() call).
  store.Record(10, url, now - base::Minutes(55));
  EXPECT_TRUE(store.HasContextId(10));
  EXPECT_TRUE(store.MatchesUrl(10, url));

  task_environment_.FastForwardBy(base::Minutes(4));
  EXPECT_TRUE(store.HasContextId(10));
  EXPECT_TRUE(store.MatchesUrl(10, url));

  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(store.HasContextId(10));
  EXPECT_FALSE(store.MatchesUrl(10, url));
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
}

TEST_F(VerifiedSubmittedTabsStoreTest, EvictsOldestEntriesPastMaxCap) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL first_url("https://example.com/0");

  for (int64_t i = 0;
       i < static_cast<int64_t>(VerifiedSubmittedTabsStore::kMaxEntries) + 1;
       ++i) {
    store.Record(i + 1, GURL("https://example.com/" + base::NumberToString(i)));
    task_environment_.FastForwardBy(base::Seconds(1));
  }

  EXPECT_FALSE(store.HasContextId(1));
  EXPECT_FALSE(store.MatchesUrl(1, first_url));
  const int64_t newest_id =
      static_cast<int64_t>(VerifiedSubmittedTabsStore::kMaxEntries) + 1;
  const GURL newest_url(
      "https://example.com/" +
      base::NumberToString(VerifiedSubmittedTabsStore::kMaxEntries));
  EXPECT_TRUE(store.HasContextId(newest_id));
  EXPECT_TRUE(store.MatchesUrl(newest_id, newest_url));
  EXPECT_EQ(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).size(),
            VerifiedSubmittedTabsStore::kMaxEntries);
}

TEST_F(VerifiedSubmittedTabsStoreTest, RemoveDeletesOnlyTargetedContextId) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL url_a("https://example.com/a");

  store.Record(10, url_a);
  store.Record(20, url_a);

  store.Remove(0);
  EXPECT_TRUE(store.HasContextId(10));
  EXPECT_TRUE(store.HasContextId(20));

  store.Remove(10);
  EXPECT_FALSE(store.HasContextId(10));
  EXPECT_FALSE(store.MatchesUrl(10, url_a));
  EXPECT_TRUE(store.HasContextId(20));
  EXPECT_TRUE(store.MatchesUrl(20, url_a));

  store.Remove(20);
  EXPECT_FALSE(store.HasContextId(20));
  EXPECT_FALSE(store.MatchesUrl(20, url_a));
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
}

TEST_F(VerifiedSubmittedTabsStoreTest, PersistsWithoutPlaintextUrls) {
  const GURL secret_url("https://bank.example.com/private-account-summary");
  {
    VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
    store.Record(42, secret_url);
    store.Record(43, secret_url);
  }

  const std::string& encoded_key =
      prefs_.GetString(kContextualTasksVerifiedTabsHmacKey);
  EXPECT_FALSE(encoded_key.empty());
  const base::DictValue& persisted_dict =
      prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs);
  const base::DictValue* entry_42 = persisted_dict.FindDict("42");
  const base::DictValue* entry_43 = persisted_dict.FindDict("43");
  ASSERT_NE(entry_42, nullptr);
  ASSERT_NE(entry_43, nullptr);
  // Identical URLs bound to different context IDs persist distinct digests.
  const std::optional<std::string_view> hmac_42 = entry_42->FindStr("url_hmac");
  const std::optional<std::string_view> hmac_43 = entry_43->FindStr("url_hmac");
  ASSERT_TRUE(hmac_42.has_value());
  ASSERT_TRUE(hmac_43.has_value());
  EXPECT_NE(*hmac_42, *hmac_43);
  const std::string serialized_dict =
      base::WriteJson(persisted_dict).value_or("");
  EXPECT_FALSE(serialized_dict.empty());
  EXPECT_EQ(serialized_dict.find("bank.example.com"), std::string::npos);
  EXPECT_EQ(serialized_dict.find("private-account-summary"), std::string::npos);

  VerifiedSubmittedTabsStore reloaded(&prefs_, /*is_off_the_record=*/false);
  EXPECT_TRUE(reloaded.HasContextId(42));
  EXPECT_TRUE(reloaded.MatchesUrl(42, secret_url));
  EXPECT_TRUE(reloaded.HasContextId(43));
  EXPECT_TRUE(reloaded.MatchesUrl(43, secret_url));
}

TEST_F(VerifiedSubmittedTabsStoreTest, OffTheRecordNeverWritesPrefs) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/true);
  const GURL url("https://example.com/incognito");

  store.Record(5, url);
  EXPECT_TRUE(store.HasContextId(5));
  EXPECT_TRUE(store.MatchesUrl(5, url));
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());

  store.ClearAll();
  EXPECT_FALSE(store.HasContextId(5));
  EXPECT_FALSE(store.MatchesUrl(5, url));
}

TEST_F(VerifiedSubmittedTabsStoreTest, RecoversFromCorruptPrefs) {
  const std::string valid_hmac = base::Base64Encode(std::string(32, 'h'));
  const base::Value now_value = base::TimeToValue(base::Time::Now());

  // Invalid base64 key.
  prefs_.SetString(kContextualTasksVerifiedTabsHmacKey, "not-valid-base64!!!");
  base::DictValue dict;
  base::DictValue entry;
  entry.Set("url_hmac", valid_hmac);
  entry.Set("ts", now_value.Clone());
  dict.Set("1", std::move(entry));
  prefs_.SetDict(kContextualTasksVerifiedSubmittedTabs, std::move(dict));
  {
    VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
    EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
    EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
  }

  // Valid base64 key with wrong length.
  prefs_.SetString(kContextualTasksVerifiedTabsHmacKey,
                   base::Base64Encode("too-short"));
  {
    VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
    EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
    EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
  }

  // Valid key with malformed dict entries.
  const std::string valid_key = base::Base64Encode(std::string(32, 'k'));
  prefs_.SetString(kContextualTasksVerifiedTabsHmacKey, valid_key);
  base::DictValue mixed_dict;
  mixed_dict.Set("not_numeric", now_value.Clone());
  mixed_dict.Set("0", now_value.Clone());
  mixed_dict.Set("042", now_value.Clone());
  mixed_dict.Set("11", "not-a-dict");

  base::DictValue missing_hmac;
  missing_hmac.Set("ts", now_value.Clone());
  mixed_dict.Set("12", std::move(missing_hmac));

  base::DictValue bad_hmac;
  bad_hmac.Set("url_hmac", "not-base64!!!");
  bad_hmac.Set("ts", now_value.Clone());
  mixed_dict.Set("13", std::move(bad_hmac));

  base::DictValue short_hmac;
  short_hmac.Set("url_hmac", base::Base64Encode("short"));
  short_hmac.Set("ts", now_value.Clone());
  mixed_dict.Set("14", std::move(short_hmac));

  base::DictValue missing_ts;
  missing_ts.Set("url_hmac", valid_hmac);
  mixed_dict.Set("15", std::move(missing_ts));

  base::DictValue bad_ts;
  bad_ts.Set("url_hmac", valid_hmac);
  bad_ts.Set("ts", "not-a-time");
  mixed_dict.Set("16", std::move(bad_ts));

  prefs_.SetDict(kContextualTasksVerifiedSubmittedTabs, std::move(mixed_dict));
  {
    VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
    EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
    const GURL recovered_url("https://example.com/recovered");
    store.Record(12, recovered_url);
    EXPECT_TRUE(store.HasContextId(12));
    EXPECT_TRUE(store.MatchesUrl(12, recovered_url));
  }
}

TEST_F(VerifiedSubmittedTabsStoreTest, ClearAllRotatesHmacKey) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL url("https://example.com/clear");

  store.Record(42, url);
  const std::string first_key =
      prefs_.GetString(kContextualTasksVerifiedTabsHmacKey);
  ASSERT_FALSE(first_key.empty());

  store.ClearAll();
  EXPECT_FALSE(store.HasContextId(42));
  EXPECT_FALSE(store.MatchesUrl(42, url));
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());

  store.Record(42, url);
  const std::string second_key =
      prefs_.GetString(kContextualTasksVerifiedTabsHmacKey);
  EXPECT_FALSE(second_key.empty());
  EXPECT_NE(first_key, second_key);
}

TEST_F(VerifiedSubmittedTabsStoreTest, ClearAllRejectsPreClearTimestamps) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL url("https://example.com/pre-clear");
  const base::Time pre_clear_time = base::Time::Now();

  store.Record(42, url, pre_clear_time);
  ASSERT_TRUE(store.HasContextId(42));

  task_environment_.FastForwardBy(base::Seconds(10));
  store.ClearAll();

  // Attempting to re-record a timestamp predating `ClearAll()` is rejected and
  // leaves prefs empty without generating a new HMAC key.
  store.Record(42, url, pre_clear_time);
  EXPECT_FALSE(store.HasContextId(42));
  EXPECT_FALSE(store.MatchesUrl(42, url));
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());

  // Recording a fresh timestamp at or after `ClearAll()` succeeds.
  store.Record(43, url, base::Time::Now());
  EXPECT_TRUE(store.HasContextId(43));
  EXPECT_TRUE(store.MatchesUrl(43, url));
}

TEST_F(VerifiedSubmittedTabsStoreTest,
       ClearBetweenFiltersByTimestampAndRotatesKeyWhenEmpty) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL older_url("https://example.com/older");
  const GURL newer_url("https://example.com/newer");
  const base::Time t1 = base::Time::Now();

  store.Record(1, older_url, t1);
  task_environment_.FastForwardBy(base::Minutes(10));
  const base::Time t2 = base::Time::Now();
  store.Record(2, newer_url, t2);
  const std::string initial_key =
      prefs_.GetString(kContextualTasksVerifiedTabsHmacKey);
  ASSERT_FALSE(initial_key.empty());

  // Clearing [t1 + 5m, Max) removes only the newer entry and preserves the
  // older entry and HMAC key.
  task_environment_.FastForwardBy(base::Minutes(2));
  store.ClearBetween(t1 + base::Minutes(5), base::Time::Max());
  EXPECT_TRUE(store.HasContextId(1));
  EXPECT_TRUE(store.MatchesUrl(1, older_url));
  EXPECT_FALSE(store.HasContextId(2));
  EXPECT_FALSE(store.MatchesUrl(2, newer_url));
  EXPECT_EQ(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey), initial_key);

  // Re-recording the cleared timestamp inside the deleted range is rejected,
  // while a new timestamp at or after the clear succeeds.
  store.Record(2, newer_url, t2);
  EXPECT_FALSE(store.HasContextId(2));
  store.Record(3, newer_url, base::Time::Now());
  EXPECT_TRUE(store.HasContextId(3));

  // Clearing all remaining entries empties the store and wipes/rotates the key.
  store.ClearBetween(t1, base::Time::Now() + base::Seconds(1));
  EXPECT_FALSE(store.HasContextId(1));
  EXPECT_FALSE(store.HasContextId(3));
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());

  store.Record(4, older_url, base::Time::Now());
  EXPECT_NE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey), initial_key);
}

TEST_F(VerifiedSubmittedTabsStoreTest,
       RemoveMatchingUrlsMatchesEquivalentUrlsAndRotatesKeyWhenEmpty) {
  VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
  const GURL url_a("https://example.com/article#section");
  const GURL url_a_no_ref("https://example.com/article");
  const GURL url_b("https://example.com/keep");
  const base::Time t1 = base::Time::Now();

  store.Record(10, url_a, t1);
  task_environment_.FastForwardBy(base::Minutes(5));
  const base::Time t2 = base::Time::Now();
  store.Record(20, url_a_no_ref, t2);
  store.Record(30, url_b, t2);
  const std::string initial_key =
      prefs_.GetString(kContextualTasksVerifiedTabsHmacKey);

  // Time-bounded URL removal deletes only the in-range match for `url_a`.
  const GURL urls_a[] = {url_a_no_ref};
  store.RemoveMatchingUrls(urls_a, t1 + base::Minutes(1), base::Time::Max());
  EXPECT_TRUE(store.HasContextId(10));
  EXPECT_FALSE(store.HasContextId(20));
  EXPECT_TRUE(store.HasContextId(30));
  EXPECT_EQ(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey), initial_key);

  // Unbounded URL removal clears the remaining `url_a` entry while preserving
  // `url_b`.
  store.RemoveMatchingUrls(urls_a);
  EXPECT_FALSE(store.HasContextId(10));
  EXPECT_TRUE(store.HasContextId(30));
  EXPECT_EQ(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey), initial_key);

  // Removing the last remaining URL empties the store and clears the HMAC key.
  const GURL urls_b[] = {url_b};
  store.RemoveMatchingUrls(urls_b);
  EXPECT_FALSE(store.HasContextId(30));
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
}

TEST_F(VerifiedSubmittedTabsStoreTest,
       StaticPrefHelpersFilterRangeAndUrlsWithoutInstantiatingService) {
  const GURL url_old("https://example.com/static-old");
  const GURL url_new("https://example.com/static-new");
  const base::Time t1 = base::Time::Now();
  {
    VerifiedSubmittedTabsStore store(&prefs_, /*is_off_the_record=*/false);
    store.Record(1, url_old, t1);
    task_environment_.FastForwardBy(base::Minutes(10));
    store.Record(2, url_new, base::Time::Now());
  }

  // Partial range clears only entry 2 in prefs while preserving entry 1.
  VerifiedSubmittedTabsStore::ClearPrefsBetween(&prefs_, t1 + base::Minutes(5),
                                                base::Time::Max());
  {
    VerifiedSubmittedTabsStore reloaded(&prefs_, /*is_off_the_record=*/false);
    EXPECT_TRUE(reloaded.HasContextId(1));
    EXPECT_TRUE(reloaded.MatchesUrl(1, url_old));
    EXPECT_FALSE(reloaded.HasContextId(2));
  }

  // Per-URL pref helper removes entry 1 and wipes the HMAC secret once empty.
  const GURL urls[] = {url_old};
  VerifiedSubmittedTabsStore::RemoveMatchingUrlsFromPrefs(&prefs_, urls);
  EXPECT_TRUE(prefs_.GetString(kContextualTasksVerifiedTabsHmacKey).empty());
  EXPECT_TRUE(prefs_.GetDict(kContextualTasksVerifiedSubmittedTabs).empty());
}

}  // namespace
}  // namespace contextual_tasks
