// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_cap_tracker_service.h"

#import <atomic>
#import <cstdint>
#import <limits>
#import <memory>
#import <string>
#import <utility>

#import "base/json/values_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time_override.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_cap_tracker_service_factory.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace contextual_cueing {

namespace {

// Keys stored in `prefs::kIOSContextualCueingCapState`.
constexpr char kGlobalShownTimestampsKey[] = "global_shown_timestamps";
constexpr char kShownBackoffEndTimeKey[] = "shown_backoff_end_time";
constexpr char kDismissBackoffEndTimeKey[] = "dismiss_backoff_end_time";
constexpr char kClickBackoffEndTimeKey[] = "click_backoff_end_time";
constexpr char kConsecutiveShownWithoutInteractionKey[] =
    "consecutive_shown_without_interaction";
constexpr char kConsecutiveDismissalsKey[] = "consecutive_dismissals";

}  // namespace

class ContextualCueingCapTrackerServiceTest : public PlatformTest {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(ContextualCueingCapTrackerServiceTest, BasicCanShowNudge) {
  ContextualCueingCapTrackerService service;
  EXPECT_EQ(service.CanShowNudge(GURL("https://example.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, InvalidUrlRejected) {
  ContextualCueingCapTrackerService service;
  EXPECT_EQ(service.CanShowNudge(GURL("chrome://version")),
            ContextualCueingDecision::kUrlNotEligible);
  EXPECT_EQ(service.CanShowNudge(GURL("invalid")),
            ContextualCueingDecision::kUrlNotEligible);
}

TEST_F(ContextualCueingCapTrackerServiceTest, PageSpacingEnforced) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 2;
  config.min_time_between_nudges = base::TimeDelta();
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);

  service.RecordCueShown(url);

  // Immediately after showing a cue, page spacing constraint fails.
  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue);

  // Navigate 1 page: 1st quiet page.
  service.RecordPageNavigation();
  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue);

  // Navigate 2nd page: 2nd quiet page.
  service.RecordPageNavigation();
  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue);

  // Navigate 3rd page: 2 quiet pages have occurred, next page is allowed.
  service.RecordPageNavigation();
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, TimeSpacingEnforced) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::Minutes(10);
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  service.RecordCueShown(url);

  // Blocked because not enough time has passed.
  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);

  // Fast forward 5 minutes.
  task_environment_.FastForwardBy(base::Minutes(5));
  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);

  // Fast forward 6 more minutes (11 total).
  task_environment_.FastForwardBy(base::Minutes(6));
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, GlobalCapEnforced) {
  ContextualCueingCapTrackerService::Config config;
  config.global_cap_count = 2;
  config.origin_cap_count = 5;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  config.global_duration = base::Hours(8);
  ContextualCueingCapTrackerService service(config);

  service.RecordCueShown(GURL("https://a.com"));
  task_environment_.FastForwardBy(base::Minutes(1));
  service.RecordCueShown(GURL("https://b.com"));
  task_environment_.FastForwardBy(base::Minutes(1));

  // Reached global limit of 2.
  EXPECT_EQ(service.CanShowNudge(GURL("https://c.com")),
            ContextualCueingDecision::kTooManyCuesShownToTheUser);

  // Fast forward 9 hours.
  task_environment_.FastForwardBy(base::Hours(9));
  EXPECT_EQ(service.CanShowNudge(GURL("https://c.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, OriginCapEnforced) {
  ContextualCueingCapTrackerService::Config config;
  config.global_cap_count = 10;
  config.origin_cap_count = 1;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  config.origin_duration = base::Hours(4);
  ContextualCueingCapTrackerService service(config);

  service.RecordCueShown(GURL("https://example.com/item1"));
  task_environment_.FastForwardBy(base::Minutes(1));

  // example.com is now capped.
  EXPECT_EQ(service.CanShowNudge(GURL("https://example.com/item2")),
            ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin);

  // A different domain should still be allowed.
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kSuccess);

  // Fast forward 5 hours to clear origin cap.
  task_environment_.FastForwardBy(base::Hours(5));
  EXPECT_EQ(service.CanShowNudge(GURL("https://example.com/item2")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, DismissalBackoffEnforced) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  config.base_dismiss_backoff_time = base::Hours(12);
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  service.RecordCueDismissed(url);

  // Blocked due to dismissal backoff.
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);

  // Fast forward 6 hours (still in cooldown).
  task_environment_.FastForwardBy(base::Hours(6));
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);

  // Fast forward past the 12 hours mark.
  task_environment_.FastForwardBy(base::Hours(7));
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, ClickBackoffEnforced) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  config.click_backoff_time = base::Hours(1);
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  service.RecordCueClicked(url);

  // Blocked due to click backoff.
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kNotEnoughTimeSinceLastClick);

  // Fast forward 65 minutes.
  task_environment_.FastForwardBy(base::Minutes(65));
  EXPECT_EQ(service.CanShowNudge(GURL("https://other.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       ExponentialDismissalBackoffPreservedAcrossCueShown) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  config.base_dismiss_backoff_time = base::Hours(10);
  config.dismiss_backoff_multiplier_base = 2.0;
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");

  // 1st dismissal: backoff is 10h * 2^0 = 10h.
  service.RecordCueDismissed(url);
  task_environment_.FastForwardBy(base::Hours(11));
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);

  // A cue is shown on another page without being clicked.
  // Showing a cue must NOT reset the dismissal backoff tier.
  service.RecordCueShown(GURL("https://other.com"));

  // 2nd dismissal: backoff should be 10h * 2^1 = 20h.
  service.RecordCueDismissed(url);
  task_environment_.FastForwardBy(base::Hours(15));
  // 15 hours passed, which is less than 20 hours, so still in backoff.
  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);

  // Fast forward remaining 6 hours (21 total).
  task_environment_.FastForwardBy(base::Hours(6));
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);

  // When user clicks a cue, dismissal backoff count resets.
  service.RecordCueClicked(url);
  task_environment_.FastForwardBy(config.click_backoff_time + base::Minutes(1));

  // Next dismissal returns to tier 0 (10h).
  service.RecordCueDismissed(url);
  task_environment_.FastForwardBy(base::Hours(11));
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       TimestampQueueRecordsTimeWhenCapCountZero) {
  ContextualCueingCapTrackerService::Config config;
  config.global_cap_count = 0;  // Unlimited cap.
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  ContextualCueingCapTrackerService service(config);

  EXPECT_FALSE(service.GetMostRecentNudgeTime().has_value());
  service.RecordCueShown(GURL("https://example.com"));
  EXPECT_TRUE(service.GetMostRecentNudgeTime().has_value());
}

TEST_F(ContextualCueingCapTrackerServiceTest, OriginLRUCacheEviction) {
  ContextualCueingCapTrackerService::Config config;
  config.visited_origins_limit = 2;
  config.origin_cap_count = 1;
  config.origin_duration = base::Hours(4);
  config.global_cap_count = 100;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  ContextualCueingCapTrackerService service(config);

  const GURL url_a("https://a.com");
  const GURL url_b("https://b.com");
  const GURL url_c("https://c.com");

  service.RecordCueShown(url_a);
  task_environment_.FastForwardBy(base::Minutes(1));
  service.RecordCueShown(url_b);
  task_environment_.FastForwardBy(base::Minutes(1));

  // Both a.com and b.com are capped.
  EXPECT_EQ(service.CanShowNudge(url_a),
            ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin);
  EXPECT_EQ(service.CanShowNudge(url_b),
            ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin);

  // Record cue on c.com. This evicts a.com (the least recently used origin).
  service.RecordCueShown(url_c);
  task_environment_.FastForwardBy(base::Minutes(1));

  // a.com was evicted from the LRU cache, so it can show a cue again.
  EXPECT_EQ(service.CanShowNudge(url_a), ContextualCueingDecision::kSuccess);
  // b.com and c.com are still in the cache and capped.
  EXPECT_EQ(service.CanShowNudge(url_b),
            ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin);
  EXPECT_EQ(service.CanShowNudge(url_c),
            ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       DisableFrequencyCappingAndBackoff) {
  ContextualCueingCapTrackerService::Config config;
  config.disable_frequency_capping_and_backoff = true;
  config.global_cap_count = 1;
  config.origin_cap_count = 1;
  config.min_page_count_between_nudges = 10;
  config.min_time_between_nudges = base::Hours(1);
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  service.RecordCueShown(url);

  // All constraints are bypassed when disable_frequency_capping_and_backoff is
  // true.
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, DefaultConfigValues) {
  ContextualCueingCapTrackerService service;
  const GURL url1("https://domain1.com");
  const GURL url2("https://domain2.com");
  const GURL url3("https://domain3.com");
  const GURL url4("https://domain4.com");
  const GURL url5("https://domain5.com");

  auto satisfy_page_spacing = [&]() {
    for (size_t i = 0; i <= 10; ++i) {
      service.RecordPageNavigation();
    }
  };

  // 1st cue shown on url1.
  service.RecordCueShown(url1);
  // Default config requires 10 quiet page loads.
  EXPECT_EQ(service.CanShowNudge(url1),
            ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue);
  satisfy_page_spacing();

  // Page spacing satisfied, but 1 cue per origin & 1st ignore cooldown active.
  EXPECT_EQ(service.CanShowNudge(url1),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);

  // Fast forward past 1st ignore cooldown (60 mins).
  task_environment_.FastForwardBy(base::Minutes(61));
  EXPECT_EQ(service.CanShowNudge(url2), ContextualCueingDecision::kSuccess);

  // Global cap of 4 cues per 24 hours: record 3 more cues with page spacing.
  service.RecordCueShown(url2);
  satisfy_page_spacing();
  task_environment_.FastForwardBy(base::Minutes(95));  // 2nd ignore: 90m
  EXPECT_EQ(service.CanShowNudge(url3), ContextualCueingDecision::kSuccess);

  service.RecordCueShown(url3);
  satisfy_page_spacing();
  task_environment_.FastForwardBy(base::Minutes(140));  // 3rd ignore: 135m
  EXPECT_EQ(service.CanShowNudge(url4), ContextualCueingDecision::kSuccess);

  service.RecordCueShown(url4);
  satisfy_page_spacing();

  // 4 cues recorded across 24h: 5th cue is blocked by global cap after 4th
  // ignore cooldown (202.5m).
  task_environment_.FastForwardBy(base::Minutes(210));
  EXPECT_EQ(service.CanShowNudge(url5),
            ContextualCueingDecision::kTooManyCuesShownToTheUser);

  // Fast forward past 24 hours.
  task_environment_.FastForwardBy(base::Hours(24));
  EXPECT_EQ(service.CanShowNudge(url5), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, ExponentialIgnoreBackoff) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::Minutes(60);
  config.ignore_backoff_multiplier_base = 1.5;
  config.click_backoff_time = base::Minutes(30);
  config.global_cap_count = 100;
  ContextualCueingCapTrackerService service(config);

  const GURL url1("https://a.com");
  const GURL url2("https://b.com");
  const GURL url3("https://c.com");
  const GURL url4("https://d.com");

  // 1st ignore: 60m * 1.5^0 = 60m.
  service.RecordCueShown(url1);
  task_environment_.FastForwardBy(base::Minutes(45));
  EXPECT_EQ(service.CanShowNudge(url2),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);
  task_environment_.FastForwardBy(base::Minutes(20));  // 65m total
  EXPECT_EQ(service.CanShowNudge(url2), ContextualCueingDecision::kSuccess);

  // 2nd ignore: 60m * 1.5^1 = 90m.
  service.RecordCueShown(url2);
  task_environment_.FastForwardBy(base::Minutes(75));
  EXPECT_EQ(service.CanShowNudge(url3),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);
  task_environment_.FastForwardBy(base::Minutes(20));  // 95m total
  EXPECT_EQ(service.CanShowNudge(url3), ContextualCueingDecision::kSuccess);

  // 3rd cue: user clicks it. Click backoff is 30 mins, and resets ignore tier.
  service.RecordCueShown(url3);
  service.RecordCueClicked(url3);
  task_environment_.FastForwardBy(base::Minutes(15));
  EXPECT_EQ(service.CanShowNudge(url4),
            ContextualCueingDecision::kNotEnoughTimeSinceLastClick);
  task_environment_.FastForwardBy(base::Minutes(20));  // 35m total
  EXPECT_EQ(service.CanShowNudge(url4), ContextualCueingDecision::kSuccess);

  // Next cue shown: backoff starts from tier 0 again (60m).
  service.RecordCueShown(url4);
  task_environment_.FastForwardBy(base::Minutes(65));
  EXPECT_EQ(service.CanShowNudge(GURL("https://e.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       DismissalResetsIgnoreBackoffTier) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::Minutes(60);
  config.ignore_backoff_multiplier_base = 1.5;
  config.base_dismiss_backoff_time = base::Hours(12);
  config.global_cap_count = 100;
  ContextualCueingCapTrackerService service(config);

  const GURL url1("https://a.com");
  const GURL url2("https://b.com");
  const GURL url3("https://c.com");

  // 1st cue shown: ignore backoff is 60m.
  service.RecordCueShown(url1);
  task_environment_.FastForwardBy(base::Minutes(65));

  // 2nd cue shown and dismissed: dismissal backoff is 12h, and resets ignore
  // tier.
  service.RecordCueShown(url2);
  service.RecordCueDismissed(url2);
  task_environment_.FastForwardBy(base::Hours(13));

  // Next cue shown after dismissal should start at tier 0 ignore backoff (60m).
  service.RecordCueShown(url3);
  task_environment_.FastForwardBy(base::Minutes(45));
  EXPECT_EQ(service.CanShowNudge(GURL("https://d.com")),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);
  task_environment_.FastForwardBy(base::Minutes(20));  // 65m total
  EXPECT_EQ(service.CanShowNudge(GURL("https://d.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       ZeroVisitedOriginsLimitDoesNotCrash) {
  ContextualCueingCapTrackerService::Config config;
  config.visited_origins_limit = 0;  // Origin tracking disabled.
  config.global_cap_count = 10;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);
  // Recording a cue shown with limit 0 must safely no-op origin tracking
  // instead of crashing.
  service.RecordCueShown(url);
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       DismissalOverridesIgnoreWithDismissalBackoff) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::Minutes(60);
  config.base_dismiss_backoff_time = base::Minutes(5);
  config.origin_duration = base::Minutes(5);
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  service.RecordCueShown(url);
  // User immediately dismisses.
  service.RecordCueDismissed(url);

  // 3 minutes pass: dismissal backoff (5 mins) is still active.
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);

  // 3 more minutes pass (6 mins total): dismissal backoff (5 mins) and origin
  // cap (5 mins) have expired.
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       LargeConsecutiveDismissalsNoOverflow) {
  ContextualCueingCapTrackerService::Config config;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  config.base_dismiss_backoff_time = base::Hours(24);
  config.dismiss_backoff_multiplier_base = 2.0;
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  // Simulate 50 consecutive dismissals (which would overflow if uncapped).
  for (int i = 0; i < 50; ++i) {
    service.RecordCueDismissed(url);
  }

  EXPECT_EQ(service.CanShowNudge(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);

  // Clicking a cue resets consecutive dismissals back to 0.
  service.RecordCueClicked(url);
  task_environment_.FastForwardBy(config.click_backoff_time + base::Minutes(1));

  // Next dismissal starts from tier 0 again (24h).
  service.RecordCueDismissed(url);
  task_environment_.FastForwardBy(base::Hours(25));
  EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest, FactoryGetForProfile) {
  TestProfileIOS::Builder builder;
  auto profile = std::move(builder).Build();

  ContextualCueingCapTrackerService* service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile.get());
  EXPECT_NE(service, nullptr);

  // Off-the-record profile should not instantiate the service.
  ProfileIOS* otr_profile = profile->GetOffTheRecordProfile();
  ContextualCueingCapTrackerService* otr_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(otr_profile);
  EXPECT_EQ(otr_service, nullptr);
}

TEST_F(ContextualCueingCapTrackerServiceTest, FinchParamOverrides) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kGeminiContextualSuggestionsCues,
      {
          {kGlobalCapCount.name, "2"},
          {kGlobalCapDuration.name, "12h"},
          {kOriginCapCount.name, "3"},
          {kOriginCapDuration.name, "2h"},
          {kVisitedOriginsLimit.name, "50"},
          {kMinPageCountBetweenNudges.name, "3"},
          {kMinTimeBetweenNudges.name, "15m"},
          {kIgnoreBackoffMultiplierBase.name, "2.5"},
          {kMaxIgnoreBackoffTime.name, "48h"},
          {kBaseDismissBackoffTime.name, "6h"},
          {kDismissBackoffMultiplierBase.name, "3.0"},
          {kMaxDismissBackoffTime.name, "240h"},
          {kClickBackoffTime.name, "10m"},
          {kDisableFrequencyCappingAndBackoff.name, "false"},
          {kMaxConsecutiveMessageIgnores.name, "4"},
          {kForceMessageUiOnly.name, "true"},
          {kForceOmniboxChipUiOnly.name, "false"},
      });

  ContextualCueingCapTrackerService service;
  const auto& config = service.config();
  EXPECT_EQ(config.global_cap_count, 2u);
  EXPECT_EQ(config.global_duration, base::Hours(12));
  EXPECT_EQ(config.origin_cap_count, 3u);
  EXPECT_EQ(config.origin_duration, base::Hours(2));
  EXPECT_EQ(config.visited_origins_limit, 50u);
  EXPECT_EQ(config.min_page_count_between_nudges, 3u);
  EXPECT_EQ(config.min_time_between_nudges, base::Minutes(15));
  EXPECT_DOUBLE_EQ(config.ignore_backoff_multiplier_base, 2.5);
  EXPECT_EQ(config.max_ignore_backoff_time, base::Hours(48));
  EXPECT_EQ(config.base_dismiss_backoff_time, base::Hours(6));
  EXPECT_DOUBLE_EQ(config.dismiss_backoff_multiplier_base, 3.0);
  EXPECT_EQ(config.max_dismiss_backoff_time, base::Hours(240));
  EXPECT_EQ(config.click_backoff_time, base::Minutes(10));
  EXPECT_FALSE(config.disable_frequency_capping_and_backoff);
  EXPECT_EQ(config.max_consecutive_message_ignores, 4u);
  EXPECT_TRUE(config.force_message_ui_only);
  EXPECT_FALSE(config.force_omnibox_chip_ui_only);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       ThreeConsecutiveMessageIgnoresSwitchesToOmniboxPerVertical) {
  ContextualCueingCapTrackerService::Config config;
  config.disable_frequency_capping_and_backoff = true;
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  const auto kEdu = page_content_annotations::CategoryType::kEducation;
  const auto kShop = page_content_annotations::CategoryType::kShopping;

  // Initially both verticals start on Message UI.
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kShop),
            ContextualCueUiType::kMessage);

  // 1st Message shown and ignored for Education.
  service.RecordCueShown(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);

  // 2nd Message shown and ignored for Education.
  service.RecordCueShown(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);

  // 3rd Message shown and ignored for Education -> switches to Omnibox Chip.
  service.RecordCueShown(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kOmniboxChip);

  // Shopping vertical is unaffected and still uses Message UI.
  EXPECT_EQ(service.GetCueUiTypeForCategory(kShop),
            ContextualCueUiType::kMessage);

  // Once Education has switched to Omnibox Chip, even clicking the Omnibox
  // Chip on the 4th cue does not switch back to Message UI.
  service.RecordCueShown(url, kEdu);
  service.RecordCueClicked(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kOmniboxChip);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       AcceptingMessageKeepsShowingMessageUntilDismissedOrIgnoredThreeTimes) {
  ContextualCueingCapTrackerService::Config config;
  config.disable_frequency_capping_and_backoff = true;
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  const auto kEdu = page_content_annotations::CategoryType::kEducation;

  // Ignore 1st and 2nd Messages.
  service.RecordCueShown(url, kEdu);
  service.RecordCueShown(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);

  // 3rd Message is shown, and the user accepts (clicks) it.
  service.RecordCueShown(url, kEdu);
  service.RecordCueClicked(url, kEdu);

  // Because the user accepted the 3rd Message, Message UI is shown on the 4th
  // cue.
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);
  service.RecordCueShown(url, kEdu);

  // Accepting the 4th Message continues to show Message UI on subsequent cues.
  service.RecordCueClicked(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);

  // 5th Message is shown: 1st consecutive ignore.
  service.RecordCueShown(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);

  // 6th Message is shown: 2nd consecutive ignore.
  service.RecordCueShown(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);

  // 7th Message is shown: 3rd consecutive ignore -> switches to Omnibox Chip.
  service.RecordCueShown(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kOmniboxChip);

  // Once switched to Omnibox Chip, clicking the chip never switches back to
  // Message UI.
  service.RecordCueShown(url, kEdu);
  service.RecordCueClicked(url, kEdu);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kOmniboxChip);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       DismissingMessageOnceSwitchesToOmniboxPermanently) {
  ContextualCueingCapTrackerService::Config config;
  config.disable_frequency_capping_and_backoff = true;
  ContextualCueingCapTrackerService service(config);

  const GURL url("https://example.com");
  const auto kShop = page_content_annotations::CategoryType::kShopping;

  EXPECT_EQ(service.GetCueUiTypeForCategory(kShop),
            ContextualCueUiType::kMessage);

  service.RecordCueShown(url, kShop);
  service.RecordCueDismissed(url, kShop);

  // Immediately switches to Omnibox Chip UI.
  EXPECT_EQ(service.GetCueUiTypeForCategory(kShop),
            ContextualCueUiType::kOmniboxChip);

  // Clicking subsequent Omnibox Chips never switches back to Message UI.
  service.RecordCueShown(url, kShop);
  service.RecordCueClicked(url, kShop);
  EXPECT_EQ(service.GetCueUiTypeForCategory(kShop),
            ContextualCueUiType::kOmniboxChip);

  // Calling RecordCueDismissed when an Omnibox Chip is shown does not apply the
  // 24-hour dismissal backoff.
  ContextualCueingCapTrackerService::Config backoff_config;
  backoff_config.min_page_count_between_nudges = 0;
  backoff_config.min_time_between_nudges = base::Minutes(60);
  backoff_config.base_dismiss_backoff_time = base::Hours(24);
  backoff_config.force_omnibox_chip_ui_only = true;
  ContextualCueingCapTrackerService chip_service(backoff_config);
  chip_service.RecordCueShown(GURL("https://a.com"), kShop);
  chip_service.RecordCueDismissed(GURL("https://a.com"), kShop);
  task_environment_.FastForwardBy(base::Minutes(61));
  EXPECT_EQ(chip_service.CanShowNudge(GURL("https://b.com")),
            ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       VerticalUiTransitionPersistsAcrossServiceRestartsViaPrefs) {
  TestProfileIOS::Builder builder;
  auto profile = std::move(builder).Build();
  PrefService* prefs = profile->GetPrefs();

  const GURL url("https://example.com");
  const auto kEdu = page_content_annotations::CategoryType::kEducation;
  const auto kShop = page_content_annotations::CategoryType::kShopping;
  const auto kTravel = page_content_annotations::CategoryType::kTravel;

  {
    ContextualCueingCapTrackerService::Config config;
    config.disable_frequency_capping_and_backoff = true;
    ContextualCueingCapTrackerService service1(prefs, config);

    // Dismiss Shopping Message once -> switches to Omnibox.
    service1.RecordCueShown(url, kShop);
    service1.RecordCueDismissed(url, kShop);

    // Accept Education Message once -> keeps Message UI after restart.
    service1.RecordCueShown(url, kEdu);
    service1.RecordCueClicked(url, kEdu);
  }

  // Recreate service with the same PrefService (simulating app relaunch).
  {
    ContextualCueingCapTrackerService::Config config;
    config.disable_frequency_capping_and_backoff = true;
    ContextualCueingCapTrackerService service2(prefs, config);

    EXPECT_EQ(service2.GetCueUiTypeForCategory(kShop),
              ContextualCueUiType::kOmniboxChip);
    EXPECT_EQ(service2.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kMessage);
    EXPECT_EQ(service2.GetCueUiTypeForCategory(kTravel),
              ContextualCueUiType::kMessage);

    // Dismissing Travel Message switches Travel to Omnibox without affecting
    // Education.
    service2.RecordCueShown(url, kTravel);
    service2.RecordCueDismissed(url, kTravel);
    EXPECT_EQ(service2.GetCueUiTypeForCategory(kTravel),
              ContextualCueUiType::kOmniboxChip);
    EXPECT_EQ(service2.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kMessage);
  }

  // Recreate service again to verify Travel's persisted transition reloads
  // without altering Education's persisted Message state.
  ContextualCueingCapTrackerService::Config config;
  config.disable_frequency_capping_and_backoff = true;
  ContextualCueingCapTrackerService service3(prefs, config);
  EXPECT_EQ(service3.GetCueUiTypeForCategory(kTravel),
            ContextualCueUiType::kOmniboxChip);
  EXPECT_EQ(service3.GetCueUiTypeForCategory(kShop),
            ContextualCueUiType::kOmniboxChip);
  EXPECT_EQ(service3.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kMessage);

  // Dismissing Education Message switches Education to Omnibox.
  service3.RecordCueShown(url, kEdu);
  service3.RecordCueDismissed(url, kEdu);
  EXPECT_EQ(service3.GetCueUiTypeForCategory(kEdu),
            ContextualCueUiType::kOmniboxChip);
}

TEST_F(ContextualCueingCapTrackerServiceTest, ForceUiTypeFinchFlags) {
  const GURL url("https://example.com");
  const auto kEdu = page_content_annotations::CategoryType::kEducation;

  // Force Message UI Only: stays on Message UI even after dismissal.
  {
    ContextualCueingCapTrackerService::Config config;
    config.force_message_ui_only = true;
    ContextualCueingCapTrackerService service(config);
    service.RecordCueShown(url, kEdu);
    service.RecordCueDismissed(url, kEdu);
    EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kMessage);
  }

  // Force Omnibox Chip UI Only: starts on Omnibox Chip UI immediately.
  {
    ContextualCueingCapTrackerService::Config config;
    config.force_omnibox_chip_ui_only = true;
    ContextualCueingCapTrackerService service(config);
    EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kOmniboxChip);
  }
}

TEST_F(ContextualCueingCapTrackerServiceTest,
       IgnoreContextualCueingThresholdsFlagBypassesCapsAndCoexistsWithUiMode) {
  const GURL url("https://example.com");
  const auto kEdu = page_content_annotations::CategoryType::kEducation;
  const auto kShop = page_content_annotations::CategoryType::kShopping;

  // 1. Default / Infobar Then Omnibox Chip UI mode with thresholds ignored:
  // bypasses frequency caps and cooldowns, while following Message -> Omnibox
  // Chip UI progression.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{kPageActionMenu, {}},
         {kGeminiContextualSuggestionsCues,
          {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"}}}},
        {});

    ContextualCueingCapTrackerService service;
    EXPECT_TRUE(service.config().disable_frequency_capping_and_backoff);
    EXPECT_FALSE(service.config().force_message_ui_only);
    EXPECT_FALSE(service.config().force_omnibox_chip_ui_only);

    EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kMessage);
    EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);

    // Dismissing switches Education to Omnibox Chip while still allowing nudges
    // without cooldown.
    service.RecordCueShown(url, kEdu);
    service.RecordCueDismissed(url, kEdu);
    EXPECT_EQ(service.CanShowNudge(url), ContextualCueingDecision::kSuccess);
    EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kOmniboxChip);
    EXPECT_EQ(service.GetCueUiTypeForCategory(kShop),
              ContextualCueUiType::kMessage);
  }

  // 2. Infobar Only UI mode with thresholds ignored: forces kMessage even after
  // dismissals.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{kPageActionMenu, {}},
         {kGeminiContextualSuggestionsCues,
          {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"}}},
         {kGeminiContextualSuggestionsCuesUiMode,
          {{kGeminiContextualSuggestionsCuesUiModeParam, "infobar_only"}}}},
        {});

    ContextualCueingCapTrackerService service;
    EXPECT_TRUE(service.config().disable_frequency_capping_and_backoff);
    EXPECT_TRUE(service.config().force_message_ui_only);

    service.RecordCueShown(url, kEdu);
    service.RecordCueDismissed(url, kEdu);
    EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kMessage);
  }

  // 3. Omnibox Chip Only UI mode with thresholds ignored: forces kOmniboxChip
  // from the start.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{kPageActionMenu, {}},
         {kGeminiContextualSuggestionsCues,
          {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"}}},
         {kGeminiContextualSuggestionsCuesUiMode,
          {{kGeminiContextualSuggestionsCuesUiModeParam,
            "omnibox_chip_only"}}}},
        {});

    ContextualCueingCapTrackerService service;
    EXPECT_TRUE(service.config().disable_frequency_capping_and_backoff);
    EXPECT_TRUE(service.config().force_omnibox_chip_ui_only);

    EXPECT_EQ(service.GetCueUiTypeForCategory(kEdu),
              ContextualCueUiType::kOmniboxChip);
  }
}

namespace {

using Service = ContextualCueingCapTrackerService;
using Config = Service::Config;
using Decision = ContextualCueingDecision;

Config MakePersistenceConfig() {
  Config config;
  config.global_cap_count = 100;
  config.origin_cap_count = 100;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  return config;
}

void ExpectTimestampCount(const base::DictValue& state, size_t count) {
  const base::ListValue* list = state.FindList(kGlobalShownTimestampsKey);
  ASSERT_NE(list, nullptr);
  EXPECT_EQ(list->size(), count);
}

}  // namespace

class ContextualCueingCapTrackerPersistenceTest
    : public ContextualCueingCapTrackerServiceTest {
 protected:
  PrefService* prefs() { return profile_->GetPrefs(); }
  const base::DictValue& CapState() {
    return prefs()->GetDict(prefs::kIOSContextualCueingCapState);
  }
  void ClearState() { prefs()->ClearPref(prefs::kIOSContextualCueingCapState); }
  void Advance(base::TimeDelta d) { task_environment_.FastForwardBy(d); }
  Decision CanShow(const Config& c, const GURL& u) {
    return Service(prefs(), c).CanShowNudge(u);
  }
  Decision CanShow(const Config& c) { return CanShow(c, url_); }
  void RecordAll(const Config& c) {
    Service s(prefs(), c);
    s.RecordCueDismissed(url_);
    s.RecordCueShown(url_);
    s.RecordCueClicked(url_);
  }
  void SeedBackoffs(base::Time t) {
    base::DictValue d;
    d.Set(kShownBackoffEndTimeKey, base::TimeToValue(t));
    d.Set(kDismissBackoffEndTimeKey, base::TimeToValue(t));
    d.Set(kClickBackoffEndTimeKey, base::TimeToValue(t));
    prefs()->SetDict(prefs::kIOSContextualCueingCapState, std::move(d));
  }

  const GURL url_{"https://example.com"};
  std::unique_ptr<TestProfileIOS> profile_ = TestProfileIOS::Builder().Build();
};

// Tests global cap persistence, expiry, and `global_cap_count == 0` trimming.
TEST_F(ContextualCueingCapTrackerPersistenceTest, GlobalCapPersistsAndExpires) {
  Config c = MakePersistenceConfig();
  c.global_cap_count = 2;
  c.global_duration = base::Hours(8);
  Service(prefs(), c).RecordCueShown(url_);
  Advance(base::Minutes(1));
  const base::Time second = base::Time::Now();
  Service(prefs(), c).RecordCueShown(url_);

  EXPECT_EQ(Service(prefs(), c).GetMostRecentNudgeTime(), second);
  EXPECT_EQ(CanShow(c), Decision::kTooManyCuesShownToTheUser);
  Advance(base::Hours(7) + base::Minutes(59));
  EXPECT_EQ(CanShow(c), Decision::kTooManyCuesShownToTheUser);
  Advance(base::Microseconds(1));
  EXPECT_EQ(CanShow(c), Decision::kSuccess);

  // `global_cap_count == 0` retains only the newest entry without blocking.
  ClearState();
  c.global_cap_count = 0;
  Service(prefs(), c).RecordCueShown(url_);
  Advance(base::Minutes(1));
  const base::Time latest = base::Time::Now();
  Service(prefs(), c).RecordCueShown(url_);
  ExpectTimestampCount(CapState(), 1u);
  EXPECT_EQ(Service(prefs(), c).GetMostRecentNudgeTime(), latest);
  EXPECT_EQ(CanShow(c), Decision::kSuccess);
}

// Tests backoff persistence, escalation, max caps, and `TimeDelta` saturation.
TEST_F(ContextualCueingCapTrackerPersistenceTest,
       BackoffsPersistEscalateAndRespectMaxCaps) {
  // Ignore: 60m -> 120m (capped to 90m).
  Config c = MakePersistenceConfig();
  c.min_time_between_nudges = base::Minutes(60);
  c.ignore_backoff_multiplier_base = 2.0;
  c.max_ignore_backoff_time = base::Minutes(90);
  Service(prefs(), c).RecordCueShown(url_);
  Advance(base::Minutes(45));
  EXPECT_EQ(CanShow(c), Decision::kNotEnoughTimeSinceLastCue);
  Advance(base::Minutes(20));
  Service(prefs(), c).RecordCueShown(url_);
  Advance(base::Minutes(80));
  EXPECT_EQ(CanShow(c), Decision::kNotEnoughTimeSinceLastCue);
  Advance(base::Minutes(15));
  EXPECT_EQ(CanShow(c), Decision::kSuccess);

  // Dismiss: 24h -> 48h (capped to 36h).
  ClearState();
  c.min_time_between_nudges = base::TimeDelta();
  c.base_dismiss_backoff_time = base::Hours(24);
  c.dismiss_backoff_multiplier_base = 2.0;
  c.max_dismiss_backoff_time = base::Hours(36);
  Service(prefs(), c).RecordCueDismissed(url_);
  Advance(base::Hours(20));
  EXPECT_EQ(CanShow(c), Decision::kNotEnoughTimeSinceLastDismissal);
  Advance(base::Hours(5));
  Service(prefs(), c).RecordCueDismissed(url_);
  Advance(base::Hours(30));
  EXPECT_EQ(CanShow(c), Decision::kNotEnoughTimeSinceLastDismissal);
  Advance(base::Hours(7));
  EXPECT_EQ(CanShow(c), Decision::kSuccess);

  // `24h * 3^17` saturates `TimeDelta`; finite cap stays active and finite.
  ClearState();
  c.dismiss_backoff_multiplier_base = 3.0;
  c.max_dismiss_backoff_time = base::Days(32);
  Service s(prefs(), c);
  for (int i = 0; i < 20; ++i) {
    s.RecordCueDismissed(url_);
  }
  EXPECT_EQ(base::ValueToTime(CapState().Find(kDismissBackoffEndTimeKey)),
            base::Time::Now() + base::Days(32));
  Advance(base::Days(31));
  EXPECT_EQ(s.CanShowNudge(url_), Decision::kNotEnoughTimeSinceLastDismissal);
  Advance(base::Days(1));
  EXPECT_EQ(s.CanShowNudge(url_), Decision::kSuccess);

  // `base > max` clamps immediately, and `double` overflow in `std::pow` clamps
  // to `max_dismiss_backoff_time`.
  ClearState();
  c.base_dismiss_backoff_time = base::Hours(48);
  c.dismiss_backoff_multiplier_base = 1e308;
  c.max_dismiss_backoff_time = base::Hours(24);
  Service overflow_service(prefs(), c);
  overflow_service.RecordCueDismissed(url_);  // `base > max`.
  EXPECT_EQ(base::ValueToTime(CapState().Find(kDismissBackoffEndTimeKey)),
            base::Time::Now() + base::Hours(24));
  overflow_service.RecordCueDismissed(url_);
  overflow_service.RecordCueDismissed(url_);  // `1e308^2` overflows to `+inf`.
  EXPECT_EQ(base::ValueToTime(CapState().Find(kDismissBackoffEndTimeKey)),
            base::Time::Now() + base::Hours(24));
}

// Tests dismiss/click resets of persisted state and click backoff persistence.
TEST_F(ContextualCueingCapTrackerPersistenceTest,
       DismissAndClickResetPersistedBackoffsAndCounters) {
  Config c = MakePersistenceConfig();
  c.min_time_between_nudges = base::Minutes(60);
  c.ignore_backoff_multiplier_base = 2.0;
  c.base_dismiss_backoff_time = base::Hours(12);
  c.dismiss_backoff_multiplier_base = 2.0;
  c.click_backoff_time = base::Minutes(30);

  Service s(prefs(), c);
  s.RecordCueShown(url_);
  Advance(base::Hours(25));
  // Reuse `s` so the expired timestamp is pruned on save rather than on load.
  s.RecordCueDismissed(url_);
  EXPECT_FALSE(CapState().contains(kShownBackoffEndTimeKey));
  EXPECT_EQ(CapState().FindInt(kConsecutiveShownWithoutInteractionKey), 0);
  ExpectTimestampCount(CapState(), 0u);

  Advance(base::Hours(12));
  Service(prefs(), c).RecordCueShown(url_);
  Advance(base::Minutes(60));  // Tier 0 (60m), not 120m.
  EXPECT_EQ(CanShow(c), Decision::kSuccess);

  // Dismissing while a persisted shown backoff is still active clears it.
  Service(prefs(), c).RecordCueShown(url_);
  ASSERT_TRUE(CapState().contains(kShownBackoffEndTimeKey));
  Advance(base::Minutes(10));
  Service(prefs(), c).RecordCueDismissed(url_);
  EXPECT_FALSE(CapState().contains(kShownBackoffEndTimeKey));
  EXPECT_EQ(CapState().FindInt(kConsecutiveShownWithoutInteractionKey), 0);

  RecordAll(c);
  EXPECT_FALSE(CapState().contains(kShownBackoffEndTimeKey));
  EXPECT_FALSE(CapState().contains(kDismissBackoffEndTimeKey));
  EXPECT_EQ(CapState().FindInt(kConsecutiveShownWithoutInteractionKey), 0);
  EXPECT_EQ(CapState().FindInt(kConsecutiveDismissalsKey), 0);
  Advance(base::Minutes(15));
  EXPECT_EQ(CanShow(c), Decision::kNotEnoughTimeSinceLastClick);
  Advance(base::Minutes(20));
  EXPECT_EQ(CanShow(c), Decision::kSuccess);
  Service(prefs(), c).RecordCueDismissed(url_);
  Advance(base::Hours(12));  // Tier 0 (12h), not 24h.
  EXPECT_EQ(CanShow(c), Decision::kSuccess);
}

// Tests that disabled (non-positive or infinite) durations drop persisted end
// times on load and omit each key immediately when recording.
TEST_F(ContextualCueingCapTrackerPersistenceTest,
       DisabledBackoffsDropPersistedAndOmitOnSave) {
  for (const auto& [base, max] :
       {std::pair{base::TimeDelta(), base::Days(7)},
        std::pair{-base::Hours(1), base::Days(7)},
        std::pair{base::TimeDelta::Min(), base::Days(7)},
        std::pair{base::TimeDelta::Max(), base::Days(7)},
        std::pair{base::Hours(1), base::TimeDelta()},
        std::pair{base::Hours(1), -base::Hours(1)},
        std::pair{base::Hours(1), base::TimeDelta::Min()},
        std::pair{base::Hours(1), base::TimeDelta::Max()}}) {
    SeedBackoffs(base::Time::Now() + base::Hours(1));
    Config c = MakePersistenceConfig();
    c.min_time_between_nudges = c.base_dismiss_backoff_time = base;
    c.max_ignore_backoff_time = c.max_dismiss_backoff_time = max;
    c.click_backoff_time = (base.is_positive() && !base.is_inf()) ? max : base;

    Service s(prefs(), c);
    EXPECT_EQ(s.CanShowNudge(url_), Decision::kSuccess);
    s.RecordCueShown(url_);
    EXPECT_FALSE(CapState().contains(kShownBackoffEndTimeKey));
    s.RecordCueDismissed(url_);
    EXPECT_FALSE(CapState().contains(kDismissBackoffEndTimeKey));
    s.RecordCueClicked(url_);
    EXPECT_FALSE(CapState().contains(kClickBackoffEndTimeKey));
  }
}

// Tests that negative, NaN, and infinite multiplier bases clamp to 0.0.
TEST_F(ContextualCueingCapTrackerPersistenceTest,
       InvalidMultiplierBasesClampedToZero) {
  for (double bad : {-2.0, std::numeric_limits<double>::quiet_NaN(),
                     std::numeric_limits<double>::infinity(),
                     -std::numeric_limits<double>::infinity()}) {
    ClearState();
    Config c = MakePersistenceConfig();
    c.min_time_between_nudges = base::Hours(1);
    c.ignore_backoff_multiplier_base = bad;
    Service s(prefs(), c);
    s.RecordCueShown(url_);
    EXPECT_EQ(s.CanShowNudge(url_), Decision::kNotEnoughTimeSinceLastCue);
    Advance(base::Hours(1));
    s.RecordCueShown(url_);
    EXPECT_EQ(s.CanShowNudge(url_), Decision::kSuccess);
    EXPECT_FALSE(CapState().contains(kShownBackoffEndTimeKey));
  }
}

// Tests that invalid/skewed timestamps, unsorted entries, negative counters,
// and far-future/infinite backoffs are sanitized on load without writing back.
TEST_F(ContextualCueingCapTrackerPersistenceTest,
       SkewedAndInvalidStateSanitizedOnLoadWithoutWritingPrefs) {
  const base::Time now = base::Time::Now();
  base::ListValue ts;
  for (base::Time t :
       {now - base::Hours(25), base::Time(), base::Time::Min(),
        base::Time::Max(), now + base::Hours(1), now - base::Minutes(10),
        now - base::Minutes(5), now - base::Minutes(20)}) {
    ts.Append(base::TimeToValue(t));
  }
  ts.Append(base::Value("invalid_timestamp"));
  base::DictValue seeded;
  seeded.Set(kGlobalShownTimestampsKey, std::move(ts));
  seeded.Set(kConsecutiveShownWithoutInteractionKey, -3);
  seeded.Set(kConsecutiveDismissalsKey, -5);
  const base::DictValue expected = seeded.Clone();
  prefs()->SetDict(prefs::kIOSContextualCueingCapState, std::move(seeded));

  Config c = MakePersistenceConfig();
  c.global_cap_count = 2;
  c.global_duration = base::Hours(24);
  Service s(prefs(), c);
  EXPECT_EQ(s.GetMostRecentNudgeTime(), now - base::Minutes(5));
  EXPECT_EQ(s.CanShowNudge(url_), Decision::kTooManyCuesShownToTheUser);
  EXPECT_EQ(CapState(), expected);
  Advance(base::Hours(24) - base::Minutes(9));
  EXPECT_EQ(s.CanShowNudge(url_), Decision::kSuccess);
  s.RecordCueShown(url_);
  EXPECT_EQ(CapState().FindInt(kConsecutiveShownWithoutInteractionKey), 1);
  EXPECT_EQ(CapState().FindInt(kConsecutiveDismissalsKey), 0);

  // Far-future/infinite backoffs are dropped even with positive durations.
  Config bc = MakePersistenceConfig();
  bc.min_time_between_nudges = bc.base_dismiss_backoff_time = base::Hours(1);
  bc.max_ignore_backoff_time = base::Hours(2);
  bc.max_dismiss_backoff_time = base::Hours(4);
  bc.click_backoff_time = base::Hours(6);
  const base::Time bnow = base::Time::Now();
  for (base::Time bad : {bnow + base::Days(3650), base::Time::Max(),
                         base::Time::Min(), base::Time()}) {
    SeedBackoffs(bad);
    const base::DictValue before = CapState().Clone();
    EXPECT_EQ(CanShow(bc), Decision::kSuccess);
    EXPECT_EQ(CapState(), before);
  }
  SeedBackoffs(bnow + base::Hours(1));
  EXPECT_EQ(CanShow(bc), Decision::kNotEnoughTimeSinceLastCue);
}

// Tests that per-origin caps, quiet page loads, and disabled capping do not
// write cap state to prefs.
TEST_F(ContextualCueingCapTrackerPersistenceTest,
       InMemoryStateAndDisabledCappingDoNotWritePrefs) {
  Config c = MakePersistenceConfig();
  c.origin_cap_count = 1;
  c.min_page_count_between_nudges = 5;
  {
    Service s(prefs(), c);
    s.RecordPageNavigation();
    EXPECT_FALSE(prefs()->HasPrefPath(prefs::kIOSContextualCueingCapState));
    s.RecordCueShown(GURL("https://example.com/item1"));
    const base::DictValue before = CapState().Clone();
    s.RecordPageNavigation();
    EXPECT_EQ(CapState(), before);
  }
  const std::string dump = CapState().DebugString();
  EXPECT_EQ(dump.find("example.com"), std::string::npos);
  EXPECT_EQ(CanShow(c, GURL("https://example.com/item2")), Decision::kSuccess);

  // Disabled capping neither creates the pref nor overwrites prior cap state.
  ClearState();
  Config disabled = MakePersistenceConfig();
  disabled.disable_frequency_capping_and_backoff = true;
  disabled.min_time_between_nudges = base::Hours(1);
  RecordAll(disabled);
  EXPECT_FALSE(prefs()->HasPrefPath(prefs::kIOSContextualCueingCapState));

  Config enabled = MakePersistenceConfig();
  enabled.min_time_between_nudges = base::Hours(1);
  Service(prefs(), enabled).RecordCueShown(url_);
  const base::DictValue prior = CapState().Clone();
  RecordAll(disabled);
  EXPECT_EQ(CapState(), prior);
  EXPECT_EQ(CanShow(enabled), Decision::kNotEnoughTimeSinceLastCue);
}

using ContextualCueingCapTrackerClockSkewTest = PlatformTest;

// Tests in-session backward clock jumps (unsupported by `MOCK_TIME`).
TEST_F(ContextualCueingCapTrackerClockSkewTest, InSessionBackwardClockJump) {
  static std::atomic<int64_t> now_us{0};
  auto set_now = [](base::Time t) {
    now_us.store(t.ToDeltaSinceWindowsEpoch().InMicroseconds(),
                 std::memory_order_relaxed);
  };
  const base::Time t0 = base::Time::FromSecondsSinceUnixEpoch(1'700'000'000);
  set_now(t0);
  base::subtle::ScopedTimeClockOverrides time_override(
      []() {
        return base::Time::FromDeltaSinceWindowsEpoch(
            base::Microseconds(now_us.load(std::memory_order_relaxed)));
      },
      nullptr, nullptr);
  base::test::TaskEnvironment task_environment;
  auto profile = TestProfileIOS::Builder().Build();
  PrefService* prefs = profile->GetPrefs();
  const GURL url("https://example.com");

  Config c = MakePersistenceConfig();
  c.global_cap_count = 2;
  c.base_dismiss_backoff_time = base::Hours(24);
  c.max_dismiss_backoff_time = base::Days(32);

  Service s(prefs, c);
  s.RecordCueShown(url);
  set_now(t0 - base::Seconds(10));
  // Within tolerance: both entries count and ascending order is preserved.
  s.RecordCueShown(url);
  EXPECT_EQ(s.GetMostRecentNudgeTime(), t0);
  EXPECT_EQ(s.CanShowNudge(url), Decision::kTooManyCuesShownToTheUser);
  set_now(t0 - base::Hours(1));
  EXPECT_EQ(s.CanShowNudge(url), Decision::kSuccess);

  set_now(t0);
  s.RecordCueDismissed(url);    // End time: `t0 + 24h`.
  set_now(t0 - base::Days(1));  // 48h <= 32d: stays active and persisted.
  EXPECT_EQ(s.CanShowNudge(url), Decision::kNotEnoughTimeSinceLastDismissal);
  s.RecordCueShown(url);
  EXPECT_EQ(
      base::ValueToTime(prefs->GetDict(prefs::kIOSContextualCueingCapState)
                            .Find(kDismissBackoffEndTimeKey)),
      t0 + base::Hours(24));

  set_now(t0 - base::Days(40));  // 41d > 32d: dropped on save, no reactivation.
  EXPECT_EQ(s.CanShowNudge(url), Decision::kSuccess);
  s.RecordCueShown(url);
  const base::DictValue& state =
      prefs->GetDict(prefs::kIOSContextualCueingCapState);
  EXPECT_FALSE(state.contains(kDismissBackoffEndTimeKey));
  ExpectTimestampCount(state, 1u);

  set_now(t0 - base::Days(31));
  EXPECT_EQ(s.CanShowNudge(url), Decision::kSuccess);
  EXPECT_EQ(Service(prefs, c).CanShowNudge(url), Decision::kSuccess);

  // A small backward step within tolerance retains a capped click backoff;
  // exceeding tolerance drops it on save.
  c.click_backoff_time = base::Minutes(30);
  set_now(t0);
  Service click_service(prefs, c);
  click_service.RecordCueClicked(url);
  set_now(t0 - base::Seconds(10));
  EXPECT_EQ(click_service.CanShowNudge(url),
            Decision::kNotEnoughTimeSinceLastClick);
  click_service.RecordCueShown(url);
  EXPECT_EQ(
      base::ValueToTime(prefs->GetDict(prefs::kIOSContextualCueingCapState)
                            .Find(kClickBackoffEndTimeKey)),
      t0 + base::Minutes(30));
  set_now(t0 - base::Minutes(6));
  EXPECT_EQ(click_service.CanShowNudge(url), Decision::kSuccess);
  click_service.RecordCueShown(url);
  EXPECT_FALSE(prefs->GetDict(prefs::kIOSContextualCueingCapState)
                   .contains(kClickBackoffEndTimeKey));
}

}  // namespace contextual_cueing
