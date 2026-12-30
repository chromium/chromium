// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_proxy_tab_helper_platform_delegate_android.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/test_future.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_net {
namespace {

using testing::_;

constexpr char kTestUrl[] = "https://destination.example.com/login";

class MockBridge
    : public EnterpriseProxyTabHelperPlatformDelegateAndroid::Bridge {
 public:
  MockBridge() = default;
  ~MockBridge() override = default;

  // EnterpriseProxyTabHelperPlatformDelegateAndroid::Bridge:
  MOCK_METHOD(void,
              StartSignInFlow,
              (TabAndroid * tab,
               std::optional<CoreAccountId> selected_account_id,
               base::OnceCallback<void(bool)> callback),
              (override));

  MOCK_METHOD(void,
              StartUpdateCredentialsFlow,
              (TabAndroid * tab,
               const CoreAccountId& account_id,
               base::OnceCallback<void(bool)> callback),
              (override));
};

}  // namespace

class EnterpriseProxyTabHelperPlatformDelegateAndroidTest
    : public ChromeRenderViewHostTestHarness {
 public:
  EnterpriseProxyTabHelperPlatformDelegateAndroidTest() = default;
  ~EnterpriseProxyTabHelperPlatformDelegateAndroidTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    identity_test_env_profile_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    auto mock_bridge = std::make_unique<testing::StrictMock<MockBridge>>();
    mock_bridge_ = mock_bridge.get();
    platform_delegate_ =
        std::make_unique<EnterpriseProxyTabHelperPlatformDelegateAndroid>(
            std::move(mock_bridge));
  }

  void TearDown() override {
    mock_bridge_ = nullptr;
    platform_delegate_.reset();
    identity_test_env_profile_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactories();
  }

  // Creates a `WebContents` navigated to `url` and attached to a `TabAndroid`.
  std::pair<std::unique_ptr<TabAndroid>, content::WebContents*>
  CreateTabNavigatedTo(const GURL& url) {
    std::unique_ptr<content::WebContents> test_contents =
        CreateTestWebContents();
    content::WebContents* raw_contents = test_contents.get();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(raw_contents,
                                                               url);
    std::unique_ptr<TabAndroid> tab =
        TabAndroid::CreateForTesting(profile(), 1, std::move(test_contents));
    EXPECT_EQ(TabAndroid::FromWebContents(raw_contents), tab.get());
    return {std::move(tab), raw_contents};
  }

  MockBridge* bridge() { return mock_bridge_; }

  EnterpriseProxyTabHelperPlatformDelegateAndroid* platform_delegate() {
    return platform_delegate_.get();
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_profile_adaptor_->identity_test_env();
  }

 private:
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_profile_adaptor_;
  std::unique_ptr<EnterpriseProxyTabHelperPlatformDelegateAndroid>
      platform_delegate_;
  raw_ptr<MockBridge> mock_bridge_ = nullptr;
};

// Verifies that when no Google accounts exist on the device,
// `StartSignInFlow()` passes `std::nullopt` and forwards the completion
// callback to `Bridge`.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       StartSignInFlow_NoDeviceAccounts_PassesNulloptAndForwardsCallback) {
  auto [tab, raw_contents] = CreateTabNavigatedTo(GURL(kTestUrl));

  EXPECT_CALL(*bridge(),
              StartSignInFlow(tab.get(), testing::Eq(std::nullopt), _))
      .WillOnce(
          [](TabAndroid*, std::optional<CoreAccountId>,
             base::OnceCallback<void(bool)> cb) { std::move(cb).Run(true); });

  base::test::TestFuture<bool> result;
  platform_delegate()->StartSignInFlow(profile(), raw_contents,
                                       result.GetCallback());
  EXPECT_TRUE(result.Get());
}

// Verifies that an account confirmed as managed (`IsManaged() == kTrue`) takes
// priority over an earlier enterprise-domain candidate with unknown status.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       StartSignInFlow_MultipleAccounts_PreselectsConfirmedManagedAccount) {
  auto [tab, raw_contents] = CreateTabNavigatedTo(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable("unknown@othercorp.example.com");
  AccountInfo managed_account =
      identity_test_env()->MakeAccountAvailable("managed@corp.example.com");
  managed_account = AccountInfo::Builder(managed_account)
                        .SetHostedDomain("corp.example.com")
                        .Build();
  identity_test_env()->UpdateAccountInfoForAccount(managed_account);
  ASSERT_EQ(managed_account.IsManaged(), signin::Tribool::kTrue);

  EXPECT_CALL(
      *bridge(),
      StartSignInFlow(
          tab.get(),
          testing::Eq(std::make_optional(managed_account.GetAccountId())), _));

  base::test::TestFuture<bool> result;
  platform_delegate()->StartSignInFlow(profile(), raw_contents,
                                       result.GetCallback());
}

// Verifies that on multi-account BYOD devices, `StartSignInFlow()` pre-selects
// an enterprise candidate email over a preceding consumer `@gmail.com` account
// and skips a custom-domain account known to be unmanaged.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       StartSignInFlow_MultipleAccounts_PreselectsEnterpriseOverConsumer) {
  auto [tab, raw_contents] = CreateTabNavigatedTo(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable("personal@gmail.com");
  AccountInfo unmanaged_custom =
      identity_test_env()->MakeAccountAvailable("hobby@personal.example.org");
  unmanaged_custom =
      AccountInfo::Builder(unmanaged_custom).SetHostedDomain("").Build();
  identity_test_env()->UpdateAccountInfoForAccount(unmanaged_custom);
  ASSERT_EQ(unmanaged_custom.IsManaged(), signin::Tribool::kFalse);
  AccountInfo enterprise_account =
      identity_test_env()->MakeAccountAvailable("alice@corp.example.com");

  EXPECT_CALL(
      *bridge(),
      StartSignInFlow(
          tab.get(),
          testing::Eq(std::make_optional(enterprise_account.GetAccountId())),
          _));

  base::test::TestFuture<bool> result;
  platform_delegate()->StartSignInFlow(profile(), raw_contents,
                                       result.GetCallback());
}

// Verifies that when only consumer accounts exist, `StartSignInFlow()` passes
// `std::nullopt` so the bottom sheet picks its own default account rather than
// relying on `IdentityManager::GetAccountsWithRefreshTokens()`'s unspecified
// order.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       StartSignInFlow_OnlyConsumerAccounts_PassesNulloptForDefaultAccount) {
  auto [tab, raw_contents] = CreateTabNavigatedTo(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable("personal1@gmail.com");
  identity_test_env()->MakeAccountAvailable("personal2@gmail.com");

  EXPECT_CALL(*bridge(),
              StartSignInFlow(tab.get(), testing::Eq(std::nullopt), _));

  base::test::TestFuture<bool> result;
  platform_delegate()->StartSignInFlow(profile(), raw_contents,
                                       result.GetCallback());
}

// Verifies that `StartSignInFlow()` invokes the callback with `false` when
// `profile`, `web_contents`, or the attached `TabAndroid` is missing.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       StartSignInFlow_MissingProfileOrTabAndroid_InvokesCallbackWithFalse) {
  {
    base::test::TestFuture<bool> result;
    platform_delegate()->StartSignInFlow(profile(), web_contents(),
                                         result.GetCallback());
    EXPECT_FALSE(result.Get());
  }
  {
    auto [tab, raw_contents] = CreateTabNavigatedTo(GURL(kTestUrl));
    base::test::TestFuture<bool> result;
    platform_delegate()->StartSignInFlow(/*profile=*/nullptr, raw_contents,
                                         result.GetCallback());
    EXPECT_FALSE(result.Get());
  }
  {
    base::test::TestFuture<bool> result;
    platform_delegate()->StartSignInFlow(profile(), /*web_contents=*/nullptr,
                                         result.GetCallback());
    EXPECT_FALSE(result.Get());
  }
}

// Verifies that `StartReauthFlow()` resolves `TabAndroid` and forwards
// `account_id` and the completion callback to `Bridge`.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       StartReauthFlow_ForwardsTabAccountAndCallback) {
  auto [tab, raw_contents] = CreateTabNavigatedTo(GURL(kTestUrl));
  const CoreAccountId account_id =
      CoreAccountId::FromGaiaId(GaiaId("test_gaia_id"));

  EXPECT_CALL(*bridge(), StartUpdateCredentialsFlow(tab.get(), account_id, _))
      .WillOnce(
          [](TabAndroid*, const CoreAccountId&,
             base::OnceCallback<void(bool)> cb) { std::move(cb).Run(true); });

  base::test::TestFuture<bool> result;
  platform_delegate()->StartReauthFlow(profile(), raw_contents, account_id,
                                       result.GetCallback());
  EXPECT_TRUE(result.Get());
}

// Verifies that `StartReauthFlow()` invokes the callback with `false` when
// `profile`, `web_contents`, or the attached `TabAndroid` is missing.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       StartReauthFlow_MissingProfileOrTabAndroid_InvokesCallbackWithFalse) {
  const CoreAccountId account_id =
      CoreAccountId::FromGaiaId(GaiaId("test_gaia_id"));
  {
    base::test::TestFuture<bool> result;
    platform_delegate()->StartReauthFlow(profile(), web_contents(), account_id,
                                         result.GetCallback());
    EXPECT_FALSE(result.Get());
  }
  {
    auto [tab, raw_contents] = CreateTabNavigatedTo(GURL(kTestUrl));
    base::test::TestFuture<bool> result;
    platform_delegate()->StartReauthFlow(/*profile=*/nullptr, raw_contents,
                                         account_id, result.GetCallback());
    EXPECT_FALSE(result.Get());
  }
  {
    base::test::TestFuture<bool> result;
    platform_delegate()->StartReauthFlow(profile(), /*web_contents=*/nullptr,
                                         account_id, result.GetCallback());
    EXPECT_FALSE(result.Get());
  }
}

// Verifies that `PlatformDelegate::ShouldWaitForFlowCompletion()` defaults to
// `false` for sign-in and `true` for re-auth on Android.
TEST_F(EnterpriseProxyTabHelperPlatformDelegateAndroidTest,
       ShouldWaitForFlowCompletion_DefaultsToFalseForSignInTrueForReauth) {
  EXPECT_FALSE(
      platform_delegate()->ShouldWaitForFlowCompletion(/*is_reauth=*/false));
  EXPECT_TRUE(
      platform_delegate()->ShouldWaitForFlowCompletion(/*is_reauth=*/true));
}

}  // namespace enterprise_net
