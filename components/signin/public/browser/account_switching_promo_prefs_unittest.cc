// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_switching_promo_prefs.h"

#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"

namespace signin {

namespace {

constexpr char kSwitchedAwayHistogram[] =
    "Signin.AccountSwitchingPromo.SwitchedAwayWithin24Hours";

}  // namespace

class AccountSwitchingPromoPrefsTest : public PlatformTest {
 public:
  AccountSwitchingPromoPrefsTest() {
    RegisterAccountSwitchingPromoLocalStatePrefs(pref_service_.registry());
  }

 protected:
  // Returns the test `PrefService`.
  PrefService& pref_service() { return pref_service_; }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple pref_service_;
  const GaiaId account_a_ = GaiaId("gaia_a");
  const GaiaId account_b_ = GaiaId("gaia_b");
  const GaiaId account_c_ = GaiaId("gaia_c");
  const GaiaId account_d_ = GaiaId("gaia_d");
};

TEST_F(AccountSwitchingPromoPrefsTest, InitiallyAllowed) {
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
}

TEST_F(AccountSwitchingPromoPrefsTest, SwitchingAccountsSuppressesReversePair) {
  // User switches from Account B to Account A.
  SuppressAccountSwitchingReversePair(pref_service(), account_b_, account_a_);

  // Reverse pair (A -> B) is suppressed, whereas (A -> C) is allowed.
  EXPECT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_c_));
}

// Tests that explicitly dismissing the account switching promo twice for a
// specific (`account_a_`, `account_b_`) pair suppresses that pair from being
// shown, while other pairs and the reverse direction (`account_b_`,
// `account_a_`) remain allowed.
TEST_F(AccountSwitchingPromoPrefsTest,
       ExplicitDismissalSuppressesPairAtTwoDismissals) {
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));

  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  EXPECT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
  // Another pair (A -> C) remains eligible in per-pair prefs.
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_c_));
  // The reverse direction (B -> A) remains eligible as well.
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_b_, account_a_));
}

// Tests that calling `DeleteAccountSwitchingPromoStateForRemovedAccounts()`
// deletes stored explicit dismissal state when the target account is removed,
// while preserving dismissal state for pairs where both accounts remain on the
// device.
TEST_F(AccountSwitchingPromoPrefsTest,
       RemovingTargetAccountDeletesPairDismissalStateFromPrefs) {
  // Dismiss (A -> B) twice and (A -> C) twice.
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_c_);
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_c_);

  // Also dismiss (C -> D) twice.
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_c_,
                                                 account_d_);
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_c_,
                                                 account_d_);

  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_c_));
  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_c_, account_d_));

  // Remove Account B from the device; A, C, and D remain active.
  DeleteAccountSwitchingPromoStateForRemovedAccounts(
      pref_service(), {account_a_, account_c_, account_d_});

  // Since Account B was removed, the (A -> B) dismissal history is deleted.
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
  // Since both A and C remain active, (A -> C) remains suppressed.
  EXPECT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_c_));
  // Unrelated pair (C -> D) also remains suppressed.
  EXPECT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_c_, account_d_));
}

// Tests that calling `DeleteAccountSwitchingPromoStateForRemovedAccounts()`
// deletes stored explicit dismissal state when the primary account is removed.
TEST_F(AccountSwitchingPromoPrefsTest,
       RemovingPrimaryAccountDeletesPairDismissalStateFromPrefs) {
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));

  // Remove primary Account A from the device; B remains active.
  DeleteAccountSwitchingPromoStateForRemovedAccounts(pref_service(),
                                                     {account_b_});

  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
}

// Tests that removing the primary account of a pair deletes its reverse switch
// suppression, while preserving suppression of pairs where both accounts
// remain on the device.
TEST_F(AccountSwitchingPromoPrefsTest,
       RemovingPrimaryAccountDeletesReverseSwitchSuppression) {
  // User switches from Account B to Account A, suppressing (A -> B).
  SuppressAccountSwitchingReversePair(pref_service(), account_b_, account_a_);
  // User switches from Account D to Account C, suppressing (C -> D).
  SuppressAccountSwitchingReversePair(pref_service(), account_d_, account_c_);

  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_c_, account_d_));

  // Remove Account A from the device; B, C, and D remain active.
  DeleteAccountSwitchingPromoStateForRemovedAccounts(
      pref_service(), {account_b_, account_c_, account_d_});

  // Reverse pair (A -> B) is cleared since primary Account A was removed.
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
  // Unaffected reverse pair (C -> D) remains suppressed.
  EXPECT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_c_, account_d_));
}

// Tests that removing the target account of a reverse suppressed pair deletes
// its suppression.
TEST_F(AccountSwitchingPromoPrefsTest,
       RemovingTargetAccountDeletesReverseSwitchSuppression) {
  // User switches from Account B to Account A, suppressing (A -> B).
  SuppressAccountSwitchingReversePair(pref_service(), account_b_, account_a_);
  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));

  // Remove target Account B from the device; A remains active.
  DeleteAccountSwitchingPromoStateForRemovedAccounts(pref_service(),
                                                     {account_a_});

  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
}

// Tests that calling `DeleteAccountSwitchingPromoStateForRemovedAccounts()`
// is safe when no preferences have been recorded.
TEST_F(AccountSwitchingPromoPrefsTest, DeleteOnEmptyPrefsIsNoOp) {
  // Calling on an uninitialized preference does not crash or corrupt state.
  DeleteAccountSwitchingPromoStateForRemovedAccounts(pref_service(), {});
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
}

// Tests that calling `DeleteAccountSwitchingPromoStateForRemovedAccounts()`
// is safe when no accounts are active.
TEST_F(AccountSwitchingPromoPrefsTest, EmptyActiveAccountsDeletesAllState) {
  // Record a dismissal, then delete with an empty active list.
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));

  DeleteAccountSwitchingPromoStateForRemovedAccounts(pref_service(), {});
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
}

// Tests that `DeleteAccountSwitchingPromoStateForRemovedAccounts()` does not
// notify the pref observers when no account referenced by the stored state was
// removed, and notifies them once when some state is deleted.
TEST_F(AccountSwitchingPromoPrefsTest,
       DeleteNotifiesObserversOnlyWhenStateIsDeleted) {
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  RecordAccountSwitchingPromoExplicitlyDismissed(pref_service(), account_a_,
                                                 account_b_);
  RecordAccountSwitchingPromoAccepted(pref_service(), account_c_);
  ASSERT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));

  int notification_count = 0;
  PrefChangeRegistrar registrar;
  registrar.Init(&pref_service());
  registrar.Add(kAccountSwitchingPromoStatePref,
                base::BindLambdaForTesting([&] { ++notification_count; }));

  // No account referenced by the stored state was removed.
  DeleteAccountSwitchingPromoStateForRemovedAccounts(
      pref_service(), {account_a_, account_b_, account_c_, account_d_});
  EXPECT_EQ(0, notification_count);
  EXPECT_FALSE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));

  // Account B was removed.
  DeleteAccountSwitchingPromoStateForRemovedAccounts(
      pref_service(), {account_a_, account_c_, account_d_});
  EXPECT_EQ(1, notification_count);
  EXPECT_TRUE(
      CanShowAccountSwitchingPromo(pref_service(), account_a_, account_b_));
}

// Tests that switching back to the previous account within 24 hours logs
// `true` exactly once.
TEST_F(AccountSwitchingPromoPrefsTest, SwitchingBackWithin24HoursLogsTrue) {
  base::HistogramTester histogram_tester;
  RecordAccountSwitchingPromoAccepted(pref_service(), account_b_);

  // Calls while the target account is still primary do not record anything.
  MaybeRecordAccountSwitchingRetention(pref_service(), account_b_);
  histogram_tester.ExpectTotalCount(kSwitchedAwayHistogram, 0);

  task_environment_.FastForwardBy(base::Hours(12));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_a_);
  histogram_tester.ExpectUniqueSample(kSwitchedAwayHistogram, true, 1);

  // The state is cleared once recorded.
  MaybeRecordAccountSwitchingRetention(pref_service(), account_b_);
  histogram_tester.ExpectTotalCount(kSwitchedAwayHistogram, 1);
}

// Tests that switching to a third account within 24 hours logs `true`.
TEST_F(AccountSwitchingPromoPrefsTest,
       SwitchingToOtherAccountWithin24HoursLogsTrue) {
  base::HistogramTester histogram_tester;
  RecordAccountSwitchingPromoAccepted(pref_service(), account_b_);
  task_environment_.FastForwardBy(base::Hours(1));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_c_);
  histogram_tester.ExpectUniqueSample(kSwitchedAwayHistogram, true, 1);
}

// Tests that signing out within 24 hours logs `true`.
TEST_F(AccountSwitchingPromoPrefsTest, SigningOutWithin24HoursLogsTrue) {
  base::HistogramTester histogram_tester;
  RecordAccountSwitchingPromoAccepted(pref_service(), account_b_);
  task_environment_.FastForwardBy(base::Hours(1));
  MaybeRecordAccountSwitchingRetention(pref_service(), GaiaId());
  histogram_tester.ExpectUniqueSample(kSwitchedAwayHistogram, true, 1);
}

// Tests that keeping the target account as primary for 24 hours logs `false`.
TEST_F(AccountSwitchingPromoPrefsTest, RetainingFor24HoursLogsFalse) {
  base::HistogramTester histogram_tester;
  RecordAccountSwitchingPromoAccepted(pref_service(), account_b_);

  // Before 24 hours have elapsed, checking retention records nothing.
  task_environment_.FastForwardBy(base::Hours(5));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_b_);
  histogram_tester.ExpectTotalCount(kSwitchedAwayHistogram, 0);

  task_environment_.FastForwardBy(base::Hours(20));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_b_);
  histogram_tester.ExpectUniqueSample(kSwitchedAwayHistogram, false, 1);
}

// Tests that staying on the target account logs nothing at 24 hours minus 1
// second, and logs `false` at exactly 24 hours.
TEST_F(AccountSwitchingPromoPrefsTest, Exact24HoursBoundaryLogsFalse) {
  base::HistogramTester histogram_tester;
  RecordAccountSwitchingPromoAccepted(pref_service(), account_b_);

  task_environment_.FastForwardBy(base::Hours(24) - base::Seconds(1));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_b_);
  histogram_tester.ExpectTotalCount(kSwitchedAwayHistogram, 0);

  task_environment_.FastForwardBy(base::Seconds(1));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_b_);
  histogram_tester.ExpectUniqueSample(kSwitchedAwayHistogram, false, 1);
}

// Tests that switching away after 24 hours have elapsed logs `false` (and
// clears the pending state) when that switch triggers the first evaluation.
TEST_F(AccountSwitchingPromoPrefsTest, SwitchingBackAfter24HoursLogsFalse) {
  base::HistogramTester histogram_tester;
  RecordAccountSwitchingPromoAccepted(pref_service(), account_b_);

  task_environment_.FastForwardBy(base::Hours(30));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_a_);
  histogram_tester.ExpectUniqueSample(kSwitchedAwayHistogram, false, 1);

  MaybeRecordAccountSwitchingRetention(pref_service(), account_a_);
  histogram_tester.ExpectTotalCount(kSwitchedAwayHistogram, 1);
}

// Tests that removing the target account from the device clears the pending
// retention state, so nothing is logged afterwards.
TEST_F(AccountSwitchingPromoPrefsTest,
       RemovingTargetAccountDeletesRetentionState) {
  base::HistogramTester histogram_tester;
  RecordAccountSwitchingPromoAccepted(pref_service(), account_b_);
  DeleteAccountSwitchingPromoStateForRemovedAccounts(pref_service(),
                                                     {account_a_});
  task_environment_.FastForwardBy(base::Hours(1));
  MaybeRecordAccountSwitchingRetention(pref_service(), account_a_);
  histogram_tester.ExpectTotalCount(kSwitchedAwayHistogram, 0);
}

// Tests that `MaybeRecordAccountSwitchingRetention()` logs nothing when no
// promo switch was accepted.
TEST_F(AccountSwitchingPromoPrefsTest, NoMetricLoggedWhenNoSwitchAccepted) {
  base::HistogramTester histogram_tester;
  MaybeRecordAccountSwitchingRetention(pref_service(), account_a_);
  MaybeRecordAccountSwitchingRetention(pref_service(), GaiaId());
  histogram_tester.ExpectTotalCount(kSwitchedAwayHistogram, 0);
}

}  // namespace signin
