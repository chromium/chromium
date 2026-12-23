// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_tasks/public/account_utils.h"

#include <string>
#include <vector>

#include "base/test/task_environment.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace contextual_tasks {

class AccountUtilsTest : public testing::Test {
 public:
  AccountUtilsTest() = default;
  ~AccountUtilsTest() override = default;

 protected:
  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_environment_;
};

TEST_F(AccountUtilsTest, GetPrimaryAccountInfoFromProfile_NoPrimaryAccount) {
  CoreAccountInfo account_info = GetPrimaryAccountInfoFromProfile(
      identity_test_environment_.identity_manager());
  EXPECT_TRUE(account_info.IsEmpty());
}

TEST_F(AccountUtilsTest,
       GetPrimaryAccountInfoFromProfile_ReturnsPrimaryAccount) {
  AccountInfo expected_primary_account =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  CoreAccountInfo primary_account = GetPrimaryAccountInfoFromProfile(
      identity_test_environment_.identity_manager());
  EXPECT_EQ(primary_account.account_id,
            expected_primary_account.GetAccountId());
  EXPECT_EQ(primary_account.gaia, expected_primary_account.GetGaiaId());
  EXPECT_EQ(primary_account.email, expected_primary_account.GetEmail());
}

TEST_F(AccountUtilsTest, GetAccountFromCookieJar_NoAccounts) {
  std::optional<gaia::ListedAccount> account =
      GetAccountFromCookieJar(identity_test_environment_.identity_manager(),
                              GURL("https://google.com"));
  EXPECT_FALSE(account.has_value());
}

TEST_F(AccountUtilsTest, GetAccountFromCookieJar_NoIndex_ReturnsFirstAccount) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo secondary_account_info =
      identity_test_environment_.MakeAccountAvailable("secondary@example.com");
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {std::string(secondary_account_info.GetEmail()),
        secondary_account_info.GetGaiaId()}});

  std::optional<gaia::ListedAccount> account =
      GetAccountFromCookieJar(identity_test_environment_.identity_manager(),
                              GURL("https://google.com"));
  ASSERT_TRUE(account.has_value());
  EXPECT_EQ(account->gaia_id, primary_account_info.GetGaiaId());
}

TEST_F(AccountUtilsTest,
       GetAccountFromCookieJar_WithIndex_ReturnsCorrectAccount) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo secondary_account_info =
      identity_test_environment_.MakeAccountAvailable("secondary@example.com");
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {std::string(secondary_account_info.GetEmail()),
        secondary_account_info.GetGaiaId()}});

  std::optional<gaia::ListedAccount> account =
      GetAccountFromCookieJar(identity_test_environment_.identity_manager(),
                              GURL("https://google.com?authuser=1"));
  ASSERT_TRUE(account.has_value());
  EXPECT_EQ(account->gaia_id, secondary_account_info.GetGaiaId());
}

TEST_F(AccountUtilsTest, GetAccountFromCookieJar_OutOfBoundsIndex) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo secondary_account_info =
      identity_test_environment_.MakeAccountAvailable("secondary@example.com");
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {std::string(secondary_account_info.GetEmail()),
        secondary_account_info.GetGaiaId()}});

  std::optional<gaia::ListedAccount> account =
      GetAccountFromCookieJar(identity_test_environment_.identity_manager(),
                              GURL("https://google.com?authuser=2"));
  EXPECT_FALSE(account.has_value());
}

TEST_F(AccountUtilsTest, IsUrlForPrimaryAccount_NoPrimaryAccount) {
  // No primary account available.
  EXPECT_FALSE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com")));
}

TEST_F(AccountUtilsTest, IsUrlForPrimaryAccount_SingleAccount_Matches) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()}});

  EXPECT_TRUE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com")));
}

TEST_F(AccountUtilsTest,
       IsUrlForPrimaryAccount_MultipleAccounts_NoIndex_Ambiguous) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo secondary_account_info =
      identity_test_environment_.MakeAccountAvailable("secondary@example.com");
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {std::string(secondary_account_info.GetEmail()),
        secondary_account_info.GetGaiaId()}});

  // No authuser or /u/ index, so it should be considered for the primary
  // account.
  EXPECT_TRUE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com")));
}

TEST_F(AccountUtilsTest,
       IsUrlForPrimaryAccount_MultipleAccounts_Index0_MatchesPrimary) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  EXPECT_TRUE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com?authuser=0")));
}

TEST_F(AccountUtilsTest,
       IsUrlForPrimaryAccount_MultipleAccounts_Index1_DoesNotMatchPrimary) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  EXPECT_FALSE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com?authuser=1")));
}

TEST_F(AccountUtilsTest,
       IsUrlForPrimaryAccount_MultipleAccounts_OutOfBoundsIndex) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  EXPECT_FALSE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com?authuser=2")));
}

TEST_F(AccountUtilsTest,
       IsUrlForPrimaryAccount_MultipleAccounts_PathIndex0_MatchesPrimary) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  EXPECT_TRUE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com/u/0/test")));
}

TEST_F(AccountUtilsTest,
       IsUrlForPrimaryAccount_MultipleAccounts_PathIndex1_DoesNotMatchPrimary) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  EXPECT_FALSE(
      IsUrlForPrimaryAccount(identity_test_environment_.identity_manager(),
                             GURL("https://google.com/u/1/test")));
}

TEST_F(AccountUtilsTest, IsUserSignedInToWeb_BrowserAndWebAccounts) {
  AccountInfo primary_account_info =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account_info.GetEmail()),
        primary_account_info.GetGaiaId()}});

  EXPECT_TRUE(IsUserSignedInToWeb(identity_test_environment_.identity_manager(),
                                  GURL("https://google.com/u/0/test")));
}

TEST_F(AccountUtilsTest, IsUserSignedInToWeb_WebOnly) {
  identity_test_environment_.SetCookieAccounts(
      {{"primary@example.com",
        signin::GetTestGaiaIdForEmail("primary@example.com")}});

  EXPECT_TRUE(IsUserSignedInToWeb(identity_test_environment_.identity_manager(),
                                  GURL("https://google.com/u/0/test")));
}

TEST_F(AccountUtilsTest, IsUserSignedInToWeb_NoAccounts) {
  EXPECT_FALSE(
      IsUserSignedInToWeb(identity_test_environment_.identity_manager(),
                          GURL("https://google.com/u/0/test")));
}

TEST_F(AccountUtilsTest, CookieJarContainsPrimaryAccount_NoPrimaryAccount) {
  // No primary account, empty cookie jar.
  EXPECT_FALSE(CookieJarContainsPrimaryAccount(
      identity_test_environment_.identity_manager()));

  // No primary account, non-empty cookie jar.
  identity_test_environment_.SetCookieAccounts(
      {{"test@example.com", GaiaId("test_gaia")}});
  EXPECT_FALSE(CookieJarContainsPrimaryAccount(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest, CookieJarContainsPrimaryAccount_EmptyCookieJar) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts({});

  EXPECT_FALSE(CookieJarContainsPrimaryAccount(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest,
       CookieJarContainsPrimaryAccount_OtherAccountInCookieJar) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{"other@example.com", GaiaId("other_gaia")}});

  EXPECT_FALSE(CookieJarContainsPrimaryAccount(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest,
       CookieJarContainsPrimaryAccount_MatchesPrimaryAccount) {
  AccountInfo primary_account =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account.GetEmail()), primary_account.GetGaiaId()}});

  EXPECT_TRUE(CookieJarContainsPrimaryAccount(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest,
       CookieJarContainsPrimaryAccount_MatchesPrimaryAccountInMixedJar) {
  AccountInfo primary_account =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{"other@example.com", GaiaId("other_gaia")},
       {std::string(primary_account.GetEmail()), primary_account.GetGaiaId()}});

  EXPECT_TRUE(CookieJarContainsPrimaryAccount(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest, CookieJarContainsPrimaryAccount_NullIdentityManager) {
  EXPECT_FALSE(CookieJarContainsPrimaryAccount(nullptr));
}

TEST_F(AccountUtilsTest,
       IsSignedInToBrowserWithValidCredentials_NullIdentityManager) {
  EXPECT_FALSE(IsSignedInToBrowserWithValidCredentials(nullptr));
}

TEST_F(AccountUtilsTest,
       IsSignedInToBrowserWithValidCredentials_NoPrimaryAccount) {
  EXPECT_FALSE(IsSignedInToBrowserWithValidCredentials(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest,
       IsSignedInToBrowserWithValidCredentials_ValidPrimaryAccount) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  EXPECT_TRUE(IsSignedInToBrowserWithValidCredentials(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest,
       IsSignedInToBrowserWithValidCredentials_PersistentAuthError) {
  AccountInfo account = identity_test_environment_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_FALSE(IsSignedInToBrowserWithValidCredentials(
      identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest, IsSignedInToBrowserAndWeb_NullIdentityManager) {
  EXPECT_FALSE(IsSignedInToBrowserAndWeb(nullptr));
}

TEST_F(AccountUtilsTest, IsSignedInToBrowserAndWeb_NotSignedInToBrowser) {
  // Web-only sign-in: the account is in the cookie jar but is not the primary
  // account of the browser.
  AccountInfo account =
      identity_test_environment_.MakeAccountAvailable("user@example.com");
  identity_test_environment_.SetCookieAccounts(
      {{std::string(account.GetEmail()), account.GetGaiaId()}});
  EXPECT_FALSE(
      IsSignedInToBrowserAndWeb(identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest, IsSignedInToBrowserAndWeb_NotInCookieJar) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{"other@example.com", GaiaId("other_gaia")}});
  EXPECT_FALSE(
      IsSignedInToBrowserAndWeb(identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest, IsSignedInToBrowserAndWeb_SignedInToBrowserAndWeb) {
  AccountInfo primary_account =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{"other@example.com", GaiaId("other_gaia")},
       {std::string(primary_account.GetEmail()), primary_account.GetGaiaId()}});
  EXPECT_TRUE(
      IsSignedInToBrowserAndWeb(identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest, IsSignedInToBrowserAndWeb_SignedOutOnWeb) {
  // After a web sign-out, Gaia keeps the account in the cookie jar but marks
  // it as signed out.
  AccountInfo primary_account =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account.GetEmail()), primary_account.GetGaiaId(),
        /*signed_out=*/true}});
  EXPECT_FALSE(
      IsSignedInToBrowserAndWeb(identity_test_environment_.identity_manager()));
}

TEST_F(AccountUtilsTest, IsSignedInToBrowserAndWeb_PersistentAuthError) {
  AccountInfo primary_account =
      identity_test_environment_.MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.SetCookieAccounts(
      {{std::string(primary_account.GetEmail()), primary_account.GetGaiaId()}});
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_FALSE(
      IsSignedInToBrowserAndWeb(identity_test_environment_.identity_manager()));
}

}  // namespace contextual_tasks
