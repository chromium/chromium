// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/identity_manager/account_managed_status_finder.h"

#include <memory>

#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace signin {

TEST(AccountManagedStatusFinderStaticTest, MayBeEnterpriseDomain) {
  // List of example domains that are well-known to not be enterprise domains.
  // As a special case, this includes the empty string (which is often output
  // by extract-domain-from-email helpers if the email is invalid).
  static const char* kNonEnterpriseDomains[] = {
      "aol.com",     "gmail.com",     "googlemail.com",
      "hotmail.it",  "hotmail.co.uk", "hotmail.fr",
      "msn.com",     "live.com",      "qq.com",
      "yahoo.com",   "yahoo.com.tw",  "yahoo.fr",
      "yahoo.co.uk", "yandex.ru",     ""};

  // List of example domains that are potential enterprise domains.
  static const char* kPotentialEnterpriseDomains[] = {
      "google.com",
      "chromium.org",
      "hotmail.enterprise.com",
      "unknown-domain.asdf",
  };

  for (const char* username : kNonEnterpriseDomains) {
    EXPECT_FALSE(AccountManagedStatusFinder::MayBeEnterpriseDomain(username))
        << username;
  }
  for (const char* username : kPotentialEnterpriseDomains) {
    EXPECT_TRUE(AccountManagedStatusFinder::MayBeEnterpriseDomain(username))
        << username;
  }
}

TEST(AccountManagedStatusFinderStaticTest, MayBeEnterpriseUserBasedOnEmail) {
  // List of example emails that are well-known to not be enterprise users. This
  // includes some invalid of malformed emails.
  // clang-format off
  static const char* kNonEnterpriseUsers[] = {
      "fizz@aol.com",       "foo@gmail.com",         "bar@googlemail.com",
      "baz@hotmail.it",     "baz@hotmail.co.uk",     "baz@hotmail.fr",
      "user@msn.com",       "another_user@live.com", "foo@qq.com",
      "i_love@yahoo.com",   "i_love@yahoo.com.tw",   "i_love@yahoo.fr",
      "i_love@yahoo.co.uk", "user@yandex.ru",        "test",
      "test@", ""};
  // clang-format on

  // List of example emails that are potential enterprise users.
  static const char* kPotentialEnterpriseUsers[] = {
      "foo@google.com",
      "chrome_rules@chromium.org",
      "user@hotmail.enterprise.com",
      "user@unknown-domain.asdf",
  };

  for (const char* username : kNonEnterpriseUsers) {
    EXPECT_FALSE(
        AccountManagedStatusFinder::MayBeEnterpriseUserBasedOnEmail(username))
        << username;
  }
  for (const char* username : kPotentialEnterpriseUsers) {
    EXPECT_TRUE(
        AccountManagedStatusFinder::MayBeEnterpriseUserBasedOnEmail(username))
        << username;
  }
}

class AccountManagedStatusFinderTest : public testing::Test {
 public:
  AccountManagedStatusFinderTest() = default;

 protected:
  base::test::SingleThreadTaskEnvironment task_env_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  signin::IdentityTestEnvironment identity_env_;
};

TEST_F(AccountManagedStatusFinderTest, GmailAccountDeterminedImmediately) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");

  // Simple case: An @gmail.com account should be immediately determined as
  // non-enterprise.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerGmail);
}

TEST_F(AccountManagedStatusFinderTest, GooglemailAccountDeterminedImmediately) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@googlemail.com");

  // Simple case: An @googlemail.com account should be immediately determined as
  // non-enterprise.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerGmail);
}

TEST_F(AccountManagedStatusFinderTest,
       WellKnownConsumerAccountDeterminedImmediately) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@hotmail.com");

  // An account from a well-known consumer domain should be immediately
  // determined as non-enterprise.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerWellKnown);
}

TEST_F(AccountManagedStatusFinderTest,
       GoogleDotComAccountDeterminedImmediately) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@google.com");

  // Special case: An @google.com account should be immediately identified.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kEnterpriseGoogleDotCom);
}

TEST_F(AccountManagedStatusFinderTest, EnterpriseAccountDeterminedImmediately) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");

  // The full account info is already available before the
  // AccountManagedStatusFinder gets created.
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"enterprise.com", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");

  // The AccountManagedStatusFinder should be able to immediately identify the
  // enterprise account based on the account info.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kEnterprise);
}

TEST_F(AccountManagedStatusFinderTest,
       NonEnterpriseAccountDeterminedImmediately) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");

  // The full account info is already available before the
  // AccountManagedStatusFinder gets created.
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");

  // The AccountManagedStatusFinder should be able to immediately identify the
  // non-enterprise account based on the account info.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerNotWellKnown);
}

TEST_F(AccountManagedStatusFinderTest,
       EnterpriseAccountDeterminedAsynchronously) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");

  // Since the extended account info is not available yet, the enterprise
  // account can not be identified immediately - it's only a potential
  // enterprise account for now, so the outcome is still pending.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Once the extended account info becomes available, the
  // AccountManagedStatusFinder should determine that it's an enterprise
  // account (because it has a non-empty hosted domain).
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"enterprise.com", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kEnterprise);
}

TEST_F(AccountManagedStatusFinderTest,
       NonEnterpriseAccountDeterminedAsynchronously) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");

  // An account from an unknown domain can not be identified immediately, so the
  // outcome is pending.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Once the extended account info becomes available, the
  // AccountManagedStatusFinder should determine that it's *not* an enterprise
  // account (because the hosted domain is empty).
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerNotWellKnown);
}

TEST_F(AccountManagedStatusFinderTest, KeepsWaitingOnPartialAccountInfoUpdate) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");

  // An account from an unknown domain can not be identified immediately, so the
  // outcome is pending.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  ASSERT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // The AccountInfo gets updated partially, but it's not known yet whether it's
  // an enterprise account (because the hosted domain remains unset). The
  // AccountManagedStatusFinder should keep waiting.
  EXPECT_CALL(outcome_determined, Run).Times(0);
  account = AccountInfo::Builder(account)
                .SetAvatarUrl("https://account.picture.url")
                .Build();
  identity_env_.UpdateAccountInfoForAccount(account);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Once the full extended account info becomes available, the
  // AccountManagedStatusFinder should determine the account type.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerNotWellKnown);
}

TEST_F(AccountManagedStatusFinderTest,
       KeepsWaitingOnDifferentAccountInfoUpdate) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");
  AccountInfo different_account =
      identity_env_.MakeAccountAvailable("different@not-an-enterprise.com");

  // An account from an unknown domain can not be identified immediately, so the
  // outcome is pending.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  ASSERT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // The AccountInfo for a different account becomes available. The
  // AccountManagedStatusFinder should ignore this irrelevant update.
  EXPECT_CALL(outcome_determined, Run).Times(0);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      different_account.GetAccountId(), different_account.GetEmail(),
      different_account.GetGaiaId(),
      /*hosted_domain=*/"", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Similarly, the AccountManagedStatusFinder should ignore if the different
  // account gets removed.
  EXPECT_CALL(outcome_determined, Run).Times(0);
  identity_env_.RemoveRefreshTokenForAccount(different_account.GetAccountId());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Once the full extended account info for the interesting account becomes
  // available, the AccountManagedStatusFinder should determine the account
  // type.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerNotWellKnown);
}

TEST_F(AccountManagedStatusFinderTest,
       KeepsWaitingOnAccountInfoUpdateBeforeTokensLoaded) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");
  // Simulate refresh tokens not being loaded state.
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Outcome is pending until tokens are loaded.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  ASSERT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // The account info gets determined before the refresh tokens finish loading.
  // AccountManagedStatusFinder should keep waiting.
  EXPECT_CALL(outcome_determined, Run).Times(0);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"enterprise.com", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");

  // Once the refresh tokens are loaded, the outcome should be determined
  // immediately, since the account info was already available.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.ReloadAccountsFromDisk();
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kEnterprise);
}

TEST_F(AccountManagedStatusFinderTest, ErrorOnNonExistentAccount) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");

  // The account gets removed before the AccountManagedStatusFinder is created.
  identity_env_.RemoveRefreshTokenForAccount(account.GetAccountId());

  // The AccountManagedStatusFinder should detect this and immediately report an
  // error.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kError);
}

TEST_F(AccountManagedStatusFinderTest, ErrorOnAccountRemoved) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");

  // The account exists at the time the AccountManagedStatusFinder is created,
  // but its status is not known yet.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  ASSERT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Before the status can be determined, the account gets removed.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.RemoveRefreshTokenForAccount(account.GetAccountId());

  // The AccountManagedStatusFinder should detect this and report an error.
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kError);
}

TEST_F(AccountManagedStatusFinderTest,
       GmailAccountDeterminedImmediatelyAfterRefreshTokensAreLoaded) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");
  // Simulate refresh tokens not being loaded state.
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Outcome is pending until tokens are loaded.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // An @gmail.com account should be immediately determined as such after
  // refresh tokens are loaded.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.ReloadAccountsFromDisk();
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerGmail);
}

TEST_F(
    AccountManagedStatusFinderTest,
    WellKnownConsumerAccountDeterminedImmediatelyAfterRefreshTokensAreLoaded) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@hotmail.com");
  // Simulate refresh tokens not being loaded state.
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Outcome is pending until tokens are loaded.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // An account from a well-known consumer domain should be immediately
  // determined as such after refresh tokens are loaded.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.ReloadAccountsFromDisk();
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerWellKnown);
}

TEST_F(AccountManagedStatusFinderTest,
       ErrorOnNonExistentAccountImmediatelyAfterRefreshTokensAreLoaded) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");
  // The account gets removed before the AccountManagedStatusFinder is created.
  identity_env_.RemoveRefreshTokenForAccount(account.GetAccountId());
  // Simulate refresh tokens not being loaded state.
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Outcome is pending until tokens are loaded.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // The AccountManagedStatusFinder should detect non-existent account and
  // immediately report an error after refresh tokens are loaded.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.ReloadAccountsFromDisk();
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kError);
}

TEST_F(AccountManagedStatusFinderTest,
       EnterpriseAccountDeterminedAsynchronouslyAfterRefreshTokensAreLoaded) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");
  // Simulate refresh tokens not being loaded state.
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Outcome is pending until tokens are loaded.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Since the extended account info is not available yet, the enterprise
  // account can not be identified immediately after refresh tokens are loaded -
  // it's only a potential enterprise account for now, so the outcome is still
  // pending.
  identity_env_.ReloadAccountsFromDisk();
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Once the extended account info becomes available, the
  // AccountManagedStatusFinder should determine that it's an enterprise
  // account (because it has a non-empty hosted domain).
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"enterprise.com", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kEnterprise);
}

TEST_F(AccountManagedStatusFinderTest, TimeoutTriggered) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");

  // Account email doesn't match any known patterns, need to wait for the
  // account info fetch.
  base::MockCallback<base::OnceClosure> outcome_determined;
  base::TimeDelta timeout(base::Seconds(30));
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get(), timeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Fast-forwarding the time past the timeout deadline should trigger the
  // callback and set the outcome to `kTimeout`.
  EXPECT_CALL(outcome_determined, Run);
  task_env_.FastForwardBy(timeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kTimeout);
}

// Verifies that a finite timeout fires even if refresh tokens never load, and
// that late token loading afterwards is safely ignored.
TEST_F(AccountManagedStatusFinderTest,
       TimeoutTriggeredBeforeRefreshTokensLoaded) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  base::test::TestFuture<void> outcome_determined;
  constexpr base::TimeDelta kTimeout = base::Seconds(30);
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.GetCallback(), kTimeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  task_env_.FastForwardBy(kTimeout - base::Milliseconds(1));
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  task_env_.FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(outcome_determined.IsReady());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kTimeout);

  // Late refresh token loading must not re-fire the callback or change outcome.
  identity_env_.ReloadAccountsFromDisk();
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kTimeout);
}

// Verifies that loading refresh tokens before the deadline determines the
// outcome and stops the timeout timer.
TEST_F(AccountManagedStatusFinderTest,
       TimeoutNotTriggeredIfRefreshTokensLoadBeforeDeadline) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  base::test::TestFuture<void> outcome_determined;
  constexpr base::TimeDelta kTimeout = base::Seconds(30);
  constexpr base::TimeDelta kTokenLoadDelay = base::Seconds(10);
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.GetCallback(), kTimeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  task_env_.FastForwardBy(kTokenLoadDelay);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  identity_env_.ReloadAccountsFromDisk();
  EXPECT_TRUE(outcome_determined.IsReady());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerGmail);

  // The outcome shouldn't change even after the timeout period passes.
  task_env_.FastForwardBy(kTimeout);
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerGmail);
}

// Verifies that a finite timeout bounds the total wait across both refresh
// token loading and the subsequent extended account info fetch.
TEST_F(AccountManagedStatusFinderTest,
       TimeoutAcrossRefreshTokensLoadAndAccountInfoFetch) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  base::test::TestFuture<void> outcome_determined;
  constexpr base::TimeDelta kTimeout = base::Seconds(30);
  constexpr base::TimeDelta kTokenLoadDelay = base::Seconds(10);
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.GetCallback(), kTimeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  // Refresh tokens load before the deadline, but account info is still pending.
  // The timer must continue running without resetting or shortening.
  task_env_.FastForwardBy(kTokenLoadDelay);
  identity_env_.ReloadAccountsFromDisk();
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  task_env_.FastForwardBy(kTimeout - kTokenLoadDelay - base::Milliseconds(1));
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  // Fast-forwarding the final millisecond reaches the total timeout.
  task_env_.FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(outcome_determined.IsReady());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kTimeout);
}

// Verifies that destroying the finder before refresh tokens load cleanly
// cancels the pending timeout timer.
TEST_F(AccountManagedStatusFinderTest,
       DestroyedBeforeRefreshTokensLoadedWithFiniteTimeout) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  base::test::TestFuture<void> outcome_determined;
  constexpr base::TimeDelta kTimeout = base::Seconds(30);
  auto finder = std::make_unique<AccountManagedStatusFinder>(
      identity_env_.identity_manager(), account.GetCoreAccountInfo(),
      outcome_determined.GetCallback(), kTimeout);
  EXPECT_EQ(finder->GetOutcome(),
            AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  finder.reset();
  identity_env_.ReloadAccountsFromDisk();
  task_env_.FastForwardBy(kTimeout);
  EXPECT_FALSE(outcome_determined.IsReady());
}

// Verifies that detecting a missing account when refresh tokens load resolves
// to kError and stops the timeout timer.
TEST_F(AccountManagedStatusFinderTest,
       TimeoutNotTriggeredIfMissingAccountDetectedWhenRefreshTokensLoad) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");
  CoreAccountInfo missing_account = account.GetCoreAccountInfo();
  identity_env_.RemoveRefreshTokenForAccount(missing_account.account_id);
  identity_env_.ResetToAccountsNotYetLoadedFromDiskState();

  base::test::TestFuture<void> outcome_determined;
  constexpr base::TimeDelta kTimeout = base::Seconds(30);
  constexpr base::TimeDelta kTokenLoadDelay = base::Seconds(10);
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    missing_account,
                                    outcome_determined.GetCallback(), kTimeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  task_env_.FastForwardBy(kTokenLoadDelay);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_FALSE(outcome_determined.IsReady());

  identity_env_.ReloadAccountsFromDisk();
  EXPECT_TRUE(outcome_determined.IsReady());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kError);

  // The outcome shouldn't change even after the timeout period passes.
  task_env_.FastForwardBy(kTimeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kError);
}

TEST_F(AccountManagedStatusFinderTest,
       TimeoutNotTriggeredIfAvailableImmediately) {
  AccountInfo account = identity_env_.MakeAccountAvailable("account@gmail.com");

  base::MockCallback<base::OnceClosure> outcome_determined;
  base::TimeDelta timeout(base::Seconds(30));
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get(), timeout);
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerGmail);

  // The callback shouldn't be invoked (the outcome was known immediately).
  EXPECT_CALL(outcome_determined, Run).Times(0);
  task_env_.FastForwardBy(timeout);
  // The outcome shouldn't change even after the timeout period passes.
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerGmail);
}

TEST_F(AccountManagedStatusFinderTest,
       TimeoutNotTriggeredAfterSuccessfulFetch) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");

  // An account from an unknown domain can not be identified immediately, so the
  // outcome is pending.
  base::MockCallback<base::OnceClosure> outcome_determined;
  base::TimeDelta timeout(base::Seconds(30));
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get(), timeout);
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Once the extended account info becomes available, the outcome should be
  // decided.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"", "Full Name", "Given Name", "en-US",
      /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerNotWellKnown);

  // The outcome shouldn't change even after the timeout period passes.
  task_env_.FastForwardBy(timeout);
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kConsumerNotWellKnown);
}

TEST_F(AccountManagedStatusFinderTest,
       AccountManagedStatusFinderDeletedBeforeOutcomeDecided) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");

  // Account email doesn't match any known patterns, need to wait for the
  // account info fetch.
  base::MockCallback<base::OnceClosure> outcome_determined;
  base::TimeDelta timeout(base::Seconds(30));

  // `AccountManagedStatusFinder` will be deleted before the outcome can be
  // determined, so the callback should never be called.
  EXPECT_CALL(outcome_determined, Run).Times(0);
  {
    AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                      account.GetCoreAccountInfo(),
                                      outcome_determined.Get(), timeout);
    EXPECT_EQ(finder.GetOutcome(),
              AccountManagedStatusFinder::Outcome::kPending);
  }
  // Fast-forwarding the time after the object is destroyed shouldn't trigger
  // the callback.
  task_env_.FastForwardBy(timeout);
}

TEST_F(AccountManagedStatusFinderTest,
       ImmediateOutcomeDoesNotRequireFullAccountInfo) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");

  // The info about hosted_domain is already available before the
  // AccountManagedStatusFinder gets created. Other parts of the info should not
  // be required for determining the outcome.
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"enterprise.com", /*full_name=*/"", /*given_name=*/"",
      /*locale=*/"", /*picture_url=*/"");

  // The AccountManagedStatusFinder should be able to immediately identify the
  // enterprise account based on the hosted_domain in the account info.
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    base::DoNothing());
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kEnterprise);
}

TEST_F(AccountManagedStatusFinderTest,
       DelayedOutcomeDoesNotRequireFullAccountInfo) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@enterprise.com");

  // Since the extended account info is not available yet, the enterprise
  // account can not be identified immediately - it's only a potential
  // enterprise account for now, so the outcome is still pending.
  base::MockCallback<base::OnceClosure> outcome_determined;
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get());
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);

  // Once the non-empty hosted_domain in the account info becomes available, the
  // AccountManagedStatusFinder should determine that it's an enterprise
  // account.
  EXPECT_CALL(outcome_determined, Run);
  identity_env_.SimulateSuccessfulFetchOfAccountInfo(
      account.GetAccountId(), account.GetEmail(), account.GetGaiaId(),
      /*hosted_domain=*/"enterprise.com", /*full_name=*/"", /*given_name=*/"",
      /*locale=*/"", /*picture_url=*/"");
  EXPECT_EQ(finder.GetOutcome(),
            AccountManagedStatusFinder::Outcome::kEnterprise);
}

TEST_F(AccountManagedStatusFinderTest, ImmediateOutcomeAuthError) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");
  identity_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  base::MockCallback<base::OnceClosure> outcome_determined;
  // Need to specify the timeout, otherwise `AccountManagedStatusFinder` ignores
  // auth errors.
  base::TimeDelta timeout(base::Seconds(30));
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get(), timeout);

  // Since the account has a persistent auth error, the outcome should be
  // decided immediately.
  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kTimeout);
  EXPECT_CALL(outcome_determined, Run).Times(0);
}

TEST_F(AccountManagedStatusFinderTest, DelayedOutcomeAuthError) {
  AccountInfo account =
      identity_env_.MakeAccountAvailable("account@not-an-enterprise.com");

  base::MockCallback<base::OnceClosure> outcome_determined;
  // Need to specify the timeout, otherwise `AccountManagedStatusFinder` ignores
  // auth errors.
  base::TimeDelta timeout(base::Seconds(30));
  AccountManagedStatusFinder finder(identity_env_.identity_manager(),
                                    account.GetCoreAccountInfo(),
                                    outcome_determined.Get(), timeout);

  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kPending);
  EXPECT_CALL(outcome_determined, Run);

  identity_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  EXPECT_EQ(finder.GetOutcome(), AccountManagedStatusFinder::Outcome::kTimeout);
}

}  // namespace signin
