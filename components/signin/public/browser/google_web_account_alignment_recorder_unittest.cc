// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/google_web_account_alignment_recorder.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/core/browser/account_preview_data_service.h"
#include "components/signin/core/browser/test_account_preview_data_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace signin {
namespace {

class GoogleWebAccountAlignmentRecorderTest : public testing::Test {
 public:
  GoogleWebAccountAlignmentRecorderTest()
      : identity_test_env_(&test_url_loader_factory_) {
    // Align to 02:00 UTC so intra-day hour shifts in tests never cross UTC
    // midnight regardless of wall-clock test execution time.
    const base::Time aligned_utc_morning =
        base::Time::Now().UTCMidnight() + base::Days(1) + base::Hours(2);
    task_environment_.AdvanceClock(aligned_utc_morning - base::Time::Now());

    SigninPrefs::RegisterProfilePrefs(pref_service_.registry());
    GoogleWebAccountAlignmentRecorder::RegisterProfilePrefs(
        pref_service_.registry());
  }

 protected:
  AccountInfo SignInPrimaryAccount(std::string_view email,
                                   const GaiaId& gaia_id) {
    return identity_test_env_.MakeAccountAvailable(
        email, {.primary_account_consent_level = ConsentLevel::kSignin,
                .gaia_id = gaia_id});
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  TestingPrefServiceSimple pref_service_;
  IdentityTestEnvironment identity_test_env_;
  TestAccountPreviewDataService account_preview_data_service_;
  metrics::ProfileMetricsService profile_metrics_service_{/*context=*/1};
};

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       ResolvesAuthuserNumericAndEmailCaseInsensitively) {
  const GaiaId gaia_0("gaia_0");
  const GaiaId gaia_1("gaia_1");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_0},
      {"work@example.com", gaia_1},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=0"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 0);

  recorder.RecordUrlInteraction(
      GURL("https://drive.google.com/drive/?authuser=1"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 1);

  task_environment_.AdvanceClock(base::Days(1));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=WORK@EXAMPLE.COM"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=Personal%40gmail.com"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 2);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       IgnoresSignedOutCookieJarAccountsWhilePreservingSlotIndices) {
  const GaiaId gaia_signed_out("gaia_signed_out");
  const GaiaId gaia_signed_in("gaia_signed_in");
  SignInPrimaryAccount("work@example.com", gaia_signed_in);
  identity_test_env_.SetCookieAccounts({
      {.email = "signedout@gmail.com",
       .gaia_id = gaia_signed_out,
       .signed_out = true},
      {.email = "work@example.com",
       .gaia_id = gaia_signed_in,
       .signed_out = false},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // Slot 0 is signed out in the cookie jar and must not be credited via index,
  // path, or email selector.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=0"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=signedout@gmail.com"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_signed_out), 0);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_signed_in), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);

  // Slot 1 remains index 1 even though slot 0 is signed out.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/1/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_signed_in), 1);

  // Even if the signed-out cookie-jar account still has unpruned prefs with
  // more active days, daily emission skips signed-out cookie-jar entries.
  SigninPrefs(pref_service_)
      .SetGoogleWebActiveDays(gaia_signed_out, 0b11111,
                              base::Time::Now().UTCMidnight());
  base::HistogramTester histogram_tester;
  task_environment_.FastForwardBy(base::Days(1));
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kPrimaryAccount, 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       AuthuserTakesPrecedenceOverPathSegment) {
  const GaiaId gaia_0("gaia_0");
  const GaiaId gaia_1("gaia_1");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_0},
      {"work@example.com", gaia_1},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // Unresolved `authuser=9` takes precedence over `/u/0/` and is ignored.
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/u/0/edit?authuser=9"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);

  // `authuser=0` takes precedence over `/u/1/`.
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/u/1/edit?authuser=0"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 0);

  // `authuser=work@example.com` takes precedence over `/u/0/`.
  recorder.RecordUrlInteraction(GURL(
      "https://docs.google.com/document/u/0/edit?authuser=work@example.com"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       ResolvesPathSegmentOnlyForAnchoredNumericIndices) {
  const GaiaId gaia_0("gaia_0");
  const GaiaId gaia_1("gaia_1");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_0},
      {"work@example.com", gaia_1},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // `/user/1/` and `/u/abc/` are not valid `/u/<index>` selectors, so
  // non-Search Google URLs with these paths count as unparameterized.
  recorder.RecordUrlInteraction(GURL("https://docs.google.com/user/1/edit"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 1);

  task_environment_.AdvanceClock(base::Days(1));
  recorder.RecordUrlInteraction(GURL("https://docs.google.com/u/abc/edit"));
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 2);

  // Valid anchored `/u/<index>` paths resolve to their cookie-jar accounts.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/1/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 1);

  task_environment_.AdvanceClock(base::Days(1));
  recorder.RecordUrlInteraction(GURL("https://drive.google.com/drive/u/1"));
  recorder.RecordUrlInteraction(GURL("https://mail.google.com/u/0"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 2);

  // Overlapping and subsequent `/u/<index>` segments are still matched, while
  // trailing `/u/` without digits is treated as unparameterized.
  task_environment_.AdvanceClock(base::Days(1));
  recorder.RecordUrlInteraction(GURL("https://docs.google.com/u/u/0/edit"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/docs/u/abc/u/1/edit"));
  recorder.RecordUrlInteraction(GURL("https://docs.google.com/u/"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 3);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 3);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       IgnoresUnresolvedOrOutOfRangeSelectorsWithoutFallback) {
  const GaiaId gaia_0("gaia_0");
  const GaiaId gaia_1("gaia_1");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_0},
      {"work@example.com", gaia_1},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  for (const char* url : {
           "https://mail.google.com/mail/?authuser=2",
           "https://mail.google.com/mail/?authuser=-1",
           "https://mail.google.com/mail/?authuser=",
           "https://mail.google.com/mail/?authuser=other@gmail.com",
           "https://mail.google.com/mail/?authuser=personal",
           "https://mail.google.com/mail/u/2/#inbox",
       }) {
    recorder.RecordUrlInteraction(GURL(url));
  }

  // Oversized `authuser=` email values (> 254 bytes) are rejected cleanly.
  const std::string oversized_email = std::string(250, 'a') + "@example.com";
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=" + oversized_email));

  identity_test_env_.SetCookieAccounts({});
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=0"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));

  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       IgnoresAccountsHostNonGoogleDomainsNonHttpsSchemesAndNonStandardPorts) {
  const GaiaId gaia_0("gaia_0");
  const GaiaId gaia_1("gaia_1");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_0},
      {"work@example.com", gaia_1},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  for (const char* url : {
           "https://accounts.google.com/ServiceLogin?authuser=1",
           "https://accounts.google.com/o/oauth2/v2/auth",
           "https://www.youtube.com/watch?v=abc&authuser=0",
           "https://example.com/u/0?authuser=0",
           "http://mail.google.com/mail/u/0/",
           "http://mail.google.com/mail/?authuser=0",
           "chrome://settings/?authuser=0",
           "ftp://mail.google.com/mail/u/0/",
           "https://mail.google.com:8443/mail/u/0/",
           "",
       }) {
    recorder.RecordUrlInteraction(GURL(url));
  }

  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       IgnoresUnparameterizedSearchAndHomepageButResolvesExplicitSearch) {
  const GaiaId gaia_0("gaia_0");
  const GaiaId gaia_1("gaia_1");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_0},
      {"work@example.com", gaia_1},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  recorder.RecordUrlInteraction(GURL("https://www.google.com/search?q=foo"));
  recorder.RecordUrlInteraction(GURL("https://www.google.com/"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);

  recorder.RecordUrlInteraction(
      GURL("https://www.google.com/search?q=foo&authuser=1"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       AccumulatesActiveDaysAcrossDistinctDaysAndMultiDayGaps) {
  const GaiaId gaia_0("gaia_0");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);

  // Day 0: multiple interactions on the same UTC day count as 1 day.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);

  task_environment_.AdvanceClock(base::Hours(16));
  recorder.RecordUrlInteraction(GURL("https://drive.google.com/drive/u/0/"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);

  // Day 1: next UTC day increments to 2.
  task_environment_.AdvanceClock(base::Hours(8));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);

  // Day 5 (4-day gap): increments to 3.
  task_environment_.AdvanceClock(base::Days(4));
  recorder.RecordUrlInteraction(
      GURL("https://calendar.google.com/calendar/?authuser=0"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 3);

  // Day 10 (no new interaction): count remains 3 inside the 28-day window.
  task_environment_.AdvanceClock(base::Days(5));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 3);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       ExpiresActiveDaysOutsideRolling28DayWindow) {
  const GaiaId gaia_0("gaia_0");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // Day 0 and Day 10 active.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  task_environment_.AdvanceClock(base::Days(10));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);

  // Day 27: Day 0 is 27 days ago (bit 27, still inside 28-day window [0..27]).
  task_environment_.AdvanceClock(base::Days(17));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);

  // Day 28: Day 0 expires; only Day 10 remains.
  task_environment_.AdvanceClock(base::Days(1));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);

  // Recording on Day 28 leaves Day 10 and Day 28 active.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);

  // Day 38: Day 10 is 28 days ago (expired); only Day 28 remains.
  task_environment_.AdvanceClock(base::Days(10));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);

  // Day 56: Day 28 is 28 days ago (expired); window is now empty.
  task_environment_.AdvanceClock(base::Days(18));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       DebouncesPrefWritesToOncePerUtcDay) {
  const GaiaId gaia_0("gaia_0");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  int signin_prefs_writes = 0;
  int unparameterized_writes = 0;
  PrefChangeRegistrar registrar;
  registrar.Init(&pref_service_);
  SigninPrefs::ObserveSigninPrefsChanges(
      registrar, base::BindLambdaForTesting([&]() { ++signin_prefs_writes; }));
  registrar.Add(
      prefs::kGoogleWebUnparameterizedActiveDaysBitmask,
      base::BindLambdaForTesting([&]() { ++unparameterized_writes; }));

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // First interaction on Day 0 writes once for the account.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  ASSERT_GT(signin_prefs_writes, 0);
  const int signin_writes_after_first_day = signin_prefs_writes;

  // Repeated interactions on the same UTC day do not write prefs again.
  task_environment_.AdvanceClock(base::Hours(3));
  recorder.RecordUrlInteraction(GURL("https://drive.google.com/drive/u/0/"));
  task_environment_.AdvanceClock(base::Hours(12));
  recorder.RecordUrlInteraction(
      GURL("https://calendar.google.com/calendar/?authuser=0"));
  EXPECT_EQ(signin_prefs_writes, signin_writes_after_first_day);

  // Same debouncing applies to unparameterized non-Search profile prefs.
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));
  ASSERT_GT(unparameterized_writes, 0);
  const int unparam_writes_after_first_day = unparameterized_writes;

  recorder.RecordUrlInteraction(GURL("https://meet.google.com/xyz-abcd-efg"));
  EXPECT_EQ(unparameterized_writes, unparam_writes_after_first_day);

  // Next UTC day writes again for both.
  task_environment_.AdvanceClock(base::Hours(9));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(GURL("https://gemini.google.com/app"));
  EXPECT_GT(signin_prefs_writes, signin_writes_after_first_day);
  EXPECT_GT(unparameterized_writes, unparam_writes_after_first_day);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       HandlesBackwardsSystemClockSkewSafely) {
  const GaiaId gaia_0("gaia_0");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  // Seed persisted usage anchored one UTC day in the future (representing
  // Day 0 and Day 2 active while the system clock has skewed back to Day 1).
  const base::Time future_day = base::Time::Now().UTCMidnight() + base::Days(1);
  SigninPrefs(pref_service_).SetGoogleWebActiveDays(gaia_0, 0b101, future_day);
  pref_service_.SetInteger(prefs::kGoogleWebUnparameterizedActiveDaysBitmask,
                           0b101);
  pref_service_.SetTime(prefs::kGoogleWebUnparameterizedLastActiveDay,
                        future_day);

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // While the clock is behind `last_active_day`, writes must be safe no-ops and
  // reads must preserve stored history without corrupting the bitmask.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 2);

  // Reaching the anchored day still preserves the 2 active days.
  task_environment_.AdvanceClock(base::Days(1));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 2);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 2);

  // Subsequent forward progression past the anchored day resumes normally.
  task_environment_.AdvanceClock(base::Days(1));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 3);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 3);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       RecordsPerAccountAndUnparameterizedNonSearchIndependently) {
  const GaiaId gaia_0("gaia_0");
  const GaiaId gaia_1("gaia_1");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_0},
      {"work@example.com", gaia_1},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // Day 0: explicit gaia_0 + unparameterized Docs.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));

  // Day 1: explicit gaia_1 + unparameterized Meet + ignored Search.
  task_environment_.AdvanceClock(base::Days(1));
  recorder.RecordUrlInteraction(GURL("https://drive.google.com/drive/u/1/"));
  recorder.RecordUrlInteraction(GURL("https://meet.google.com/xyz-abcd-efg"));
  recorder.RecordUrlInteraction(GURL("https://www.google.com/search?q=chrome"));

  // Day 2: unparameterized Gemini only.
  task_environment_.AdvanceClock(base::Days(1));
  recorder.RecordUrlInteraction(GURL("https://gemini.google.com/app"));

  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_1), 1);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 3);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       MostActiveAccountEmitsNoUsageAndBreaksTiesDeterministically) {
  const AccountInfo primary =
      SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));
  const GaiaId gaia_candidate("gaia_candidate");
  const GaiaId gaia_other("gaia_other");

  identity_test_env_.SetCookieAccounts({
      {"primary@gmail.com", primary.GetGaiaId()},
      {"candidate@gmail.com", gaia_candidate},
      {"other@example.com", gaia_other},
  });
  account_preview_data_service_.SetPreferredAccountForSwitching(
      AccountPreviewDataService::AccountPreviewPreference{.gaia_id =
                                                              gaia_candidate});

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  auto expect_next_daily_emission = [&](GoogleWebMostActiveAccount expected) {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(1));
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
        expected, 1);
  };

  // All 0 active days -> kNoUsage.
  expect_next_daily_emission(GoogleWebMostActiveAccount::kNoUsage);

  // other=1, candidate=0, primary=0 -> kOtherAccount.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/2/#inbox"));
  expect_next_daily_emission(GoogleWebMostActiveAccount::kOtherAccount);

  // other=1, candidate=1, primary=0 -> tie breaks to candidate.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/1/#inbox"));
  expect_next_daily_emission(GoogleWebMostActiveAccount::kSwitchingCandidate);

  // other=1, candidate=1, primary=1 -> three-way tie breaks to primary.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  expect_next_daily_emission(GoogleWebMostActiveAccount::kPrimaryAccount);

  // candidate=2, other=1, primary=1 -> kSwitchingCandidate.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/1/#inbox"));
  expect_next_daily_emission(GoogleWebMostActiveAccount::kSwitchingCandidate);

  // candidate=2, other=2, primary=1 -> tie breaks to candidate.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/2/#inbox"));
  expect_next_daily_emission(GoogleWebMostActiveAccount::kSwitchingCandidate);

  // other=3, candidate=2, primary=1 -> kOtherAccount.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/2/#inbox"));
  expect_next_daily_emission(GoogleWebMostActiveAccount::kOtherAccount);

  // primary reaches 3 (tie with other=3) -> breaks to primary.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  task_environment_.FastForwardBy(base::Days(1));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  expect_next_daily_emission(GoogleWebMostActiveAccount::kPrimaryAccount);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       SignedOutProfileDoesNotRecordOrEmitMetrics) {
  const GaiaId gaia_0("gaia_0");
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // Signed-out profiles must not record local prefs, start the timer, or emit
  // UMA.
  EXPECT_TRUE(
      pref_service_.GetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime)
          .is_null());
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));
  task_environment_.FastForwardBy(base::Days(2));

  EXPECT_TRUE(
      pref_service_.GetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime)
          .is_null());
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);
  EXPECT_FALSE(SigninPrefs(pref_service_).HasAccountPrefs(gaia_0));

  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
      "Last28Days",
      0);

  // After signing in, the timer starts (with a 24h initial delay) and new
  // interactions are recorded and emitted on the next daily tick without
  // backfilling pre-signin activity.
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  EXPECT_FALSE(
      pref_service_.GetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime)
          .is_null());
  recorder.RecordUrlInteraction(GURL("https://drive.google.com/drive/u/0/"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 1);

  task_environment_.FastForwardBy(base::Days(1));

  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kPrimaryAccount, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days.Profile1",
      GoogleWebMostActiveAccount::kPrimaryAccount, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
      1, 1);

  // Signing out stops the timer and clears the timer timestamp and
  // unparameterized prefs so no further emissions occur while signed out and
  // stale unparameterized history does not leak across sign-ins.
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_TRUE(
      pref_service_.GetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime)
          .is_null());
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);
  task_environment_.FastForwardBy(base::Days(2));
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       RecordsAndEmitsWhenPrimaryAccountHasInvalidCredentials) {
  const GaiaId gaia_primary("gaia_primary");
  SignInPrimaryAccount("primary@gmail.com", gaia_primary);
  identity_test_env_.SetInvalidRefreshTokenForPrimaryAccount();
  identity_test_env_.SetCookieAccounts({{"primary@gmail.com", gaia_primary}});

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_primary), 1);

  task_environment_.FastForwardBy(base::Days(1));

  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kPrimaryAccount, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
      1, 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       DailyTimerDelaysInitialEmissionBy24HoursThenEmitsDaily) {
  const AccountInfo primary =
      SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));
  identity_test_env_.SetCookieAccounts(
      {{"primary@gmail.com", primary.GetGaiaId()}});
  account_preview_data_service_.SetPreferredAccountForSwitching(std::nullopt);

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder* recorder_ptr = nullptr;
  int before_emit_calls = 0;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_,
      base::BindLambdaForTesting([&]() {
        ++before_emit_calls;
        // Simulate sweeping a currently visible tab right before emission.
        recorder_ptr->RecordUrlInteraction(
            GURL("https://mail.google.com/mail/u/0/#inbox"));
      }));
  recorder_ptr = &recorder;

  // First startup (no prior recorded time) delays emission by 24h instead of
  // emitting an empty Day 0 sample before tabs are visited.
  EXPECT_EQ(before_emit_calls, 0);
  EXPECT_FALSE(
      pref_service_.GetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime)
          .is_null());
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 0);

  // Record unparameterized usage during Day 0, then advance 24h; the
  // pre-emission callback also records primary usage before snapshotting.
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));
  task_environment_.FastForwardBy(base::Days(1));

  EXPECT_EQ(before_emit_calls, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kPrimaryAccount, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days.Profile1",
      GoogleWebMostActiveAccount::kPrimaryAccount, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
      1, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
      "Last28Days",
      1, 1);

  // Switching-candidate cohort histograms are not emitted without a candidate.
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount."
      "WithSwitchingCandidate.Last28Days",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount."
      "WithSwitchingCandidate.Last28Days",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.ActiveDays.SwitchingCandidate."
      "Last28Days",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
      "WithSwitchingCandidate.Last28Days",
      0);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       DailyTimerEmitsSwitchingCandidateSliceOnlyForNonPrimaryCandidate) {
  const AccountInfo primary =
      SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));
  const GaiaId gaia_candidate("gaia_candidate");
  identity_test_env_.SetCookieAccounts({
      {"primary@gmail.com", primary.GetGaiaId()},
      {"candidate@gmail.com", gaia_candidate},
  });

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // Day 0: primary=1, candidate=1, unparameterized=1.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/1/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));

  // A candidate equal to the primary account must NOT trigger the switching
  // candidate slice.
  account_preview_data_service_.SetPreferredAccountForSwitching(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = primary.GetGaiaId()});
  {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(1));
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
        GoogleWebMostActiveAccount::kPrimaryAccount, 1);
    histogram_tester.ExpectTotalCount(
        "Signin.GoogleWebAccountAlignment.MostActiveAccount."
        "WithSwitchingCandidate.Last28Days",
        0);
    histogram_tester.ExpectTotalCount(
        "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount."
        "WithSwitchingCandidate.Last28Days",
        0);
    histogram_tester.ExpectTotalCount(
        "Signin.GoogleWebAccountAlignment.ActiveDays.SwitchingCandidate."
        "Last28Days",
        0);
    histogram_tester.ExpectTotalCount(
        "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
        "WithSwitchingCandidate.Last28Days",
        0);
  }

  // Day 1: candidate gains a second day (primary=1, candidate=2) and becomes
  // the preferred non-primary switching candidate.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/1/#inbox"));
  account_preview_data_service_.SetPreferredAccountForSwitching(
      AccountPreviewDataService::AccountPreviewPreference{.gaia_id =
                                                              gaia_candidate});
  {
    base::HistogramTester histogram_tester;
    task_environment_.FastForwardBy(base::Days(1));

    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
        GoogleWebMostActiveAccount::kSwitchingCandidate, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.MostActiveAccount."
        "WithSwitchingCandidate.Last28Days",
        GoogleWebMostActiveAccount::kSwitchingCandidate, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.MostActiveAccount."
        "WithSwitchingCandidate.Last28Days.Profile1",
        GoogleWebMostActiveAccount::kSwitchingCandidate, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
        1, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount."
        "WithSwitchingCandidate.Last28Days",
        1, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.ActiveDays.SwitchingCandidate."
        "Last28Days",
        2, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.ActiveDays.SwitchingCandidate."
        "Last28Days.Profile1",
        2, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
        "Last28Days",
        1, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
        "WithSwitchingCandidate.Last28Days",
        1, 1);
  }
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       CookieJarReorderingPreservesGaiaIdKeyedCounts) {
  const GaiaId gaia_personal("gaia_personal");
  const GaiaId gaia_work("gaia_work");
  SignInPrimaryAccount("personal@gmail.com", gaia_personal);

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      /*account_preview_data_service=*/nullptr, profile_metrics_service_);

  // Day 0: cookie jar order [personal (index 0), work (index 1)].
  identity_test_env_.SetCookieAccounts({
      {"personal@gmail.com", gaia_personal},
      {"work@example.com", gaia_work},
  });
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_personal), 1);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_work), 0);

  // Day 1: reorder cookie jar to [work (index 0), personal (index 1)].
  task_environment_.AdvanceClock(base::Days(1));
  identity_test_env_.SetCookieAccounts({
      {"work@example.com", gaia_work},
      {"personal@gmail.com", gaia_personal},
  });
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/1/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://calendar.google.com/calendar/u/0/r"));

  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_personal), 2);
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_work), 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest, ShutdownStopsDailyTimerCleanly) {
  SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  task_environment_.FastForwardBy(base::Days(1));
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 1);

  recorder.Shutdown();

  task_environment_.FastForwardBy(base::Days(2));
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       DailyTimerWaitsForRefreshTokensLoadedBeforeEmitting) {
  SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));
  const AccountInfo other = identity_test_env_.MakeAccountAvailable(
      "other@example.com", {.gaia_id = GaiaId("gaia_other")});

  // Persist prior usage and a stale timer timestamp so startup emission is due
  // once refresh tokens finish loading, verifying it sees refresh-token
  // accounts to classify `other` as `kOtherAccount`.
  pref_service_.SetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime,
                        base::Time::Now() - base::Days(1));
  SigninPrefs(pref_service_)
      .SetGoogleWebActiveDays(other.GetGaiaId(), 0b11,
                              base::Time::Now().UTCMidnight());

  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
  ASSERT_FALSE(identity_test_env_.identity_manager()->AreRefreshTokensLoaded());

  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_,
      run_loop.QuitClosure());

  // Must not emit before refresh tokens finish loading.
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 0);

  identity_test_env_.ReloadAccountsFromDisk();
  identity_test_env_.WaitForRefreshTokensLoaded();
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kOtherAccount, 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       RecordsAgainOnSameUtcDayAfterSigninPrefsPruned) {
  const GaiaId gaia_0("gaia_0");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  ASSERT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);

  // Simulate SigninPrefs pruning, then a new interaction on the same UTC day.
  SigninPrefs(pref_service_).RemoveAllAccountPrefsExcept({});
  ASSERT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);

  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       DoesNotTriggerNetworkFetchWhenCookieJarIsStale) {
  SignInPrimaryAccount("personal@gmail.com", GaiaId("gaia_0"));
  ASSERT_FALSE(identity_test_env_.identity_manager()
                   ->GetCachedAccountsInCookieJar()
                   .AreAccountsFresh());
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 0);

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  recorder.RecordUrlInteraction(GURL("https://example.com/page"));
  recorder.RecordUrlInteraction(GURL("https://docs.google.com/document/d/abc"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=0"));
  task_environment_.FastForwardBy(base::Days(1));

  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kNoUsage, 1);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 1);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       ColdStartupWaitsForInFlightSwitchingCandidateRefreshBeforeEmitting) {
  const AccountInfo primary =
      SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));
  const GaiaId gaia_candidate("gaia_candidate");
  identity_test_env_.SetCookieAccounts({
      {"primary@gmail.com", primary.GetGaiaId()},
      {"candidate@gmail.com", gaia_candidate},
  });

  // Simulate a >=24h cold startup where primary has 3 active days, switching
  // candidate has 15 active days, and `AccountPreviewDataService`'s 24h
  // refresh cleared the stored switching preference while its batch fetch is
  // in flight.
  const base::Time today = base::Time::Now().UTCMidnight();
  SigninPrefs(pref_service_)
      .SetGoogleWebActiveDays(primary.GetGaiaId(), 0b111, today);
  SigninPrefs(pref_service_)
      .SetGoogleWebActiveDays(gaia_candidate, (1 << 15) - 1, today);
  pref_service_.SetInteger(prefs::kGoogleWebUnparameterizedActiveDaysBitmask,
                           0b11);
  pref_service_.SetTime(prefs::kGoogleWebUnparameterizedLastActiveDay, today);
  pref_service_.SetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime,
                        base::Time::Now() - base::Days(1));

  account_preview_data_service_.SetPreferredAccountForSwitching(std::nullopt);
  account_preview_data_service_.set_defer_switching_account_requests(true);

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);

  // Emission must wait for the in-flight batch fetch rather than emitting
  // `kOtherAccount` with zero `.WithSwitchingCandidate` samples.
  EXPECT_TRUE(
      account_preview_data_service_.HasPendingSwitchingAccountRequests());
  EXPECT_EQ(
      account_preview_data_service_.last_switching_account_request_timeout(),
      GoogleWebAccountAlignmentRecorder::kSwitchingCandidateFetchTimeout);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 0);

  // Once the batch refresh completes, emission uses the resolved switching
  // candidate and populates all `.WithSwitchingCandidate` histograms.
  account_preview_data_service_.RunPendingSwitchingAccountRequests(
      AccountPreviewDataService::AccountPreviewPreference{.gaia_id =
                                                              gaia_candidate});

  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kSwitchingCandidate, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount."
      "WithSwitchingCandidate.Last28Days",
      GoogleWebMostActiveAccount::kSwitchingCandidate, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount."
      "WithSwitchingCandidate.Last28Days",
      3, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.SwitchingCandidate."
      "Last28Days",
      15, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
      "WithSwitchingCandidate.Last28Days",
      2, 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       SignOutCancelsPendingSwitchingCandidateEmission) {
  const AccountInfo primary =
      SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));
  const GaiaId gaia_candidate("gaia_candidate");
  pref_service_.SetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime,
                        base::Time::Now() - base::Days(1));
  account_preview_data_service_.set_defer_switching_account_requests(true);

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      &account_preview_data_service_, profile_metrics_service_);
  ASSERT_TRUE(
      account_preview_data_service_.HasPendingSwitchingAccountRequests());

  identity_test_env_.ClearPrimaryAccount();
  account_preview_data_service_.RunPendingSwitchingAccountRequests(
      AccountPreviewDataService::AccountPreviewPreference{.gaia_id =
                                                              gaia_candidate});

  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 0);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       NullAccountPreviewDataServiceEmitsAsynchronously) {
  const AccountInfo primary =
      SignInPrimaryAccount("primary@gmail.com", GaiaId("gaia_primary"));
  identity_test_env_.SetCookieAccounts(
      {{"primary@gmail.com", primary.GetGaiaId()}});
  pref_service_.SetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime,
                        base::Time::Now() - base::Days(1));

  base::HistogramTester histogram_tester;
  GoogleWebAccountAlignmentRecorder* recorder_ptr = nullptr;
  int before_emit_calls = 0;
  base::RunLoop run_loop;
  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager(),
      /*account_preview_data_service=*/nullptr, profile_metrics_service_,
      base::BindLambdaForTesting([&]() {
        ++before_emit_calls;
        ASSERT_NE(recorder_ptr, nullptr);
        recorder_ptr->RecordUrlInteraction(
            GURL("https://mail.google.com/mail/u/0/#inbox"));
        run_loop.Quit();
      }));
  recorder_ptr = &recorder;

  // Must not run `before_emit_callback_` synchronously inside the constructor.
  EXPECT_EQ(before_emit_calls, 0);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days", 0);

  run_loop.Run();

  EXPECT_EQ(before_emit_calls, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      GoogleWebMostActiveAccount::kPrimaryAccount, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
      1, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount."
      "WithSwitchingCandidate.Last28Days",
      0);
}

}  // namespace
}  // namespace signin
