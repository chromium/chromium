// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/content_area_user_provider.h"

#include <optional>
#include <vector>

#include "base/test/task_environment.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_connectors {
namespace {

constexpr char kFirstEmail[] = "first@example.com";
constexpr char kSecondEmail[] = "second@example.com";

class ContentAreaUserProviderTest : public testing::Test {
 public:
  void SignInOnTheWeb(
      const std::vector<signin::CookieParamsForTest>& accounts) {
    identity_test_env_.SetCookieAccounts(accounts);
  }

  signin::IdentityManager* identity_manager() {
    return identity_test_env_.identity_manager();
  }

 private:
  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
};

// The only account signed in on the web is the answer whatever the URL says.
TEST_F(ContentAreaUserProviderTest, GetActiveContentAreaAccount_SingleAccount) {
  SignInOnTheWeb({{kFirstEmail, GaiaId("1")}});

  std::optional<UrlHeuristicAccount> account = GetActiveContentAreaAccount(
      identity_manager(), GURL("https://mail.google.com/mail/u/1/"));
  ASSERT_TRUE(account);
  EXPECT_EQ(kFirstEmail, account->email);
  EXPECT_EQ(ContentAreaAccountUrlHeuristicStep::kSingleAccount, account->step);
}

TEST_F(ContentAreaUserProviderTest, GetActiveContentAreaAccount_UrlIndex) {
  SignInOnTheWeb({{kFirstEmail, GaiaId("1")}, {kSecondEmail, GaiaId("2")}});

  std::optional<UrlHeuristicAccount> account = GetActiveContentAreaAccount(
      identity_manager(), GURL("https://mail.google.com/mail/u/1/"));
  ASSERT_TRUE(account);
  EXPECT_EQ(kSecondEmail, account->email);
  EXPECT_EQ(ContentAreaAccountUrlHeuristicStep::kUrlIndex, account->step);
}

TEST_F(ContentAreaUserProviderTest, GetActiveContentAreaAccount_NotFound) {
  SignInOnTheWeb({{kFirstEmail, GaiaId("1")}, {kSecondEmail, GaiaId("2")}});

  // No account index in the URL.
  EXPECT_FALSE(GetActiveContentAreaAccount(
      identity_manager(), GURL("https://docs.google.com/document/d/1")));
  // An index past the last account.
  EXPECT_FALSE(GetActiveContentAreaAccount(
      identity_manager(), GURL("https://mail.google.com/mail/u/5/")));
  // Not a Google site.
  EXPECT_FALSE(GetActiveContentAreaAccount(identity_manager(),
                                           GURL("https://example.com/u/1/")));
  // No identity manager, as in an incognito profile.
  EXPECT_FALSE(GetActiveContentAreaAccount(
      nullptr, GURL("https://mail.google.com/mail/u/1/")));
}

}  // namespace
}  // namespace enterprise_connectors
