// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/core/browser/google_web_account_alignment_recorder.h"

#include <string>
#include <string_view>

#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/testing_pref_service.h"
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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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
      pref_service_, *identity_test_env_.identity_manager());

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

TEST_F(GoogleWebAccountAlignmentRecorderTest, SignedOutProfileDoesNotRecord) {
  const GaiaId gaia_0("gaia_0");
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager());

  // Signed-out profiles must not record local prefs.
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://docs.google.com/document/d/abc/edit"));

  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 0);
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 0);
  EXPECT_FALSE(SigninPrefs(pref_service_).HasAccountPrefs(gaia_0));

  // After signing in, new interactions are recorded without backfilling.
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  recorder.RecordUrlInteraction(GURL("https://drive.google.com/drive/u/0/"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_0), 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       RecordsWhenPrimaryAccountHasInvalidCredentials) {
  const GaiaId gaia_primary("gaia_primary");
  SignInPrimaryAccount("primary@gmail.com", gaia_primary);
  identity_test_env_.SetInvalidRefreshTokenForPrimaryAccount();
  identity_test_env_.SetCookieAccounts({{"primary@gmail.com", gaia_primary}});

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager());

  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  EXPECT_EQ(recorder.GetActiveDaysLast28Days(gaia_primary), 1);
}

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       CookieJarReorderingPreservesGaiaIdKeyedCounts) {
  const GaiaId gaia_personal("gaia_personal");
  const GaiaId gaia_work("gaia_work");
  SignInPrimaryAccount("personal@gmail.com", gaia_personal);

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager());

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

TEST_F(GoogleWebAccountAlignmentRecorderTest,
       RecordsAgainOnSameUtcDayAfterSigninPrefsPruned) {
  const GaiaId gaia_0("gaia_0");
  SignInPrimaryAccount("personal@gmail.com", gaia_0);
  identity_test_env_.SetCookieAccounts({{"personal@gmail.com", gaia_0}});

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager());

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

  GoogleWebAccountAlignmentRecorder recorder(
      pref_service_, *identity_test_env_.identity_manager());

  recorder.RecordUrlInteraction(GURL("https://example.com/page"));
  recorder.RecordUrlInteraction(GURL("https://docs.google.com/document/d/abc"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/u/0/#inbox"));
  recorder.RecordUrlInteraction(
      GURL("https://mail.google.com/mail/?authuser=0"));
  EXPECT_EQ(recorder.GetUnparameterizedNonSearchActiveDaysLast28Days(), 1);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
}

}  // namespace
}  // namespace signin
