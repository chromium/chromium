// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/search_journey_tracker.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/metrics/field_trial_params.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_tasks/public/features.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/core/session_id.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace contextual_tasks {

namespace {

constexpr SessionID kSourceTab1 = SessionID::FromSerializedValue(1);
constexpr SessionID kSourceTab2 = SessionID::FromSerializedValue(2);
constexpr SessionID kSearchTab1 = SessionID::FromSerializedValue(10);
constexpr SessionID kOtherTab = SessionID::FromSerializedValue(20);
constexpr int kNavEntryId = 42;
constexpr int kOtherNavEntryId = 43;
constexpr char kSourceUrl[] = "https://example.com/doc";

void SetNonGoogleDefaultSearchProvider(
    TemplateURLService* template_url_service) {
  TemplateURLData data;
  data.SetShortName(u"NonGoogle");
  data.SetKeyword(u"nongoogle.com");
  data.SetURL("https://www.nongoogle.com/search?q={searchTerms}");
  TemplateURL* turl =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(turl);
}

AimPromoParams CreatePromoParams(std::string mstk = "token") {
  AimPromoParams params;
  params.mstk = std::move(mstk);
  params.aioh = "3";
  params.csuir = "1";
  params.sxsrf = "xsrf";
  return params;
}

void EnablePartialCopyMatch(base::test::ScopedFeatureList& feature_list,
                            base::FieldTrialParams extra_params = {}) {
  extra_params["aba_search_journeys_partial_copy_match"] = "true";
  feature_list.InitAndEnableFeatureWithParameters(kABASearchJourneys,
                                                  extra_params);
}

}  // namespace

class SearchJourneyTrackerTest : public testing::Test {
 protected:
  void SetUp() override {
    search_engines_test_environment_.template_url_service()->Load();
  }

  // Simulates the user leaving `source_tab` for `search_tab` and searching for
  // `query` there.
  void StartJourney(SessionID source_tab,
                    SessionID search_tab,
                    std::u16string_view query) {
    tracker_.OnTabDeactivated(source_tab, kNavEntryId, GURL(kSourceUrl),
                              SessionID::InvalidValue());
    tracker_.OnTabActivated(search_tab, /*nav_entry_id=*/0);
    tracker_.OnSearchNavigationCommitted(search_tab, query);
  }

  const JourneyState* GetJourney(SessionID source_tab) const {
    const auto& journeys = tracker_.GetActiveJourneysForTesting();
    auto it = journeys.find(source_tab);
    return it == journeys.end() ? nullptr : &it->second;
  }

  // Starts a journey from `kSourceTab1` to `kSearchTab1` for `query`, with
  // restore parameters labeled with `query_hints`, and returns to
  // `kSourceTab1`, where the journey's cue is eligible.
  void StartEligibleJourney(std::u16string_view query,
                            AimPromoQueryHints query_hints = {}) {
    StartJourney(kSourceTab1, kSearchTab1, query);
    ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
        kSearchTab1, query, CreatePromoParams(), query_hints));
    ASSERT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
    tracker_.OnJourneyCueEligible(kSourceTab1);
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList feature_list_{kABASearchJourneys};
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  SearchJourneyTracker tracker_{
      search_engines_test_environment_.template_url_service()};
};

TEST_F(SearchJourneyTrackerTest, NormalizeForJourneyMatchMultiLineNoSpaces) {
  // Omnibox StripJavascriptSchemas strips raw \r and \n before collapsing
  // whitespace when no space precedes the line break.
  const std::optional<uint64_t> copied =
      tracker_.NormalizeForJourneyMatchForTesting(u"apple\nbanana\r\ncherry");
  const std::optional<uint64_t> omnibox =
      tracker_.NormalizeForJourneyMatchForTesting(u"applebananacherry");
  ASSERT_TRUE(copied.has_value());
  ASSERT_TRUE(omnibox.has_value());
  EXPECT_EQ(*copied, *omnibox);
}

TEST_F(SearchJourneyTrackerTest, NormalizeForJourneyMatchMultiLineWithSpaces) {
  const std::optional<uint64_t> copied =
      tracker_.NormalizeForJourneyMatchForTesting(u"what is \n photosynthesis");
  const std::optional<uint64_t> google_web =
      tracker_.NormalizeForJourneyMatchForTesting(u"what is photosynthesis");
  ASSERT_TRUE(copied.has_value());
  ASSERT_TRUE(google_web.has_value());
  EXPECT_EQ(*copied, *google_web);
}

TEST_F(SearchJourneyTrackerTest, NormalizeForJourneyMatchWhitespaceAndCase) {
  const std::optional<uint64_t> padded =
      tracker_.NormalizeForJourneyMatchForTesting(u"  \t  RÉSUMÉ   TIPS  \n ");
  const std::optional<uint64_t> canonical =
      tracker_.NormalizeForJourneyMatchForTesting(u"résumé tips");
  ASSERT_TRUE(padded.has_value());
  ASSERT_TRUE(canonical.has_value());
  EXPECT_EQ(*padded, *canonical);
}

TEST_F(SearchJourneyTrackerTest, NormalizeForJourneyMatchShortStrings) {
  EXPECT_FALSE(tracker_.NormalizeForJourneyMatchForTesting(u"").has_value());
  EXPECT_FALSE(
      tracker_.NormalizeForJourneyMatchForTesting(u"abcd").has_value());
  EXPECT_FALSE(
      tracker_.NormalizeForJourneyMatchForTesting(u"  a\nb  ").has_value());
  EXPECT_FALSE(
      tracker_.NormalizeForJourneyMatchForTesting(u"ab   c").has_value());
  EXPECT_TRUE(
      tracker_.NormalizeForJourneyMatchForTesting(u"abcde").has_value());

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_min_query_match_length", "8"}});
  EXPECT_EQ(GetABASearchJourneysMinQueryMatchLength(), 8u);
  EXPECT_FALSE(
      tracker_.NormalizeForJourneyMatchForTesting(u"abcdefg").has_value());
  EXPECT_TRUE(
      tracker_.NormalizeForJourneyMatchForTesting(u"abcdefgh").has_value());
}

TEST_F(SearchJourneyTrackerTest, NormalizedHashUsesPerSessionSalt) {
  SearchJourneyTracker other_tracker(
      search_engines_test_environment_.template_url_service());
  const std::optional<uint64_t> hash1 =
      tracker_.NormalizeForJourneyMatchForTesting(u"quantum computing");
  const std::optional<uint64_t> hash2 =
      other_tracker.NormalizeForJourneyMatchForTesting(u"quantum computing");
  ASSERT_TRUE(hash1.has_value());
  ASSERT_TRUE(hash2.has_value());
  EXPECT_NE(*hash1, *hash2);
}

TEST_F(SearchJourneyTrackerTest, GetSearchTerms) {
  EXPECT_EQ(tracker_.GetSearchTerms(
                GURL("https://www.google.com/search?q=how+do+tides+work")),
            u"how do tides work");
}

TEST_F(SearchJourneyTrackerTest, GetSearchTermsForOtherPagesIsEmpty) {
  EXPECT_EQ(tracker_.GetSearchTerms(GURL(kSourceUrl)), u"");
  EXPECT_EQ(tracker_.GetSearchTerms(GURL("https://www.google.com/maps")), u"");
  EXPECT_EQ(tracker_.GetSearchTerms(GURL("https://www.google.com/search")),
            u"");
}

TEST_F(SearchJourneyTrackerTest, GetSearchTermsWithNonGoogleDseIsEmpty) {
  SetNonGoogleDefaultSearchProvider(
      search_engines_test_environment_.template_url_service());

  EXPECT_EQ(tracker_.GetSearchTerms(
                GURL("https://www.google.com/search?q=how+do+tides+work")),
            u"");
  EXPECT_EQ(tracker_.GetSearchTerms(
                GURL("https://www.nongoogle.com/search?q=how+do+tides+work")),
            u"");
}

TEST_F(SearchJourneyTrackerTest, MaybeAppendCopyMatchParamForCopiedQuery) {
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"How Do  Tides Work");

  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(
                GURL("https://www.google.com/search?q=how+do+tides+work")),
            GURL("https://www.google.com/search?q=how+do+tides+work&ictfc=1"));
}

TEST_F(SearchJourneyTrackerTest, MaybeAppendCopyMatchParamWithoutMatchingCopy) {
  const GURL search_url("https://www.google.com/search?q=how+do+tides+work");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url), search_url);

  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"why is the sky blue");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url), search_url);
}

TEST_F(SearchJourneyTrackerTest, MaybeAppendCopyMatchParamForOtherPages) {
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"how do tides work");

  const GURL other_url("https://example.com/search?q=how+do+tides+work");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(other_url), other_url);
}

TEST_F(SearchJourneyTrackerTest, MaybeAppendCopyMatchParamAfterTtl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"how do tides work");

  task_environment_.AdvanceClock(base::Minutes(6));
  const GURL search_url("https://www.google.com/search?q=how+do+tides+work");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url), search_url);
}

TEST_F(SearchJourneyTrackerTest,
       MaybeAppendCopyMatchParamIgnoresContextMenuSearch) {
  tracker_.OnContextMenuSearchRecorded(kOtherTab, kNavEntryId,
                                       u"how do tides work");

  const GURL search_url("https://www.google.com/search?q=how+do+tides+work");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url), search_url);
}

TEST_F(SearchJourneyTrackerTest, SkipsOversizedCopiedText) {
  // Matches `kMaxJourneyMatchTextLength` in `search_journey_tracker.cc`.
  constexpr size_t kMaxLength = 4096;

  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId,
                          std::u16string(kMaxLength + 1, u'a'));
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);

  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId,
                                       std::u16string(kMaxLength + 1, u'a'));
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);

  // Enforced against raw input length before whitespace collapsing.
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId,
                          std::u16string(kMaxLength, u' ') + u"hello");
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);

  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId,
                          std::u16string(kMaxLength, u'a'));
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 1u);
}

TEST_F(SearchJourneyTrackerTest, ArmsJourneyForCrossTabSearch) {
  StartJourney(kSourceTab1, kSearchTab1, u"how do plants make food");

  ASSERT_EQ(tracker_.GetActiveJourneysForTesting().size(), 1u);
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->source_nav_entry_id, kNavEntryId);
  EXPECT_EQ(journey->search_tab_id, kSearchTab1);
  EXPECT_EQ(journey->search_terms, u"how do plants make food");
  EXPECT_EQ(journey->search_committed_time, base::TimeTicks::Now());
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_FALSE(journey->search_tab_closed);
}

TEST_F(SearchJourneyTrackerTest, ShortQueryArmsJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"tax");

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->search_terms, u"tax");
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
}

TEST_F(SearchJourneyTrackerTest, CopyFromSourceTabLabelsJourney) {
  const std::u16string kQuery = u"quantum computing basics";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 1u);

  StartJourney(kSourceTab1, kSearchTab1, kQuery);

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kExact);
}

TEST_F(SearchJourneyTrackerTest, ContextMenuSearchFromSourceTabLabelsJourney) {
  const std::u16string kQuery = u"quantum computing basics";
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId, kQuery);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 1u);

  StartJourney(kSourceTab1, kSearchTab1, kQuery);

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(journey->is_context_menu_search);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);
}

TEST_F(SearchJourneyTrackerTest, ContextMenuSearchConsumesNonTrailingRecord) {
  const std::u16string kQuery = u"quantum computing basics";
  const std::u16string kOtherCopy = u"newer unrelated copy";
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId, kQuery);
  tracker_.OnCopyRecorded(kSourceTab2, kNavEntryId, kOtherCopy);
  ASSERT_EQ(tracker_.GetRingBufferSizeForTesting(), 2u);

  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(journey->is_context_menu_search);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 1u);

  // Without a prior clipboard copy, a subsequent search for the same query is
  // neither a context-menu search nor a copy match.
  StartJourney(kSourceTab1, kOtherTab, kQuery);
  journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_FALSE(journey->is_context_menu_search);

  // The newer record pushed after the consumed entry remains intact.
  StartJourney(kSourceTab2, kSearchTab1, kOtherCopy);
  journey = GetJourney(kSourceTab2);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kExact);
  EXPECT_FALSE(journey->is_context_menu_search);
}

TEST_F(SearchJourneyTrackerTest, ContextMenuSearchIgnoresDifferentNavEntry) {
  const std::u16string kQuery = u"quantum computing basics";
  // A stale context-menu record from an earlier navigation entry on the same
  // tab neither labels the journey nor shadows a clipboard copy.
  tracker_.OnCopyRecorded(kSourceTab1, kOtherNavEntryId, kQuery);
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kOtherNavEntryId, kQuery);
  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kExact);
  EXPECT_FALSE(journey->is_context_menu_search);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 2u);

  // Without a clipboard copy, the stale record yields no match at all.
  tracker_.OnContextMenuSearchRecorded(kSourceTab2, kOtherNavEntryId, kQuery);
  StartJourney(kSourceTab2, kOtherTab, kQuery);
  journey = GetJourney(kSourceTab2);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_FALSE(journey->is_context_menu_search);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 3u);
}

TEST_F(SearchJourneyTrackerTest,
       SourceTabNavigationPrunesStaleContextMenuRecords) {
  const std::u16string kQuery = u"quantum computing basics";
  const std::u16string kOtherQuery = u"general relativity overview";
  // Returning to `kSourceTab1` leaves it as `source_tab_` while active; a
  // navigation on the active tab should still prune its stale record.
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSourceTab1, kNavEntryId);

  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId, kQuery);
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kOtherNavEntryId, kQuery);
  tracker_.OnContextMenuSearchRecorded(kSourceTab2, kNavEntryId, kOtherQuery);
  ASSERT_EQ(tracker_.GetRingBufferSizeForTesting(), 4u);

  tracker_.OnSourceTabNavigated(kSourceTab1, kOtherNavEntryId);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 3u);

  // Navigating away on `kSourceTab2` drops its unconsumed context-menu record
  // so going back to `kNavEntryId` later does not re-match it.
  tracker_.OnSourceTabNavigated(kSourceTab2, kOtherNavEntryId);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 2u);
  StartJourney(kSourceTab2, kSearchTab1, kOtherQuery);
  const JourneyState* journey = GetJourney(kSourceTab2);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_FALSE(journey->is_context_menu_search);

  // The earlier clipboard copy on `kSourceTab1` remains intact and matches.
  StartJourney(kSourceTab1, kOtherTab, kQuery);
  journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kExact);
  EXPECT_FALSE(journey->is_context_menu_search);

  // The context-menu record for `kOtherNavEntryId` on `kSourceTab1` was kept.
  tracker_.OnTabDeactivated(kSourceTab1, kOtherNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);
  tracker_.OnSearchNavigationCommitted(kSearchTab1, kQuery);
  journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(journey->is_context_menu_search);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 1u);
}

TEST_F(SearchJourneyTrackerTest,
       SourceTabNavigationPreservesPendingCandidateContextMenuRecord) {
  const std::u16string kQuery = u"quantum computing basics";
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId, kQuery);
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);

  // A background navigation on `kSourceTab1` before `kSearchTab1` commits
  // preserves the context-menu record matching the pending candidate entry.
  tracker_.OnSourceTabNavigated(kSourceTab1, kOtherNavEntryId);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 1u);

  tracker_.OnSearchNavigationCommitted(kSearchTab1, kQuery);
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(journey->is_context_menu_search);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);
}

TEST_F(SearchJourneyTrackerTest, CopyFromOtherTabDoesNotLabelJourney) {
  const std::u16string kQuery = u"quantum computing basics";
  tracker_.OnCopyRecorded(kSourceTab2, kNavEntryId, kQuery);

  StartJourney(kSourceTab1, kSearchTab1, kQuery);

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
}

TEST_F(SearchJourneyTrackerTest, SameTabSearchIgnored) {
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSourceTab1, kNavEntryId);
  tracker_.OnSearchNavigationCommitted(kSourceTab1, u"quantum computing");

  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, SearchInBackgroundTabIgnored) {
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kOtherTab, kNavEntryId);
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"quantum computing");

  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, IneligibleSourceTabIgnored) {
  for (const char* url :
       {"http://example.com/doc", "https://www.google.com/search?q=quantum",
        "chrome://newtab/"}) {
    tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(url),
                              SessionID::InvalidValue());
    tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);
    tracker_.OnSearchNavigationCommitted(kSearchTab1, u"quantum computing");
    EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty()) << url;
  }
}

TEST_F(SearchJourneyTrackerTest, IneligibleTabKeepsEarlierSourceTab) {
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kOtherTab, kNavEntryId);
  tracker_.OnTabDeactivated(kOtherTab, kNavEntryId, GURL("chrome://newtab/"),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"quantum computing");

  EXPECT_TRUE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, LeavingSourceTabFromIneligiblePageClearsIt) {
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSourceTab1, kNavEntryId);
  tracker_.OnTabDeactivated(kSourceTab1, kOtherNavEntryId,
                            GURL("chrome://settings/"),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"quantum computing");

  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, TabOpenedFromSearchTabIsNeverSourceTab) {
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId,
                            GURL("https://example.com/result"),
                            /*opener_tab_id=*/kSearchTab1);
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"quantum computing");

  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, NewSearchInSearchTabReplacesJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"first query");
  task_environment_.AdvanceClock(base::Minutes(1));
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"second query");

  ASSERT_EQ(tracker_.GetActiveJourneysForTesting().size(), 1u);
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->search_terms, u"second query");
  EXPECT_EQ(journey->search_committed_time, base::TimeTicks::Now());
}

TEST_F(SearchJourneyTrackerTest, ReturnToSourceTab) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  tracker_.OnTabDeactivated(kSearchTab1, /*nav_entry_id=*/0,
                            GURL("https://www.google.com/search?q=quantum"),
                            SessionID::InvalidValue());

  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_TRUE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, ReturnToSourceTabOnOtherEntryDropsJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.OnTabActivated(kSourceTab1, kOtherNavEntryId));
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, ActivatingSearchTabKeepsJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0));
  EXPECT_TRUE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, IntermediateTabDropsJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.OnTabActivated(kOtherTab, kNavEntryId));
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
  EXPECT_FALSE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, IntermediateTabKeepsJourneyWhenAllowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_allow_intermediate_tabs", "true"}});
  EXPECT_TRUE(ShouldAllowABASearchJourneysIntermediateTabs());
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.OnTabActivated(kOtherTab, kNavEntryId));
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, IntermediateTabKeepsJourneyAfterCueShown) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  // Switching to another tab after the cue has already shown doesn't drop the
  // journey.
  EXPECT_FALSE(tracker_.OnTabActivated(kOtherTab, kNavEntryId));
  ASSERT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
  histogram_tester.ExpectTotalCount("ContextualTasks.SearchJourney.EndReason",
                                    0);

  // Returning to Tab A keeps the journey restorable without double-recording
  // the return.
  EXPECT_FALSE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.ReturnedToSourceTab"),
            1);
  ASSERT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  tracker_.OnJourneyRestored(kSourceTab1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kRestored, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kAnchoredMessageClicked, 1);
}

TEST_F(SearchJourneyTrackerTest, ClosingSearchTabCountsAsReturn) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  tracker_.OnTabDestroyed(kSearchTab1);

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_TRUE(journey->search_tab_closed);
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, ClosingSourceTabClearsJourney) {
  const std::u16string kQuery = u"quantum computing basics";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  ASSERT_TRUE(GetJourney(kSourceTab1));

  tracker_.OnTabDestroyed(kSourceTab1);
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);

  // The closed tab is no longer a candidate Tab A for a new search.
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"another query");
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, StoresPromoParamsForJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(),
      {AimPromoQueryHint::kEduHomework, AimPromoQueryHint::kHowToWebApp}));

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  ASSERT_TRUE(journey->promo_params.has_value());
  EXPECT_EQ(journey->promo_params->mstk, "token");
  EXPECT_EQ(journey->promo_params->aioh, "3");
  EXPECT_EQ(journey->promo_params->csuir, "1");
  EXPECT_EQ(journey->promo_params->sxsrf, "xsrf");
  EXPECT_EQ(journey->query_hints,
            AimPromoQueryHints({AimPromoQueryHint::kEduHomework,
                                AimPromoQueryHint::kHowToWebApp}));
}

TEST_F(SearchJourneyTrackerTest, NewPromoParamsReplaceEarlierOnes) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams("first"),
      {AimPromoQueryHint::kEduHomework}));

  EXPECT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams("second"), {}));

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  ASSERT_TRUE(journey->promo_params.has_value());
  EXPECT_EQ(journey->promo_params->mstk, "second");
  EXPECT_TRUE(journey->query_hints.empty());
}

TEST_F(SearchJourneyTrackerTest, PromoParamsForOtherQueryIgnored) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.OnAimPromoParamsReceived(kSearchTab1, u"another query",
                                                 CreatePromoParams(), {}));
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_FALSE(GetJourney(kSourceTab1)->promo_params.has_value());
}

TEST_F(SearchJourneyTrackerTest, PromoParamsWithoutJourneyIgnored) {
  EXPECT_FALSE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  EXPECT_FALSE(tracker_.OnAimPromoParamsReceived(
      kOtherTab, u"quantum computing", CreatePromoParams(), {}));
  EXPECT_FALSE(GetJourney(kSourceTab1)->promo_params.has_value());
}

TEST_F(SearchJourneyTrackerTest, PromoParamsWithoutMstkIgnored) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(/*mstk=*/""), {}));
  EXPECT_FALSE(GetJourney(kSourceTab1)->promo_params.has_value());
}

TEST_F(SearchJourneyTrackerTest, NewSearchInSearchTabDropsPromoParams) {
  StartJourney(kSourceTab1, kSearchTab1, u"first query");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(kSearchTab1, u"first query",
                                                CreatePromoParams(), {}));

  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"second query");

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->search_terms, u"second query");
  EXPECT_FALSE(journey->promo_params.has_value());

  // A late registration from the first results page is never paired with the
  // new query.
  EXPECT_FALSE(tracker_.OnAimPromoParamsReceived(kSearchTab1, u"first query",
                                                 CreatePromoParams(), {}));
  EXPECT_FALSE(GetJourney(kSourceTab1)->promo_params.has_value());
}

TEST_F(SearchJourneyTrackerTest, CommitForSameQueryKeepsJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  const base::TimeTicks committed_time = base::TimeTicks::Now();
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  task_environment_.AdvanceClock(base::Minutes(1));
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"quantum computing");

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_TRUE(journey->promo_params.has_value());
  EXPECT_EQ(journey->search_committed_time, committed_time);
}

TEST_F(SearchJourneyTrackerTest, ClosingSearchTabKeepsPromoParams) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  tracker_.OnTabDestroyed(kSearchTab1);
  EXPECT_FALSE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams("late"), {}));

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  ASSERT_TRUE(journey->promo_params.has_value());
  EXPECT_EQ(journey->promo_params->mstk, "token");
}

TEST_F(SearchJourneyTrackerTest, GetRestorableJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  const JourneyState* journey =
      tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey, GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, GetRestorableJourneyWithoutJourney) {
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, GetRestorableJourneyWithoutPromoParams) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
  EXPECT_TRUE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, GetRestorableJourneyAfterSourceTabChanged) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kOtherNavEntryId));
  // The journey is kept in case the user goes back to the page they left.
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, GetRestorableJourneyAfterExpiry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  task_environment_.AdvanceClock(base::Minutes(6));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, OnJourneyRestoredDropsJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  tracker_.OnJourneyRestored(kSourceTab1);
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, OnJourneyCueShownMarksJourney) {
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_FALSE(GetJourney(kSourceTab1)->cue_shown);

  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_TRUE(GetJourney(kSourceTab1)->cue_shown);
}

TEST_F(SearchJourneyTrackerTest, NewSearchInSearchTabResetsCueShown) {
  StartJourney(kSourceTab1, kSearchTab1, u"first query");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"second query");

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_FALSE(journey->cue_shown);
}

TEST_F(SearchJourneyTrackerTest, OnJourneyCueShownWithoutJourneyIsIgnored) {
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, MinWordsWithoutHintGate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_min_words_without_hint", "5"}});
  EXPECT_EQ(GetABASearchJourneysMinWordsWithoutHint(), 5u);

  // A 4-word query without hints is blocked.
  StartJourney(kSourceTab1, kSearchTab1, u"how do tides work");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"how do tides work", CreatePromoParams(), {}));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Registering a hint allows the same 4-word query.
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"how do tides work", CreatePromoParams(),
      {AimPromoQueryHint::kEduConceptual}));
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // A 5-word query is allowed even without hints.
  StartJourney(kSourceTab1, kSearchTab1, u"how do ocean tides work");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"how do ocean tides work", CreatePromoParams(), {}));
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, SuppressWhenSearchTabClosedDisabledByDefault) {
  EXPECT_FALSE(ShouldSuppressABASearchJourneysWhenSearchTabClosed());

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  tracker_.OnTabDestroyed(kSearchTab1);
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, SuppressWhenSearchTabClosedGate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_suppress_when_search_tab_closed", "true"}});
  EXPECT_TRUE(ShouldSuppressABASearchJourneysWhenSearchTabClosed());

  // While Tab B is open, the journey is restorable.
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));
  ASSERT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Closing Tab B before the cue shows suppresses restoration while keeping the
  // journey tracked.
  tracker_.OnTabDestroyed(kSearchTab1);
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_TRUE(GetJourney(kSourceTab1)->search_tab_closed);
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // If the cue already showed before Tab B closed, the journey remains
  // restorable so clicking the visible cue still works.
  StartJourney(kSourceTab2, kSearchTab1, u"quantum physics");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(kSearchTab1, u"quantum physics",
                                                CreatePromoParams(), {}));
  ASSERT_TRUE(tracker_.OnTabActivated(kSourceTab2, kNavEntryId));
  tracker_.OnJourneyCueShown(kSourceTab2, /*is_anchored_message=*/true);
  tracker_.OnTabDestroyed(kSearchTab1);
  ASSERT_TRUE(GetJourney(kSourceTab2));
  EXPECT_TRUE(GetJourney(kSourceTab2)->search_tab_closed);
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab2, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, MinSearchDwellTimeDisabledByDefault) {
  EXPECT_EQ(GetABASearchJourneysMinSearchDwellTime(), base::TimeDelta());

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, MinSearchDwellTimeGate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_min_search_dwell_time", "10s"}});
  EXPECT_EQ(GetABASearchJourneysMinSearchDwellTime(), base::Seconds(10));

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  // Below the minimum dwell threshold, restoration is suppressed while the
  // journey stays tracked.
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
  ASSERT_TRUE(GetJourney(kSourceTab1));

  task_environment_.AdvanceClock(base::Seconds(9));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // At the exact threshold, the journey becomes restorable.
  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Past the TTL, the journey still expires.
  task_environment_.AdvanceClock(GetABASearchJourneysTtl());
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, MinSearchDwellTimeNegativeClampsToZero) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_min_search_dwell_time", "-5s"}});
  EXPECT_EQ(GetABASearchJourneysMinSearchDwellTime(), base::TimeDelta());

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, MinSearchDwellTimePausesWhileOffSearchTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_min_search_dwell_time", "10s"}});

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  // Dwell for 2s on Tab B, then bounce back to Tab A.
  task_environment_.AdvanceClock(base::Seconds(2));
  tracker_.OnTabDeactivated(
      kSearchTab1, /*nav_entry_id=*/0,
      GURL("https://www.google.com/search?q=quantum+computing"),
      SessionID::InvalidValue());
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Spending 30s on Tab A does not count toward Tab B dwell time.
  task_environment_.AdvanceClock(base::Seconds(30));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Briefly revisiting Tab B for 1s (total 3s) and returning to Tab A is still
  // below the 10s threshold.
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);
  task_environment_.AdvanceClock(base::Seconds(1));
  tracker_.OnTabActivated(kSourceTab1, kNavEntryId);
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Returning to Tab B for another 7s reaches 10s of active Tab B dwell.
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);
  task_environment_.AdvanceClock(base::Seconds(7));
  tracker_.OnTabDeactivated(
      kSearchTab1, /*nav_entry_id=*/0,
      GURL("https://www.google.com/search?q=quantum+computing"),
      SessionID::InvalidValue());
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, MinSearchDwellTimeFreezesWhenSearchTabClosed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_min_search_dwell_time", "10s"},
       {"aba_search_journeys_allow_intermediate_tabs", "true"}});

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  // Close Tab B after 2s and return to Tab A.
  task_environment_.AdvanceClock(base::Seconds(2));
  tracker_.OnTabDestroyed(kSearchTab1);
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Waiting past the threshold and switching via an intermediate tab cannot
  // make a closed quick-bounce search tab eligible.
  tracker_.OnTabActivated(kOtherTab, /*nav_entry_id=*/0);
  task_environment_.AdvanceClock(base::Seconds(30));
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));

  // Closing Tab B after meeting the threshold preserves restorability.
  StartJourney(kSourceTab1, kSearchTab1, u"quantum entanglement");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum entanglement", CreatePromoParams(), {}));
  task_environment_.AdvanceClock(base::Seconds(10));
  tracker_.OnTabDestroyed(kSearchTab1);
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_TRUE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest,
       MinSearchDwellTimeExcludesIntermediateTabTime) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_min_search_dwell_time", "10s"},
       {"aba_search_journeys_allow_intermediate_tabs", "true"}});

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, u"quantum computing", CreatePromoParams(), {}));

  // Spend 2s on Tab B, then 30s on Tab C before returning to Tab A.
  task_environment_.AdvanceClock(base::Seconds(2));
  tracker_.OnTabDeactivated(
      kSearchTab1, /*nav_entry_id=*/0,
      GURL("https://www.google.com/search?q=quantum+computing"),
      SessionID::InvalidValue());
  tracker_.OnTabActivated(kOtherTab, /*nav_entry_id=*/0);
  task_environment_.AdvanceClock(base::Seconds(30));
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_FALSE(tracker_.GetRestorableJourney(kSourceTab1, kNavEntryId));
}

TEST_F(SearchJourneyTrackerTest, RecordsFunnelAndCueSliceMetrics) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  const std::u16string kQuery = u"how do ocean tides work";
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  EXPECT_EQ(
      user_action_tester.GetActionCount("ContextualTasks.SearchJourney.Armed"),
      1);

  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, kQuery, CreatePromoParams(),
      {AimPromoQueryHint::kEduHomework, AimPromoQueryHint::kHowToWebApp}));
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.PromoParamsReceived"),
            1);

  task_environment_.AdvanceClock(base::Minutes(12));
  tracker_.OnTabDestroyed(kSearchTab1);
  EXPECT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  tracker_.OnJourneyCueEligible(kSourceTab1);
  // A second OnJourneyCueEligible for the same journey does not double-count.
  tracker_.OnJourneyCueEligible(kSourceTab1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.ReturnedToSourceTab"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Eligible"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.CopyMatchType",
      SearchJourneyCopyMatchType::kNone, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.ContextMenuSearch", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.SearchTabClosed", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.WordCount", 5, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.SearchDwellTime",
      base::Minutes(12), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.Cue.Eligible.QueryHint", 2);

  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  // A second OnJourneyCueShown for the same journey does not double-count.
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/false);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Cue.Shown"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Cue.Shown.AnchoredMessage"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Cue.Shown.Chip"),
            0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Shown.CopyMatchType",
      SearchJourneyCopyMatchType::kNone, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Shown.ContextMenuSearch", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Shown.SearchTabClosed", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Shown.WordCount", 5, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SearchJourney.Cue.Shown.SearchDwellTime",
      base::Minutes(12), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.Cue.Shown.QueryHint", 2);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.SearchJourney.Cue.Shown.QueryHint",
      AimPromoQueryHint::kEduHomework, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.SearchJourney.Cue.Shown.QueryHint",
      AimPromoQueryHint::kHowToWebApp, 1);

  task_environment_.AdvanceClock(base::Minutes(3));
  tracker_.OnJourneyRestored(kSourceTab1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Cue.Clicked"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.CopyMatch2"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.ContextMenuSearch"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.EduHomework"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.HowToWebApp"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.EduConceptual"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.NoQueryHint"),
            0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Clicked.CopyMatchType",
      SearchJourneyCopyMatchType::kNone, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Clicked.ContextMenuSearch", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Clicked.SearchTabClosed", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Clicked.WordCount", 5, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SearchJourney.Cue.Clicked.SearchDwellTime",
      base::Minutes(15), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.Cue.Clicked.QueryHint", 2);
}

TEST_F(SearchJourneyTrackerTest,
       RecordsRestoredSliceActionsForCopyAndBaseline) {
  base::UserActionTester user_action_tester;

  // Clipboard copy with EduConceptual hint records CopyMatch2 and
  // EduConceptual, but not ContextMenuSearch or NoQueryHint.
  const std::u16string kCopyQuery = u"how do ocean tides work";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kCopyQuery);
  StartEligibleJourney(kCopyQuery, {AimPromoQueryHint::kEduConceptual});
  tracker_.OnJourneyRestored(kSourceTab1);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.CopyMatch2"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.ContextMenuSearch"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.EduConceptual"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.EduHomework"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.HowToWebApp"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.NoQueryHint"),
            0);

  // Baseline journey with no copy match and no hints records only NoQueryHint.
  user_action_tester.ResetCounts();
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyRestored(kSourceTab1);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.NoQueryHint"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.CopyMatch2"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.ContextMenuSearch"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.EduHomework"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.EduConceptual"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.HowToWebApp"),
            0);
}

TEST_F(SearchJourneyTrackerTest, RecordsAnchoredMessageClickedOutcome) {
  base::HistogramTester histogram_tester;
  const std::u16string kQuery = u"how do ocean tides work";
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartEligibleJourney(kQuery, {AimPromoQueryHint::kEduHomework,
                                AimPromoQueryHint::kHowToWebApp});
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  tracker_.OnJourneyRestored(kSourceTab1);

  for (const char* histogram : {
           "ContextualTasks.SearchJourney.EndReason",
           "ContextualTasks.SearchJourney.EndReason.ContextMenuSearch",
           "ContextualTasks.SearchJourney.EndReason.EduHomework",
           "ContextualTasks.SearchJourney.EndReason.HowToWebApp",
       }) {
    histogram_tester.ExpectUniqueSample(histogram,
                                        SearchJourneyEndReason::kRestored, 1);
  }
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.CopyMatch2", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.EduConceptual", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.NoQueryHint", 0);
  for (const char* histogram : {
           "ContextualTasks.SearchJourney.CueOutcome",
           "ContextualTasks.SearchJourney.CueOutcome.ContextMenuSearch",
           "ContextualTasks.SearchJourney.CueOutcome.EduHomework",
           "ContextualTasks.SearchJourney.CueOutcome.HowToWebApp",
       }) {
    histogram_tester.ExpectUniqueSample(
        histogram, SearchJourneyCueOutcome::kAnchoredMessageClicked, 1);
  }
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.CopyMatch2", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.EduConceptual", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.NoQueryHint", 0);
}

TEST_F(SearchJourneyTrackerTest,
       RecordsEndReasonSliceHistogramsBeforeEligibility) {
  base::HistogramTester histogram_tester;
  const std::u16string kCopyQuery = u"how do ocean tides work";

  // Armed journey with CopyMatch2 + EduConceptual dropped via intermediate tab
  // before returning to Tab A still records per-slice EndReason histograms.
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kCopyQuery);
  StartJourney(kSourceTab1, kSearchTab1, kCopyQuery);
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(
      kSearchTab1, kCopyQuery, CreatePromoParams(),
      {AimPromoQueryHint::kEduConceptual}));
  tracker_.OnTabActivated(kOtherTab, /*nav_entry_id=*/0);

  for (const char* histogram : {
           "ContextualTasks.SearchJourney.EndReason",
           "ContextualTasks.SearchJourney.EndReason.CopyMatch2",
           "ContextualTasks.SearchJourney.EndReason.EduConceptual",
       }) {
    histogram_tester.ExpectUniqueSample(
        histogram, SearchJourneyEndReason::kIntermediateTab, 1);
  }
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.ContextMenuSearch", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.NoQueryHint", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.SearchJourney.CueOutcome",
                                    0);
}

TEST_F(SearchJourneyTrackerTest,
       RecordsEndReasonBehavioralSlicesBeforePromoParams) {
  base::HistogramTester histogram_tester;
  const std::u16string kPrePromoCopyQuery = u"photosynthesis light reactions";

  // Armed journey ending BEFORE promo params arrive records EndReason and
  // CopyMatch2, but does not record query-hint slices (including NoQueryHint).
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kPrePromoCopyQuery);
  StartJourney(kSourceTab1, kSearchTab1, kPrePromoCopyQuery);
  tracker_.OnTabDestroyed(kSourceTab1);

  for (const char* histogram : {
           "ContextualTasks.SearchJourney.EndReason",
           "ContextualTasks.SearchJourney.EndReason.CopyMatch2",
       }) {
    histogram_tester.ExpectUniqueSample(
        histogram, SearchJourneyEndReason::kSourceTabClosed, 1);
  }
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.NoQueryHint", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.SearchJourney.CueOutcome",
                                    0);
}

TEST_F(SearchJourneyTrackerTest,
       RecordsEndReasonNoQueryHintAfterEmptyPromoParams) {
  base::HistogramTester histogram_tester;
  const std::u16string kBaselineQuery = u"quantum computing";

  // Baseline armed journey ending AFTER promo params arrive with empty hints
  // (before eligibility) records EndReason.NoQueryHint and 0 CueOutcome.
  StartJourney(kSourceTab1, kSearchTab1, kBaselineQuery);
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(kSearchTab1, kBaselineQuery,
                                                CreatePromoParams(), {}));
  tracker_.OnTabDestroyed(kSourceTab1);

  for (const char* histogram : {
           "ContextualTasks.SearchJourney.EndReason",
           "ContextualTasks.SearchJourney.EndReason.NoQueryHint",
       }) {
    histogram_tester.ExpectUniqueSample(
        histogram, SearchJourneyEndReason::kSourceTabClosed, 1);
  }
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.CopyMatch2", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.SearchJourney.CueOutcome",
                                    0);
}

TEST_F(SearchJourneyTrackerTest, RecordsAnchoredMessageCollapsedThenClicked) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  tracker_.OnJourneyCueChipClicked(kSourceTab1);
  // Clicking the chip re-shows the anchored message.
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  tracker_.OnJourneyRestored(kSourceTab1);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Cue.ChipClicked"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kAnchoredMessageCollapsedThenClicked, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome.NoQueryHint",
      SearchJourneyCueOutcome::kAnchoredMessageCollapsedThenClicked, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.CopyMatch2", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.ContextMenuSearch", 0);
}

TEST_F(SearchJourneyTrackerTest, RecordsAnchoredMessageIgnoredOutcome) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  tracker_.OnTabDestroyed(kSourceTab1);

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kSourceTabClosed,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kAnchoredMessageIgnored, 1);
}

TEST_F(SearchJourneyTrackerTest, RecordsChipClickedOutcome) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  const std::u16string kQuery = u"quantum computing basics";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartEligibleJourney(kQuery, {AimPromoQueryHint::kEduConceptual});
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/false);

  tracker_.OnJourneyCueChipClicked(kSourceTab1);
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  tracker_.OnJourneyRestored(kSourceTab1);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Cue.ChipClicked"),
            1);
  for (const char* histogram : {
           "ContextualTasks.SearchJourney.CueOutcome",
           "ContextualTasks.SearchJourney.CueOutcome.CopyMatch2",
           "ContextualTasks.SearchJourney.CueOutcome.EduConceptual",
       }) {
    histogram_tester.ExpectUniqueSample(
        histogram, SearchJourneyCueOutcome::kChipClicked, 1);
  }
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.ContextMenuSearch", 0);
}

TEST_F(SearchJourneyTrackerTest, RecordsChipIgnoredOutcomeOnExpiry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/false);

  task_environment_.AdvanceClock(base::Minutes(6));
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kExpired, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kChipIgnored, 1);
}

TEST_F(SearchJourneyTrackerTest, RecordsNoCueOutcome) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");

  tracker_.Shutdown();

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kStateCleared, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kNoCue, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome.NoQueryHint",
      SearchJourneyCueOutcome::kNoCue, 1);
}

TEST_F(SearchJourneyTrackerTest, ClearingStateRecordsExpiredJourneysAsExpired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  base::HistogramTester histogram_tester;
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  task_environment_.AdvanceClock(base::Minutes(6));
  tracker_.Shutdown();

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kExpired, 1);
}

TEST_F(SearchJourneyTrackerTest, IneligibleJourneyRecordsOnlyEndReason) {
  base::HistogramTester histogram_tester;
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  EXPECT_FALSE(tracker_.OnTabActivated(kSourceTab1, kOtherNavEntryId));

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.EndReason",
      SearchJourneyEndReason::kSourceTabNavigated, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.SearchJourney.CueOutcome",
                                    0);
}

TEST_F(SearchJourneyTrackerTest, RecordsIntermediateTabEndReason) {
  base::HistogramTester histogram_tester;
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  tracker_.OnTabActivated(kOtherTab, kNavEntryId);

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kIntermediateTab,
                                      1);
}

TEST_F(SearchJourneyTrackerTest, NewSearchInSearchTabRecordsReplaced) {
  base::HistogramTester histogram_tester;
  StartJourney(kSourceTab1, kSearchTab1, u"first query");

  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"second query");

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.EndReason",
      SearchJourneyEndReason::kReplacedByNewSearch, 1);
  EXPECT_TRUE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, NewJourneyForSourceTabRecordsReplaced) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys,
      {{"aba_search_journeys_allow_intermediate_tabs", "true"}});
  base::HistogramTester histogram_tester;
  StartJourney(kSourceTab1, kSearchTab1, u"first query");
  ASSERT_TRUE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));

  StartJourney(kSourceTab1, kOtherTab, u"second query");

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.EndReason",
      SearchJourneyEndReason::kReplacedByNewSearch, 1);
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->search_tab_id, kOtherTab);
}

TEST_F(SearchJourneyTrackerTest, ClosingSourceTabAfterTtlRecordsExpired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  base::HistogramTester histogram_tester;
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");

  task_environment_.AdvanceClock(base::Minutes(6));
  tracker_.OnTabDestroyed(kSourceTab1);

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kExpired, 1);
}

TEST_F(SearchJourneyTrackerTest, SwitchingToNonGoogleDseRecordsStateCleared) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");

  SetNonGoogleDefaultSearchProvider(
      search_engines_test_environment_.template_url_service());

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kStateCleared, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kNoCue, 1);
}

TEST_F(SearchJourneyTrackerTest, ChipClickWithoutRestoreRecordsIgnored) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  tracker_.OnJourneyCueChipClicked(kSourceTab1);
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  // The user ignores the re-shown anchored message and closes the tab.
  tracker_.OnTabDestroyed(kSourceTab1);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kAnchoredMessageIgnored, 1);
}

TEST_F(SearchJourneyTrackerTest, ReplacingEligibleJourneyRecordsCueOutcome) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"first query");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/false);

  StartJourney(kSourceTab1, kSearchTab1, u"second query");

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.EndReason",
      SearchJourneyEndReason::kReplacedByNewSearch, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kChipIgnored, 1);
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_FALSE(GetJourney(kSourceTab1)->eligible_recorded);
}

TEST_F(SearchJourneyTrackerTest, ChipClickWithoutShownCueIsIgnored) {
  base::UserActionTester user_action_tester;
  StartEligibleJourney(u"quantum computing");

  tracker_.OnJourneyCueChipClicked(kSourceTab1);
  tracker_.OnJourneyCueChipClicked(kSourceTab2);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Cue.ChipClicked"),
            0);
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_FALSE(GetJourney(kSourceTab1)->cue_chip_clicked);
}

TEST_F(SearchJourneyTrackerTest, RecordsCueDismissedMetrics) {
  base::HistogramTester histogram_tester;
  const std::u16string kQuery = u"how do ocean tides work";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartEligibleJourney(kQuery, {AimPromoQueryHint::kEduConceptual});

  // A dismissal before the cue shows isn't recorded and keeps the journey.
  tracker_.OnJourneyCueDismissed(kSourceTab1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.Cue.Dismissed.CopyMatchType", 0);
  EXPECT_TRUE(GetJourney(kSourceTab1));

  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  tracker_.OnJourneyCueDismissed(kSourceTab1);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Dismissed.CopyMatchType",
      SearchJourneyCopyMatchType::kExact, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Dismissed.ContextMenuSearch", false,
      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Dismissed.QueryHint",
      AimPromoQueryHint::kEduConceptual, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Dismissed.WordCount", 5, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.Cue.SettingsOpened.CopyMatchType", 0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kCueDismissed, 1);
  for (const char* histogram : {
           "ContextualTasks.SearchJourney.CueOutcome",
           "ContextualTasks.SearchJourney.CueOutcome.CopyMatch2",
           "ContextualTasks.SearchJourney.CueOutcome.EduConceptual",
       }) {
    histogram_tester.ExpectUniqueSample(
        histogram, SearchJourneyCueOutcome::kAnchoredMessageDismissed, 1);
  }
  EXPECT_FALSE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, RecordsChipDismissedOutcome) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/false);

  tracker_.OnJourneyCueDismissed(kSourceTab1);

  histogram_tester.ExpectUniqueSample("ContextualTasks.SearchJourney.EndReason",
                                      SearchJourneyEndReason::kCueDismissed, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kChipDismissed, 1);
  EXPECT_FALSE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, RecordsCueSettingsOpenedMetrics) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/false);

  tracker_.OnJourneyCueSuggestionsSettingsOpened(kSourceTab1);
  // Settings opened for a tab without a journey isn't recorded.
  tracker_.OnJourneyCueSuggestionsSettingsOpened(kSourceTab2);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.SettingsOpened.CopyMatchType",
      SearchJourneyCopyMatchType::kNone, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.SettingsOpened.QueryHint",
      AimPromoQueryHint::kNone, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.Cue.Dismissed.CopyMatchType", 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.EndReason",
      SearchJourneyEndReason::kCueSettingsOpened, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kChipSettingsOpened, 1);
  EXPECT_FALSE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest, RecordsAnchoredMessageSettingsOpenedOutcome) {
  base::HistogramTester histogram_tester;
  StartEligibleJourney(u"quantum computing");
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);

  tracker_.OnJourneyCueSuggestionsSettingsOpened(kSourceTab1);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.EndReason",
      SearchJourneyEndReason::kCueSettingsOpened, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome",
      SearchJourneyCueOutcome::kAnchoredMessageSettingsOpened, 1);
  EXPECT_FALSE(GetJourney(kSourceTab1));
}

TEST_F(SearchJourneyTrackerTest,
       CopyMatchDistinguishesClipboardCopyFromContextMenuSearch) {
  base::HistogramTester histogram_tester;
  const std::u16string kQuery = u"how do ocean tides work";

  // A context-menu search followed by a regular clipboard copy of the same text
  // should use the most recent record (the regular copy).
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId, kQuery);
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  ASSERT_TRUE(tracker_.OnAimPromoParamsReceived(kSearchTab1, kQuery,
                                                CreatePromoParams(), {}));

  tracker_.OnJourneyCueEligible(kSourceTab1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.CopyMatchType",
      SearchJourneyCopyMatchType::kExact, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.ContextMenuSearch", false, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.QueryHint",
      AimPromoQueryHint::kNone, 1);
  // Conversely, a clipboard copy followed by a context-menu search of the same
  // text labels the journey as a context-menu search, not a copy match.
  tracker_.OnCopyRecorded(kSourceTab2, kNavEntryId, kQuery);
  tracker_.OnContextMenuSearchRecorded(kSourceTab2, kNavEntryId, kQuery);
  StartJourney(kSourceTab2, kOtherTab, kQuery);
  const JourneyState* journey = GetJourney(kSourceTab2);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(journey->is_context_menu_search);

  // Reloading the same search tab keeps the context-menu label even though the
  // record was consumed.
  tracker_.OnSearchNavigationCommitted(kOtherTab, kQuery);
  journey = GetJourney(kSourceTab2);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(journey->is_context_menu_search);

  // A subsequent search for the same query matches the earlier clipboard copy,
  // staying consistent with `MaybeAppendCopyMatchParam()` emitting `ictfc=1`.
  const GURL search_url(
      "https://www.google.com/search?q=how+do+ocean+tides+work");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url),
            GURL("https://www.google.com/search?q=how+do+ocean+tides+work"
                 "&ictfc=1"));
  StartJourney(kSourceTab2, kSearchTab1, kQuery);
  journey = GetJourney(kSourceTab2);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kExact);
  EXPECT_FALSE(journey->is_context_menu_search);
}

TEST_F(SearchJourneyTrackerTest, JourneyTtlExpiry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing");
  ASSERT_TRUE(GetJourney(kSourceTab1));

  task_environment_.AdvanceClock(base::Minutes(6));
  EXPECT_FALSE(tracker_.OnTabActivated(kSourceTab1, kNavEntryId));
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, SourceTabTtlExpiry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  tracker_.OnTabDeactivated(kSourceTab1, kNavEntryId, GURL(kSourceUrl),
                            SessionID::InvalidValue());
  tracker_.OnTabActivated(kSearchTab1, /*nav_entry_id=*/0);

  task_environment_.AdvanceClock(base::Minutes(6));
  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"quantum computing");
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, RingBufferBoundedCapacity) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_max_ring_buffer_size", "3"}});
  EXPECT_EQ(GetABASearchJourneysMaxRingBufferSize(), 3u);

  for (int i = 0; i < 4; ++i) {
    tracker_.OnCopyRecorded(
        kSourceTab1, kNavEntryId,
        u"copied query number " + base::NumberToString16(i));
  }

  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(),
            GetABASearchJourneysMaxRingBufferSize());

  // Entry 0 was evicted; entry 3 is still present.
  StartJourney(kSourceTab1, kSearchTab1, u"copied query number 0");
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_EQ(GetJourney(kSourceTab1)->copy_match_type,
            SearchJourneyCopyMatchType::kNone);

  tracker_.OnSearchNavigationCommitted(kSearchTab1, u"copied query number 3");
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_EQ(GetJourney(kSourceTab1)->copy_match_type,
            SearchJourneyCopyMatchType::kExact);

  // Large values are capped to bound UI-thread partial-match hashing, and
  // negative values fall back to the default (10).
  {
    base::test::ScopedFeatureList huge_cap;
    huge_cap.InitAndEnableFeatureWithParameters(
        kABASearchJourneys,
        {{"aba_search_journeys_max_ring_buffer_size", "500"}});
    EXPECT_EQ(GetABASearchJourneysMaxRingBufferSize(), 50u);
  }
  {
    base::test::ScopedFeatureList negative_cap;
    negative_cap.InitAndEnableFeatureWithParameters(
        kABASearchJourneys,
        {{"aba_search_journeys_max_ring_buffer_size", "-1"}});
    EXPECT_EQ(GetABASearchJourneysMaxRingBufferSize(), 10u);
  }
}

TEST_F(SearchJourneyTrackerTest, RingBufferTtlExpiry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kABASearchJourneys, {{"aba_search_journeys_ttl", "5m"}});
  EXPECT_EQ(GetABASearchJourneysTtl(), base::Minutes(5));

  const std::u16string kQuery = u"expiring query text";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);

  task_environment_.AdvanceClock(base::Minutes(6));
  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_EQ(GetJourney(kSourceTab1)->copy_match_type,
            SearchJourneyCopyMatchType::kNone);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchDisabledByDefault) {
  base::HistogramTester histogram_tester;
  EXPECT_FALSE(IsABASearchJourneysPartialCopyMatchEnabled());
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMinRatioPercent(), 0);
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMaxQueryLength(), 0u);

  const std::u16string kCopied = u"quantum computing";
  const std::u16string kLongerQuery = u"what is quantum computing";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kCopied);

  // `ictfc=2` is not appended while the partial-match flag is off.
  const GURL search_url(
      "https://www.google.com/search?q=what+is+quantum+computing");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url), search_url);

  // Journey is not labeled as a partial copy match and emits no partial
  // histograms.
  StartJourney(kSourceTab1, kSearchTab1, kLongerQuery);
  ASSERT_TRUE(GetJourney(kSourceTab1));
  EXPECT_EQ(GetJourney(kSourceTab1)->copy_match_type,
            SearchJourneyCopyMatchType::kNone);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 0);
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchParamPrefixSuffixAndMiddle) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);
  EXPECT_TRUE(IsABASearchJourneysPartialCopyMatchEnabled());
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMinRatioPercent(), 60);
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMaxQueryLength(), 200u);

  // 17 chars copied.
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"  Quantum   Computing ");

  // Prefix added ("what is quantum computing" = 25 chars; 17/25 = 68% >= 60%).
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(GURL(
                "https://www.google.com/search?q=what+is+quantum+computing")),
            GURL("https://www.google.com/search?q=what+is+quantum+computing"
                 "&ictfc=2"));

  // Suffix added ("quantum computing basics" = 24 chars; 17/24 = 70% >= 60%).
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(GURL(
                "https://www.google.com/search?q=quantum+computing+basics")),
            GURL("https://www.google.com/search?q=quantum+computing+basics"
                 "&ictfc=2"));

  // Surrounding words ("is quantum computing real" = 25 chars; 17/25 = 68%).
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(GURL(
                "https://www.google.com/search?q=is+quantum+computing+real")),
            GURL("https://www.google.com/search?q=is+quantum+computing+real"
                 "&ictfc=2"));
}

TEST_F(SearchJourneyTrackerTest,
       PartialCopyMatchExactWinsOverMoreRecentPartial) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);
  base::HistogramTester histogram_tester;

  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId,
                          u"what is quantum computing");
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"quantum computing");

  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(GURL(
                "https://www.google.com/search?q=what+is+quantum+computing")),
            GURL("https://www.google.com/search?q=what+is+quantum+computing"
                 "&ictfc=1"));

  StartEligibleJourney(u"what is quantum computing");
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kExact);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.CopyMatchType",
      SearchJourneyCopyMatchType::kExact, 1);
}

TEST_F(SearchJourneyTrackerTest,
       PartialCopyMatchLongestWinsOverMoreRecentShorter) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);
  base::HistogramTester histogram_tester;

  // Older 24-char copy (24 / 28 = 85%) followed by newer 17-char copy
  // (17 / 28 = 60%, still meeting the default 60% threshold).
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId,
                          u"quantum computing basics");
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"quantum computing");

  EXPECT_EQ(
      tracker_.MaybeAppendCopyMatchParam(
          GURL("https://www.google.com/search?q=quantum+computing+basics+101")),
      GURL("https://www.google.com/search?q=quantum+computing+basics+101"
           "&ictfc=2"));

  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing basics 101");
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kPartial);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 85, 1);
}

TEST_F(SearchJourneyTrackerTest,
       PartialCopyMatchHandlesMultipleSameLengthCopies) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);
  base::HistogramTester histogram_tester;

  // Include a longer non-matching copy (24 chars), duplicate non-matching
  // 17-char copies, and a matching 17-char copy so length-grouped lookup must
  // skip the longer group and find the matching hash within the 17-char group.
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId,
                          u"classical physics basics");
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"machine learn 101");
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"machine learn 101");
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"quantum computing");
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"quantum computing");
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"general physics!!");

  StartJourney(kSourceTab1, kSearchTab1, u"what is quantum computing");
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kPartial);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 68, 1);
}

TEST_F(SearchJourneyTrackerTest,
       PartialCopyMatchRespectsThresholdAndNonMatches) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);

  // 15 chars copied.
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"quantum physics");

  // Exact inclusive boundary: 15 / 25 = 60% -> matches.
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(GURL(
                "https://www.google.com/search?q=why+is+my+quantum+physics")),
            GURL("https://www.google.com/search?q=why+is+my+quantum+physics"
                 "&ictfc=2"));

  // Below 60%: 15 / 26 = 57% -> no match.
  const GURL below_threshold(
      "https://www.google.com/search?q=how+to+fix+quantum+physics");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(below_threshold),
            below_threshold);

  // Trimmed query (shorter than copy) -> no match.
  const GURL shorter("https://www.google.com/search?q=quantum+phys");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(shorter), shorter);

  // Edited in the middle (not a verbatim substring) -> no match.
  const GURL edited("https://www.google.com/search?q=quantum+field+physics");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(edited), edited);

  // Lowering the Finch threshold to 50% admits the 57% match.
  base::test::ScopedFeatureList lower_threshold;
  EnablePartialCopyMatch(
      lower_threshold,
      {{"aba_search_journeys_partial_copy_match_min_ratio_percent", "50"}});
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(below_threshold),
            GURL("https://www.google.com/search?q=how+to+fix+quantum+physics"
                 "&ictfc=2"));

  // Non-positive thresholds fall back to the default (60), 1 is accepted, and
  // values above 100 are capped at 100 (matching nothing).
  for (const char* low_value : {"0", "-5"}) {
    base::test::ScopedFeatureList low_threshold;
    EnablePartialCopyMatch(
        low_threshold,
        {{"aba_search_journeys_partial_copy_match_min_ratio_percent",
          low_value}});
    EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMinRatioPercent(), 60);
    EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(below_threshold),
              below_threshold);
  }
  {
    base::test::ScopedFeatureList min_threshold;
    EnablePartialCopyMatch(
        min_threshold,
        {{"aba_search_journeys_partial_copy_match_min_ratio_percent", "1"}});
    EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMinRatioPercent(), 1);
  }
  base::test::ScopedFeatureList max_threshold;
  EnablePartialCopyMatch(
      max_threshold,
      {{"aba_search_journeys_partial_copy_match_min_ratio_percent", "150"}});
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMinRatioPercent(), 100);
  const GURL at_sixty(
      "https://www.google.com/search?q=why+is+my+quantum+physics");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(at_sixty), at_sixty);
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchRespectsMaxQueryLengthCap) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(
      feature_list,
      {{"aba_search_journeys_partial_copy_match_max_query_length", "20"}});
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMaxQueryLength(), 20u);

  // 17-char copy inside a 25-char query exceeds max_query_length (20).
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"quantum computing");
  const GURL query_25(
      "https://www.google.com/search?q=what+is+quantum+computing");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(query_25), query_25);

  // Exact inclusive boundary (query length == max_query_length == 25) matches.
  {
    base::test::ScopedFeatureList exact_cap;
    EnablePartialCopyMatch(
        exact_cap,
        {{"aba_search_journeys_partial_copy_match_max_query_length", "25"}});
    EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(query_25),
              GURL("https://www.google.com/search?q=what+is+quantum+computing"
                   "&ictfc=2"));
  }

  // Setting max_query_length to 0 disables partial matching; large values are
  // clamped to 500, and negative values fall back to the default (200).
  {
    base::test::ScopedFeatureList zero_cap;
    EnablePartialCopyMatch(
        zero_cap,
        {{"aba_search_journeys_partial_copy_match_max_query_length", "0"}});
    EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMaxQueryLength(), 0u);
    EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(query_25), query_25);
  }
  {
    base::test::ScopedFeatureList huge_cap;
    EnablePartialCopyMatch(
        huge_cap,
        {{"aba_search_journeys_partial_copy_match_max_query_length", "5000"}});
    EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMaxQueryLength(), 500u);
  }
  {
    base::test::ScopedFeatureList negative_cap;
    EnablePartialCopyMatch(
        negative_cap,
        {{"aba_search_journeys_partial_copy_match_max_query_length", "-1"}});
    EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMaxQueryLength(), 200u);
  }

  // Exact match still works even above max_query_length.
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"what is quantum computing");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(query_25),
            GURL("https://www.google.com/search?q=what+is+quantum+computing"
                 "&ictfc=1"));
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchRespectsWindowHashBudget) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(
      feature_list,
      {{"aba_search_journeys_max_ring_buffer_size", "50"},
       {"aba_search_journeys_partial_copy_match_max_query_length", "500"}});

  // Use non-ASCII characters so every sliding-window offset is hashed.
  // 23 distinct lengths (477..499) require 2 + 3 + ... + 24 = 299 window
  // hashes (exceeding the 250-hash per-lookup budget), so the shorter matching
  // copy at length 450 (90% >= 60%) is skipped once the budget runs out.
  const std::u16string query(500, u'あ');
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, std::u16string(450, u'あ'));
  for (size_t length = 477; length <= 499; ++length) {
    tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId,
                            std::u16string(length, u'い'));
  }
  StartJourney(kSourceTab1, kSearchTab1, query);
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);

  // The same length-450 copy still matches when fewer longer non-matching
  // lengths precede it (481..499 take 2 + 3 + ... + 20 = 209 hashes, within
  // the 250-hash budget).
  tracker_.OnCopyRecorded(kSourceTab2, kNavEntryId, std::u16string(450, u'あ'));
  for (size_t length = 481; length <= 499; ++length) {
    tracker_.OnCopyRecorded(kSourceTab2, kNavEntryId,
                            std::u16string(length, u'い'));
  }
  StartJourney(kSourceTab2, kOtherTab, query);
  journey = GetJourney(kSourceTab2);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kPartial);
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchRespectsAsciiWordBoundaries) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);

  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"react");
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"script");
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"error");
  tracker_.OnCopyRecorded(kOtherTab, kNavEntryId, u"quantum computing");

  // Mid-word ASCII alphanumeric matches are rejected even when >= 60%.
  for (const char* url : {
           "https://www.google.com/search?q=reaction",
           "https://www.google.com/search?q=javascript",
           "https://www.google.com/search?q=error123",
       }) {
    const GURL search_url(url);
    EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url), search_url);
  }

  // A rejected mid-word occurrence does not stop scanning for a later valid
  // boundary match in the same query (5 / 12 = 41% >= 40%).
  {
    base::test::ScopedFeatureList lower_threshold;
    EnablePartialCopyMatch(
        lower_threshold,
        {{"aba_search_journeys_partial_copy_match_min_ratio_percent", "40"}});
    EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(
                  GURL("https://www.google.com/search?q=preact+react")),
              GURL("https://www.google.com/search?q=preact+react&ictfc=2"));
  }

  // Punctuation boundaries are allowed (17 / 26 = 65% >= 60%).
  const GURL quoted(
      "https://www.google.com/search?q=%22quantum+computing%22+basics");
  EXPECT_EQ(
      tracker_.MaybeAppendCopyMatchParam(quoted),
      GURL("https://www.google.com/search?q=%22quantum+computing%22+basics"
           "&ictfc=2"));

  // Adjacent non-ASCII characters (e.g. CJK without spaces) remain allowed
  // (5 / 7 = 71% >= 60%).
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"react");
  StartJourney(kSourceTab1, kSearchTab1, u"reactとは");
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kPartial);
}

TEST_F(SearchJourneyTrackerTest,
       PartialCopyMatchIgnoresContextMenuSearchParam) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);

  tracker_.OnContextMenuSearchRecorded(kOtherTab, kNavEntryId,
                                       u"quantum computing");
  const GURL search_url(
      "https://www.google.com/search?q=what+is+quantum+computing");
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(search_url), search_url);
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchWorksWithNonAsciiCjk) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);

  // 8 CJK chars copied; 10 CJK chars searched -> 80% >= 60%.
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"量子コンピュータ");
  StartJourney(kSourceTab1, kSearchTab1, u"量子コンピュータとは");

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kPartial);
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchRecordsMetricsAndSlices) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // 17 chars copied, 25 chars searched -> floor(17 * 100 / 25) = 68%.
  const std::u16string kCopied = u"quantum computing";
  const std::u16string kQuery = u"what is quantum computing";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kCopied);
  StartEligibleJourney(kQuery, {AimPromoQueryHint::kEduConceptual});
  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  tracker_.OnJourneyRestored(kSourceTab1);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 68, 1);

  for (const char* interaction : {"Eligible", "Shown", "Clicked"}) {
    histogram_tester.ExpectUniqueSample(
        base::StrCat({"ContextualTasks.SearchJourney.Cue.", interaction,
                      ".CopyMatchType"}),
        SearchJourneyCopyMatchType::kPartial, 1);
  }

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.EndReason.PartialCopyMatch",
      SearchJourneyEndReason::kRestored, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.CopyMatch2", 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.CueOutcome.PartialCopyMatch",
      SearchJourneyCueOutcome::kAnchoredMessageClicked, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.CopyMatch2", 0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.PartialCopyMatch"),
            1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.CopyMatch2"),
            0);
}

TEST_F(SearchJourneyTrackerTest, PartialCopyMatchFromOtherTabDoesNotLabel) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);

  tracker_.OnCopyRecorded(kSourceTab2, kNavEntryId, u"quantum computing");
  StartJourney(kSourceTab1, kSearchTab1, u"what is quantum computing");

  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
}

TEST_F(SearchJourneyTrackerTest,
       PartialCopyMatchIgnoresContextMenuSearchJourney) {
  base::test::ScopedFeatureList feature_list;
  EnablePartialCopyMatch(feature_list);
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Refining a prior context-menu search does not count as a partial copy match
  // or a context-menu search.
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId,
                                       u"quantum computing");
  StartEligibleJourney(u"quantum computing basics");
  const JourneyState* journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_FALSE(journey->is_context_menu_search);

  tracker_.OnJourneyCueShown(kSourceTab1, /*is_anchored_message=*/true);
  tracker_.OnJourneyRestored(kSourceTab1);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.ContextMenuSearch", false, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.Cue.Eligible.CopyMatchType",
      SearchJourneyCopyMatchType::kNone, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.PartialCopyMatch", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.EndReason.ContextMenuSearch", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.PartialCopyMatch", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.CueOutcome.ContextMenuSearch", 0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.PartialCopyMatch"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.SearchJourney.Restored.ContextMenuSearch"),
            0);

  // An earlier shorter clipboard copy also does not turn an exact context-menu
  // search into a partial copy match.
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, u"quantum computing");
  tracker_.OnContextMenuSearchRecorded(kSourceTab1, kNavEntryId,
                                       u"quantum computing basics");
  StartJourney(kSourceTab1, kSearchTab1, u"quantum computing basics");
  journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(journey->is_context_menu_search);

  // Once consumed, a later search for the same query matches the earlier
  // shorter clipboard copy, consistent with `ictfc=2`.
  EXPECT_EQ(tracker_.MaybeAppendCopyMatchParam(GURL(
                "https://www.google.com/search?q=quantum+computing+basics")),
            GURL("https://www.google.com/search?q=quantum+computing+basics"
                 "&ictfc=2"));
  StartJourney(kSourceTab1, kOtherTab, u"quantum computing basics");
  journey = GetJourney(kSourceTab1);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->copy_match_type, SearchJourneyCopyMatchType::kPartial);
  EXPECT_FALSE(journey->is_context_menu_search);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 70, 1);
}

TEST_F(SearchJourneyTrackerTest, CopyMatchTypeRecordsExactAndNone) {
  base::HistogramTester histogram_tester;

  StartEligibleJourney(u"how do tides work");
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.SearchJourney.Cue.Eligible.CopyMatchType",
      SearchJourneyCopyMatchType::kNone, 1);

  const std::u16string kCopied = u"quantum computing";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kCopied);
  StartEligibleJourney(kCopied);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.SearchJourney.Cue.Eligible.CopyMatchType",
      SearchJourneyCopyMatchType::kExact, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.Cue.Eligible.CopyMatchType", 2);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SearchJourney.PartialCopyMatchRatio", 0);
}

TEST_F(SearchJourneyTrackerTest, FeatureParamsZeroWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kABASearchJourneys);
  EXPECT_EQ(GetABASearchJourneysTtl(), base::TimeDelta());
  EXPECT_EQ(GetABASearchJourneysMaxRingBufferSize(), 0u);
  EXPECT_EQ(GetABASearchJourneysMinQueryMatchLength(), 0u);
  EXPECT_EQ(GetABASearchJourneysMinWordsWithoutHint(), 0u);
  EXPECT_EQ(GetABASearchJourneysMinSearchDwellTime(), base::TimeDelta());
  EXPECT_FALSE(ShouldAllowABASearchJourneysIntermediateTabs());
  EXPECT_FALSE(ShouldSuppressABASearchJourneysWhenSearchTabClosed());
  EXPECT_FALSE(IsABASearchJourneysPartialCopyMatchEnabled());
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMinRatioPercent(), 0);
  EXPECT_EQ(GetABASearchJourneysPartialCopyMatchMaxQueryLength(), 0u);
  EXPECT_FALSE(
      tracker_.NormalizeForJourneyMatchForTesting(u"valid query").has_value());
}

TEST_F(SearchJourneyTrackerTest, NonGoogleDseDoesNotRecordOrArm) {
  SetNonGoogleDefaultSearchProvider(
      search_engines_test_environment_.template_url_service());

  const std::u16string kQuery = u"query with non-google dse";
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);

  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
}

TEST_F(SearchJourneyTrackerTest, SwitchingToNonGoogleDseClearsTrackedState) {
  const std::u16string kQuery = u"query before dse switch";
  const std::optional<uint64_t> hash_before =
      tracker_.NormalizeForJourneyMatchForTesting(kQuery);
  ASSERT_TRUE(hash_before.has_value());
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  ASSERT_EQ(tracker_.GetRingBufferSizeForTesting(), 1u);
  ASSERT_EQ(tracker_.GetActiveJourneysForTesting().size(), 1u);

  SetNonGoogleDefaultSearchProvider(
      search_engines_test_environment_.template_url_service());

  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
  const std::optional<uint64_t> hash_after =
      tracker_.NormalizeForJourneyMatchForTesting(kQuery);
  ASSERT_TRUE(hash_after.has_value());
  EXPECT_NE(*hash_before, *hash_after);
}

TEST_F(SearchJourneyTrackerTest, ShutdownClearsAllState) {
  const std::u16string kQuery = u"query before shutdown";
  const std::optional<uint64_t> hash_before =
      tracker_.NormalizeForJourneyMatchForTesting(kQuery);
  ASSERT_TRUE(hash_before.has_value());
  tracker_.OnCopyRecorded(kSourceTab1, kNavEntryId, kQuery);
  StartJourney(kSourceTab1, kSearchTab1, kQuery);
  ASSERT_FALSE(tracker_.GetActiveJourneysForTesting().empty());

  tracker_.Shutdown();
  EXPECT_EQ(tracker_.GetRingBufferSizeForTesting(), 0u);
  EXPECT_TRUE(tracker_.GetActiveJourneysForTesting().empty());
  const std::optional<uint64_t> hash_after =
      tracker_.NormalizeForJourneyMatchForTesting(kQuery);
  ASSERT_TRUE(hash_after.has_value());
  EXPECT_NE(*hash_before, *hash_after);
}

TEST(SearchJourneyTrackerFactoryTest, FeatureDisabled) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kABASearchJourneys);

  TestingProfile profile;
  EXPECT_EQ(SearchJourneyTrackerFactory::GetForProfile(&profile), nullptr);
}

TEST(SearchJourneyTrackerFactoryTest, EnabledForRegularProfileNotIncognito) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kABASearchJourneys);

  TestingProfile profile;
  EXPECT_NE(SearchJourneyTrackerFactory::GetForProfile(&profile), nullptr);

  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(SearchJourneyTrackerFactory::GetForProfile(otr_profile), nullptr);
}

}  // namespace contextual_tasks
