// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_list_utils.h"

#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/browser/test_account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/scoped_feature_list.h"
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace signin {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Property;
using ::testing::Test;

constexpr char kEmail1[] = "acc1@gmail.com";
constexpr char kEmail2[] = "acc2@gmail.com";
constexpr char kEmail3[] = "acc3@gmail.com";
constexpr char kEmail4[] = "acc4@gmail.com";

auto HasGaiaId(const GaiaId& gaia_id) {
  return Property(&AccountInfo::GetGaiaId, gaia_id);
}

#if BUILDFLAG(IS_ANDROID)
base::test::ScopedFeatureList CreateRestrictSigninFeatureList(bool enabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureState(
      switches::kSupportRestrictSigninToPatternPolicy, enabled);
  return feature_list;
}
#endif  // BUILDFLAG(IS_ANDROID)

class AccountPreviewOrderedAccountsTest : public Test {
 public:
#if BUILDFLAG(IS_ANDROID)
  explicit AccountPreviewOrderedAccountsTest(
      bool enable_restrict_signin_to_pattern = true)
      : scoped_feature_list_(CreateRestrictSigninFeatureList(
            enable_restrict_signin_to_pattern)) {}
#endif  // BUILDFLAG(IS_ANDROID)

  void SetUp() override {
    local_state_.registry()->RegisterStringPref(
        prefs::kGoogleServicesUsernamePattern, std::string());
  }

  // Seeds accounts in `identity_test_env_` so that base
  // `GetOrderedAccountsForDisplay()` returns them in the exact order of
  // `emails` across Desktop (cookie jar), Android, and iOS (device accounts).
  std::vector<AccountInfo> MakeAccountsAvailableInOrder(
      std::initializer_list<const char*> emails) {
    std::vector<AccountInfo> accounts;
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
    std::vector<CookieParamsForTest> cookie_params;
#endif
    for (const char* email : emails) {
      AccountInfo info = identity_test_env_.MakeAccountAvailable(email);
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
      cookie_params.push_back({std::string(info.GetEmail()), info.GetGaiaId()});
#endif
      accounts.push_back(std::move(info));
    }
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
    identity_test_env_.SetCookieAccounts(cookie_params);
#endif
    return accounts;
  }

  IdentityManager* identity_manager() {
    return identity_test_env_.identity_manager();
  }

#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_ANDROID)
  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  IdentityTestEnvironment identity_test_env_;
  TestAccountPreviewDataService preview_service_;
};

// Verifies that an empty identity state returns an empty account list.
TEST_F(AccountPreviewOrderedAccountsTest, EmptyAccounts) {
  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              IsEmpty());
}

// Verifies that a null `AccountPreviewDataService` preserves the default
// display order.
TEST_F(AccountPreviewOrderedAccountsTest,
       NullPreviewServicePreservesDefaultOrder) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  EXPECT_THAT(GetOrderedAccountsForDisplay(
                  *identity_manager(), /*account_preview_data_service=*/nullptr,
                  &local_state_),
              ElementsAre(HasGaiaId(seeded[0].GetGaiaId()),
                          HasGaiaId(seeded[1].GetGaiaId())));
}

// Verifies that an unset sign-in preference preserves the default display
// order.
TEST_F(AccountPreviewOrderedAccountsTest,
       UnsetPreferencePreservesDefaultOrder) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              ElementsAre(HasGaiaId(seeded[0].GetGaiaId()),
                          HasGaiaId(seeded[1].GetGaiaId())));
}

// Verifies that when signed out, `GetPreferredAccountForSignin()` moves to the
// front while preserving the relative order of remaining accounts.
TEST_F(AccountPreviewOrderedAccountsTest,
       PromotesPreferredAccountToFrontWhenSignedOut) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2, kEmail3});
  ASSERT_EQ(seeded.size(), 3u);

  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[2].GetGaiaId()});

  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              ElementsAre(HasGaiaId(seeded[2].GetGaiaId()),
                          HasGaiaId(seeded[0].GetGaiaId()),
                          HasGaiaId(seeded[1].GetGaiaId())));
}

// Verifies that preferring the account already at the front leaves ordering
// unchanged.
TEST_F(AccountPreviewOrderedAccountsTest,
       PreferredAccountAlreadyFirstPreservesOrder) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2, kEmail3});
  ASSERT_EQ(seeded.size(), 3u);

  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[0].GetGaiaId()});

  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              ElementsAre(HasGaiaId(seeded[0].GetGaiaId()),
                          HasGaiaId(seeded[1].GetGaiaId()),
                          HasGaiaId(seeded[2].GetGaiaId())));
}

// Verifies that an unknown preferred Gaia ID leaves the default display order
// unchanged.
TEST_F(AccountPreviewOrderedAccountsTest, IgnoresUnknownPreferredAccount) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = GaiaId("unknown_gaia_id")});

  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              ElementsAre(HasGaiaId(seeded[0].GetGaiaId()),
                          HasGaiaId(seeded[1].GetGaiaId())));
}

// Verifies that an account disallowed by
// `prefs::kGoogleServicesUsernamePattern` in `local_state` is excluded even
// when preferred.
TEST_F(AccountPreviewOrderedAccountsTest,
       FiltersDisallowedPreferredAccountWhenLocalStateProvided) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "acc1@.*");
  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[1].GetGaiaId()});

  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              ElementsAre(HasGaiaId(seeded[0].GetGaiaId())));
}

// Verifies that a primary account disallowed by
// `prefs::kGoogleServicesUsernamePattern` in `local_state` is excluded.
TEST_F(AccountPreviewOrderedAccountsTest,
       FiltersDisallowedPrimaryAccountWhenLocalStateProvided) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  identity_test_env_.SetPrimaryAccount(kEmail2, ConsentLevel::kSignin);
  EXPECT_THAT(GetOrderedAccountsForDisplay(identity_manager(), &local_state_),
              ElementsAre(HasGaiaId(seeded[1].GetGaiaId()),
                          HasGaiaId(seeded[0].GetGaiaId())));

  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "acc1@.*");
  EXPECT_THAT(GetOrderedAccountsForDisplay(identity_manager(), &local_state_),
              ElementsAre(HasGaiaId(seeded[0].GetGaiaId())));
}

// Verifies that passing `nullptr` for `local_state` skips username-pattern
// filtering and promotes the preferred account.
TEST_F(AccountPreviewOrderedAccountsTest,
       NullLocalStateSkipsUsernamePatternFiltering) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "acc1@.*");
  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[1].GetGaiaId()});

  EXPECT_THAT(
      GetOrderedAccountsForDisplay(*identity_manager(), &preview_service_,
                                   /*local_state=*/nullptr),
      ElementsAre(HasGaiaId(seeded[1].GetGaiaId()),
                  HasGaiaId(seeded[0].GetGaiaId())));
}

// Verifies that when a primary account is signed in, it is placed first ahead
// of earlier accounts and `GetPreferredAccountForSignin()` is ignored.
TEST_F(AccountPreviewOrderedAccountsTest,
       PlacesPrimaryAccountFirstIgnoringPreferredAccount) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2, kEmail3, kEmail4});
  ASSERT_EQ(seeded.size(), 4u);

  identity_test_env_.SetPrimaryAccount(kEmail3, ConsentLevel::kSignin);
  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[3].GetGaiaId()});

  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              ElementsAre(HasGaiaId(seeded[2].GetGaiaId()),
                          HasGaiaId(seeded[0].GetGaiaId()),
                          HasGaiaId(seeded[1].GetGaiaId()),
                          HasGaiaId(seeded[3].GetGaiaId())));
}

#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
// Verifies that when refresh tokens and cookies are added in different orders
// without a primary account, cookie jar order determines display order.
TEST_F(AccountPreviewOrderedAccountsTest,
       OrdersCookieAccountsIndependentlyOfRefreshTokenOrder) {
  AccountInfo account1 = identity_test_env_.MakeAccountAvailable(kEmail1);
  AccountInfo account2 = identity_test_env_.MakeAccountAvailable(kEmail2);
  AccountInfo account3 = identity_test_env_.MakeAccountAvailable(kEmail3);
  AccountInfo account4 = identity_test_env_.MakeAccountAvailable(kEmail4);

  identity_test_env_.SetCookieAccounts(
      {{std::string(account4.GetEmail()), account4.GetGaiaId()},
       {std::string(account3.GetEmail()), account3.GetGaiaId()},
       {std::string(account2.GetEmail()), account2.GetGaiaId()},
       {std::string(account1.GetEmail()), account1.GetGaiaId()}});

  EXPECT_THAT(
      GetOrderedAccountsForDisplay(*identity_manager(), &preview_service_,
                                   /*local_state=*/nullptr),
      ElementsAre(
          HasGaiaId(account4.GetGaiaId()), HasGaiaId(account3.GetGaiaId()),
          HasGaiaId(account2.GetGaiaId()), HasGaiaId(account1.GetGaiaId())));
}

// Verifies that a signed-in primary account remains first even when absent from
// cookies, while non-primary accounts absent from cookies are excluded.
TEST_F(AccountPreviewOrderedAccountsTest,
       IncludesPrimaryAccountMissingFromCookiesAndExcludesNonCookieAccounts) {
  AccountInfo account1 = identity_test_env_.MakeAccountAvailable(kEmail1);
  AccountInfo account2 = identity_test_env_.MakeAccountAvailable(kEmail2);
  AccountInfo account3 = identity_test_env_.MakeAccountAvailable(kEmail3);
  AccountInfo account4 = identity_test_env_.MakeAccountAvailable(kEmail4);

  identity_test_env_.SetPrimaryAccount(kEmail1, ConsentLevel::kSignin);
  identity_test_env_.SetCookieAccounts(
      {{std::string(account4.GetEmail()), account4.GetGaiaId()},
       {std::string(account2.GetEmail()), account2.GetGaiaId()}});
  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = account3.GetGaiaId()});

  EXPECT_THAT(
      GetOrderedAccountsForDisplay(*identity_manager(), &preview_service_,
                                   /*local_state=*/nullptr),
      ElementsAre(HasGaiaId(account1.GetGaiaId()),
                  HasGaiaId(account4.GetGaiaId()),
                  HasGaiaId(account2.GetGaiaId())));
}
#endif  // !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Verifies that switching the primary account moves the new primary account to
// the front while preserving cookie order among remaining accounts.
TEST_F(AccountPreviewOrderedAccountsTest,
       SwitchingPrimaryAccountMovesNewPrimaryAccountFirst) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail4, kEmail3, kEmail2, kEmail1});
  ASSERT_EQ(seeded.size(), 4u);

  identity_test_env_.SetPrimaryAccount(kEmail3, ConsentLevel::kSignin);
  ASSERT_TRUE(
      identity_manager()
          ->GetPrimaryAccountMutator()
          ->RemovePrimaryAccountButKeepTokens(
              signin_metrics::ProfileSignout::kSignoutForAccountSwitching));
  identity_test_env_.SetPrimaryAccount(kEmail1, ConsentLevel::kSignin);

  EXPECT_THAT(
      GetOrderedAccountsForDisplay(*identity_manager(), &preview_service_,
                                   /*local_state=*/nullptr),
      ElementsAre(
          HasGaiaId(seeded[3].GetGaiaId()), HasGaiaId(seeded[0].GetGaiaId()),
          HasGaiaId(seeded[1].GetGaiaId()), HasGaiaId(seeded[2].GetGaiaId())));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// Verifies that the 2-argument `GetOrderedAccountsForDisplay()` returns an
// empty list when no accounts exist.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetOrderedAccountsForDisplayNoAccounts) {
  EXPECT_TRUE(GetOrderedAccountsForDisplay(identity_manager()).empty());
}

// Verifies that the 2-argument `GetOrderedAccountsForDisplay()` returns the
// primary account first when signed in.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetOrderedAccountsForDisplayPrimaryAccount) {
  AccountInfo primary_account = identity_test_env_.MakePrimaryAccountAvailable(
      kEmail1, ConsentLevel::kSignin);
  std::vector<AccountInfo> accounts =
      GetOrderedAccountsForDisplay(identity_manager());
  ASSERT_EQ(accounts.size(), 1u);
  EXPECT_EQ(accounts[0].GetAccountId(), primary_account.GetAccountId());
}

#if BUILDFLAG(IS_IOS)
// Verifies iOS device-order ranking and username-pattern filtering for the
// 2-argument `GetOrderedAccountsForDisplay()`.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetOrderedAccountsForDisplayDeviceOrderOnIOS) {
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("alpha@example.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("beta@example.com");

  std::vector<AccountInfo> accounts =
      GetOrderedAccountsForDisplay(identity_manager());
  ASSERT_EQ(accounts.size(), 2u);
  EXPECT_EQ(accounts[0].GetAccountId(), account1.GetAccountId());
  EXPECT_EQ(accounts[1].GetAccountId(), account2.GetAccountId());

  // Filter by pattern so only beta is allowed.
  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "beta@.*");
  std::vector<AccountInfo> filtered_accounts =
      GetOrderedAccountsForDisplay(identity_manager(), &local_state_);
  ASSERT_EQ(filtered_accounts.size(), 1u);
  EXPECT_EQ(filtered_accounts[0].GetAccountId(), account2.GetAccountId());
}
#endif

#if BUILDFLAG(IS_ANDROID)
// Verifies Android device-order ranking and username-pattern filtering for
// the 2-argument `GetOrderedAccountsForDisplay()`.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetOrderedAccountsForDisplayDeviceOrderOnAndroid) {
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("alpha@example.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("beta@example.com");

  std::vector<AccountInfo> accounts =
      GetOrderedAccountsForDisplay(identity_manager());
  ASSERT_EQ(accounts.size(), 2u);
  EXPECT_EQ(accounts[0].GetAccountId(), account1.GetAccountId());
  EXPECT_EQ(accounts[1].GetAccountId(), account2.GetAccountId());

  // Filter by pattern so only beta is allowed.
  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "beta@.*");
  std::vector<AccountInfo> filtered_accounts =
      GetOrderedAccountsForDisplay(identity_manager(), &local_state_);
  ASSERT_EQ(filtered_accounts.size(), 1u);
  EXPECT_EQ(filtered_accounts[0].GetAccountId(), account2.GetAccountId());
}
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Verifies Desktop cookie-jar ranking and username-pattern filtering for the
// 2-argument `GetOrderedAccountsForDisplay()`.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetOrderedAccountsForDisplayCookieOrderOnDesktop) {
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("alpha@example.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("beta@example.com");

  // Cookie jar specifies beta first, then alpha.
  identity_test_env_.SetCookieAccounts(
      {{std::string(account2.GetEmail()), account2.GetGaiaId()},
       {std::string(account1.GetEmail()), account1.GetGaiaId()}});

  std::vector<AccountInfo> accounts =
      GetOrderedAccountsForDisplay(identity_manager());
  ASSERT_EQ(accounts.size(), 2u);
  EXPECT_EQ(accounts[0].GetAccountId(), account2.GetAccountId());
  EXPECT_EQ(accounts[1].GetAccountId(), account1.GetAccountId());

  // Filter by pattern so only alpha is allowed.
  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "alpha@.*");
  std::vector<AccountInfo> filtered_accounts =
      GetOrderedAccountsForDisplay(identity_manager(), &local_state_);
  ASSERT_EQ(filtered_accounts.size(), 1u);
  EXPECT_EQ(filtered_accounts[0].GetAccountId(), account1.GetAccountId());
}
#endif

// Verifies that `GetSingleAccountForPromos()` returns an empty `AccountInfo`
// when no accounts exist.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetSingleAccountForPromosEmptyWhenNoAccounts) {
  EXPECT_TRUE(GetSingleAccountForPromos(identity_manager(), &preview_service_,
                                        &local_state_)
                  .IsEmpty());
}

// Verifies that with no preview preference set (or null preview service),
// `GetSingleAccountForPromos()` returns the default first account.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetSingleAccountForPromosNoPreferredAccountReturnsDefault) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  EXPECT_THAT(GetSingleAccountForPromos(identity_manager(), &preview_service_,
                                        &local_state_),
              HasGaiaId(seeded[0].GetGaiaId()));
  EXPECT_THAT(GetSingleAccountForPromos(
                  identity_manager(),
                  /*account_preview_data_service=*/nullptr, &local_state_),
              HasGaiaId(seeded[0].GetGaiaId()));
}

// Verifies that when `AccountPreviewDataService` has a preferred account while
// signed out, `GetSingleAccountForPromos()` returns it.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetSingleAccountForPromosPreferredAccountUsedWhenAvailable) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[1].GetGaiaId()});

  EXPECT_THAT(GetSingleAccountForPromos(identity_manager(), &preview_service_,
                                        &local_state_),
              HasGaiaId(seeded[1].GetGaiaId()));
  EXPECT_THAT(GetSingleAccountForPromos(
                  identity_manager(),
                  /*account_preview_data_service=*/nullptr, &local_state_),
              HasGaiaId(seeded[0].GetGaiaId()));
}

// Verifies that an unknown preferred Gaia ID falls back to the default first
// account.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetSingleAccountForPromosPreferredAccountInvalidFallsBackToDefault) {
  std::vector<AccountInfo> seeded = MakeAccountsAvailableInOrder({kEmail1});
  ASSERT_EQ(seeded.size(), 1u);

  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = GaiaId("unknown_gaia_id")});

  EXPECT_THAT(GetSingleAccountForPromos(identity_manager(), &preview_service_,
                                        &local_state_),
              HasGaiaId(seeded[0].GetGaiaId()));
}

// Verifies that `GetSingleAccountForPromos()` filters out an account disallowed
// by `prefs::kGoogleServicesUsernamePattern` in `local_state`.
TEST_F(AccountPreviewOrderedAccountsTest,
       GetSingleAccountForPromosFiltersDisallowedPreferredAccount) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "acc1@.*");
  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[1].GetGaiaId()});

  EXPECT_THAT(GetSingleAccountForPromos(identity_manager(), &preview_service_,
                                        &local_state_),
              HasGaiaId(seeded[0].GetGaiaId()));
}

#if BUILDFLAG(IS_ANDROID)
class AccountPreviewOrderedAccountsRestrictSigninToPatternDisabledTest
    : public AccountPreviewOrderedAccountsTest {
 public:
  AccountPreviewOrderedAccountsRestrictSigninToPatternDisabledTest()
      : AccountPreviewOrderedAccountsTest(
            /*enable_restrict_signin_to_pattern=*/false) {}
};

// Verifies that username-pattern filtering is skipped on Android when
// `switches::kSupportRestrictSigninToPatternPolicy` is disabled.
TEST_F(AccountPreviewOrderedAccountsRestrictSigninToPatternDisabledTest,
       SkipsUsernamePatternFilteringWhenFeatureDisabledOnAndroid) {
  std::vector<AccountInfo> seeded =
      MakeAccountsAvailableInOrder({kEmail1, kEmail2});
  ASSERT_EQ(seeded.size(), 2u);

  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "acc1@.*");
  preview_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = seeded[1].GetGaiaId()});

  EXPECT_THAT(GetOrderedAccountsForDisplay(identity_manager(), &local_state_),
              ElementsAre(HasGaiaId(seeded[0].GetGaiaId()),
                          HasGaiaId(seeded[1].GetGaiaId())));
  EXPECT_THAT(GetOrderedAccountsForDisplay(*identity_manager(),
                                           &preview_service_, &local_state_),
              ElementsAre(HasGaiaId(seeded[1].GetGaiaId()),
                          HasGaiaId(seeded[0].GetGaiaId())));
  EXPECT_THAT(GetSingleAccountForPromos(identity_manager(), &preview_service_,
                                        &local_state_),
              HasGaiaId(seeded[1].GetGaiaId()));

  identity_test_env_.SetPrimaryAccount(kEmail2, ConsentLevel::kSignin);
  EXPECT_THAT(GetOrderedAccountsForDisplay(identity_manager(), &local_state_),
              ElementsAre(HasGaiaId(seeded[1].GetGaiaId()),
                          HasGaiaId(seeded[0].GetGaiaId())));
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace signin
