// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_proxy_tab_helper_delegate.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/core_account_id.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_net {
namespace {

using testing::_;

constexpr char kTestUrl[] = "https://destination.example.com/login";
constexpr char kOtherUrl[] = "https://other.example.com/";
constexpr char kUserEmail[] = "user@corp.example.com";

class MockPlatformDelegate
    : public EnterpriseProxyTabHelperDelegate::PlatformDelegate {
 public:
  MockPlatformDelegate() = default;
  ~MockPlatformDelegate() override = default;

  MOCK_METHOD(void,
              StartSignInFlow,
              (Profile * profile,
               content::WebContents* web_contents,
               base::OnceCallback<void(bool)> callback),
              (override));

  MOCK_METHOD(void,
              StartReauthFlow,
              (Profile * profile,
               content::WebContents* web_contents,
               const CoreAccountId& account_id,
               base::OnceCallback<void(bool)> callback),
              (override));

  bool ShouldWaitForFlowCompletion(bool is_reauth) const override {
    if (wait_for_flow_completion_override_.has_value()) {
      return *wait_for_flow_completion_override_;
    }
    return PlatformDelegate::ShouldWaitForFlowCompletion(is_reauth);
  }

  void set_wait_for_flow_completion_override(bool wait) {
    wait_for_flow_completion_override_ = wait;
  }

 private:
  std::optional<bool> wait_for_flow_completion_override_;
};

}  // namespace

class EnterpriseProxyTabHelperDelegateTest
    : public ChromeRenderViewHostTestHarness {
 public:
  EnterpriseProxyTabHelperDelegateTest() = default;
  ~EnterpriseProxyTabHelperDelegateTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    identity_test_env_profile_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    auto platform_delegate =
        std::make_unique<testing::StrictMock<MockPlatformDelegate>>();
    mock_platform_delegate_ = platform_delegate.get();
    delegate_ = std::make_unique<EnterpriseProxyTabHelperDelegate>(
        std::move(platform_delegate));
  }

  void TearDown() override {
    mock_platform_delegate_ = nullptr;
    delegate_.reset();
    identity_test_env_profile_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactories();
  }

  MockPlatformDelegate* platform_delegate() { return mock_platform_delegate_; }

  EnterpriseProxyTabHelperDelegate* delegate() { return delegate_.get(); }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_profile_adaptor_->identity_test_env();
  }

  base::OnceCallback<void(bool)> ExpectAndStartSignIn(
      content::WebContents* contents) {
    base::OnceCallback<void(bool)> captured;
    Profile* contents_profile =
        Profile::FromBrowserContext(contents->GetBrowserContext());
    EXPECT_CALL(*platform_delegate(),
                StartSignInFlow(contents_profile, contents, _))
        .WillOnce([&captured](Profile*, content::WebContents*,
                              base::OnceCallback<void(bool)> cb) {
          captured = std::move(cb);
        });
    delegate()->SignIn(contents);
    testing::Mock::VerifyAndClearExpectations(platform_delegate());
    return captured;
  }

  base::OnceCallback<void(bool)> ExpectAndStartReauth(
      const CoreAccountId& account_id) {
    base::OnceCallback<void(bool)> captured;
    EXPECT_CALL(*platform_delegate(),
                StartReauthFlow(profile(), web_contents(), account_id, _))
        .WillOnce([&captured](Profile*, content::WebContents*,
                              const CoreAccountId&,
                              base::OnceCallback<void(bool)> cb) {
          captured = std::move(cb);
        });
    delegate()->SignIn(web_contents());
    testing::Mock::VerifyAndClearExpectations(platform_delegate());
    return captured;
  }

  void ExpectPendingReloadTo(const GURL& expected_url) {
    content::NavigationEntry* pending_entry =
        web_contents()->GetController().GetPendingEntry();
    ASSERT_NE(pending_entry, nullptr);
    EXPECT_EQ(pending_entry->GetURL(), expected_url);
  }

 private:
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_profile_adaptor_;
  std::unique_ptr<EnterpriseProxyTabHelperDelegate> delegate_;
  raw_ptr<MockPlatformDelegate> mock_platform_delegate_ = nullptr;
};

// Verifies that passing a null WebContents safely no-ops. This can happen if
// the tab or its WebContents was destroyed or closed concurrently while the
// error page's "Continue" (sign-in) action was being dispatched.
TEST_F(EnterpriseProxyTabHelperDelegateTest, NullWebContentsDoesNotCrash) {
  delegate()->SignIn(nullptr);
}

// Verifies that a null PlatformDelegate (e.g. on platforms where sign-in UI is
// not yet wired up) safely no-ops without crashing.
TEST_F(EnterpriseProxyTabHelperDelegateTest, NullPlatformDelegateDoesNotCrash) {
  NavigateAndCommit(GURL(kTestUrl));

  EnterpriseProxyTabHelperDelegate delegate_without_platform(
      /*platform_delegate=*/nullptr);
  delegate_without_platform.SignIn(web_contents());
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that when the primary account is already signed in with a valid
// refresh token, `SignIn()` reloads the `WebContents` directly without
// invoking `PlatformDelegate`.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignInWithPrimaryAccount_ValidRefreshToken_ReloadsWebContents) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);
  ASSERT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  identity_test_env()->MakePrimaryAccountAvailable(
      kUserEmail, signin::ConsentLevel::kSignin);

  delegate()->SignIn(web_contents());
  ExpectPendingReloadTo(test_url);
}

// Verifies that when signed out, `SignIn()` delegates to `StartSignInFlow()`,
// ignores secondary-only account additions, reloads once a primary account with
// a valid refresh token is signed in, and treats a late completion callback as
// a safe no-op.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignInWithoutPrimaryAccount_ReloadsWhenPrimaryAccountSignedIn) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  // Adding a secondary account must not prematurely reload the page.
  identity_test_env()->MakeAccountAvailable(kUserEmail);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  // Signing in the primary account triggers an in-place reload.
  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  ExpectPendingReloadTo(test_url);

  // Late flow-completion callback after the reload already ran is a safe no-op.
  std::move(signin_callback).Run(true);
}

// Verifies that when `ShouldWaitForFlowCompletion(false)` is overridden to
// `true`, sign-in waits for the completion callback even after a primary
// account token becomes available.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_WaitForFlowCompletionOverride_WaitsForCallback) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);
  platform_delegate()->set_wait_for_flow_completion_override(true);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());

  identity_test_env()->MakePrimaryAccountAvailable(
      kUserEmail, signin::ConsentLevel::kSignin);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  std::move(signin_callback).Run(true);
  ExpectPendingReloadTo(test_url);
}

// Verifies that if `StartSignInFlow()` synchronously declines
// (`callback(false)`), the pending reload observer is cleared so a subsequent
// unrelated sign-in does not reload the tab.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_LaunchRejectedSynchronously_ClearsPendingReload) {
  NavigateAndCommit(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  EXPECT_CALL(*platform_delegate(),
              StartSignInFlow(profile(), web_contents(), _))
      .WillOnce(
          [](Profile*, content::WebContents*,
             base::OnceCallback<void(bool)> cb) { std::move(cb).Run(false); });

  delegate()->SignIn(web_contents());

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that if the user dismisses sign-in (`callback(false)`
// asynchronously), the pending reload observer is cleared so a later unrelated
// sign-in does not reload the tab.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_DismissedAsynchronously_ClearsPendingReload) {
  NavigateAndCommit(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());
  std::move(signin_callback).Run(false);

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that a double-tap while a sign-in flow is already in progress is
// ignored without re-invoking `PlatformDelegate` or clearing the pending
// reload.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_DoubleTapWhileFlowInProgress_IgnoredWithoutClearingReload) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());
  delegate()->SignIn(web_contents());

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  ExpectPendingReloadTo(test_url);
}

// Verifies that if sign-in finishes with a primary account whose refresh token
// is in persistent error state (so no reload ran), a subsequent `SignIn()` call
// starts re-auth instead of being blocked by the completed sign-in flow.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_CompletedWithInvalidToken_AllowsSubsequentReauthFlow) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);
  AccountInfo account = identity_test_env()->MakeAccountAvailable(kUserEmail);
  identity_test_env()->SetInvalidRefreshTokenForAccount(account.GetAccountId());

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());
  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  std::move(signin_callback).Run(true);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  base::OnceCallback<void(bool)> reauth_callback =
      ExpectAndStartReauth(account.GetAccountId());
  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  std::move(reauth_callback).Run(true);
  ExpectPendingReloadTo(test_url);
}

// Verifies that navigating the tab away before sign-in completes cancels the
// pending reload so the newly navigated page is not unexpectedly reloaded.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_NavigationBeforeSigninCompletes_CancelsPendingReload) {
  NavigateAndCommit(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());

  NavigateAndCommit(GURL(kOtherUrl));
  ASSERT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that same-URL error page retries (e.g. `NetErrorAutoReloader` firing
// while the sign-in UI keeps the tab visible) do not cancel the pending reload,
// whether suppressed before commit or re-committing an error page.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_SameUrlErrorRetryDuringFlow_PreservesPendingReload) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());

  // 1. Auto-reload aborted before commit (e.g. `IgnoreDuplicateErrorThrottle`).
  auto suppressed_reload = content::NavigationSimulator::CreateBrowserInitiated(
      test_url, web_contents());
  suppressed_reload->SetReloadType(content::ReloadType::NORMAL);
  suppressed_reload->Start();
  suppressed_reload->Fail(net::ERR_ABORTED);

  // 2. Auto-reload re-committing the same error page URL.
  auto error_reload = content::NavigationSimulator::CreateBrowserInitiated(
      test_url, web_contents());
  error_reload->SetReloadType(content::ReloadType::NORMAL);
  error_reload->Fail(net::ERR_TUNNEL_CONNECTION_FAILED);
  error_reload->CommitErrorPage();
  ASSERT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  ExpectPendingReloadTo(test_url);
  std::move(signin_callback).Run(true);
}

// Verifies that committing an error page for a different URL cancels the
// pending reload.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_DifferentUrlErrorNavigation_CancelsPendingReload) {
  NavigateAndCommit(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());

  auto other_error_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kOtherUrl), web_contents());
  other_error_nav->Fail(net::ERR_TUNNEL_CONNECTION_FAILED);
  other_error_nav->CommitErrorPage();
  ASSERT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that when a pending browser-initiated navigation to another URL is
// already in flight as `SignIn()` starts, the observer tracks the last
// committed URL rather than `GetVisibleURL()`.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_PendingNavigationWhenFlowStarts_TracksCommittedUrl) {
  const GURL test_url(kTestUrl);
  const GURL other_url(kOtherUrl);
  NavigateAndCommit(test_url);
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  auto pending_nav = content::NavigationSimulator::CreateBrowserInitiated(
      other_url, web_contents());
  pending_nav->Start();
  ASSERT_EQ(web_contents()->GetVisibleURL(), other_url);
  ASSERT_EQ(web_contents()->GetController().GetLastCommittedEntry()->GetURL(),
            test_url);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());

  pending_nav->Fail(net::ERR_ABORTED);
  auto error_reload = content::NavigationSimulator::CreateBrowserInitiated(
      test_url, web_contents());
  error_reload->SetReloadType(content::ReloadType::NORMAL);
  error_reload->Fail(net::ERR_TUNNEL_CONNECTION_FAILED);
  error_reload->CommitErrorPage();
  ASSERT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  ExpectPendingReloadTo(test_url);
  std::move(signin_callback).Run(true);
}

// Verifies that starting an uncommitted primary main-frame navigation to a
// different URL cancels the pending reload immediately so a subsequent
// token-ready event does not clobber the in-flight navigation.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_UncommittedCrossUrlNavigationStarted_CancelsPendingReload) {
  const GURL other_url(kOtherUrl);
  NavigateAndCommit(GURL(kTestUrl));
  identity_test_env()->MakeAccountAvailable(kUserEmail);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(web_contents());

  auto in_flight_nav = content::NavigationSimulator::CreateBrowserInitiated(
      other_url, web_contents());
  in_flight_nav->Start();
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  ASSERT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            other_url);

  identity_test_env()->SetPrimaryAccount(kUserEmail,
                                         signin::ConsentLevel::kSignin);
  ExpectPendingReloadTo(other_url);

  in_flight_nav->Commit();
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), other_url);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that `OnIdentityManagerShutdown()` clears the pending reload
// observer before `IdentityManager` is destroyed and leaves late callbacks as
// safe no-ops.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       SignIn_IdentityManagerShutdown_ClearsPendingReload) {
  const GURL test_url(kTestUrl);
  std::unique_ptr<TestingProfile> shutdown_profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment();
  auto shutdown_identity_adaptor =
      std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
          shutdown_profile.get());
  std::unique_ptr<content::WebContents> shutdown_contents =
      content::WebContentsTester::CreateTestWebContents(shutdown_profile.get(),
                                                        nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      shutdown_contents.get(), test_url);

  base::OnceCallback<void(bool)> signin_callback =
      ExpectAndStartSignIn(shutdown_contents.get());

  shutdown_contents.reset();
  shutdown_identity_adaptor.reset();
  shutdown_profile.reset();

  // Late callback after shutdown must be a safe no-op, and a new flow on a live
  // profile must not be blocked by the cleared observer.
  std::move(signin_callback).Run(true);
  NavigateAndCommit(test_url);
  ExpectAndStartSignIn(web_contents());
}

// Verifies that when the primary account has an invalid refresh token,
// `SignIn()` starts re-auth and waits for both completion (`callback(true)`)
// and a valid refresh token before reloading.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       Reauth_InvalidRefreshToken_WaitsForCallbackAndTokenReady) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);

  CoreAccountId account_id = identity_test_env()
                                 ->MakePrimaryAccountAvailable(
                                     kUserEmail, signin::ConsentLevel::kSignin)
                                 .GetAccountId();
  identity_test_env()->SetInvalidRefreshTokenForAccount(account_id);

  base::OnceCallback<void(bool)> reauth_callback =
      ExpectAndStartReauth(account_id);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  // Clearing the token error before the callback completes does not reload yet.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  std::move(reauth_callback).Run(true);
  ExpectPendingReloadTo(test_url);
}

// Verifies the reverse completion order for re-auth: callback completes first
// while the token is still invalid, and the subsequent token update reloads.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       Reauth_CallbackBeforeTokenReady_ReloadsWhenTokenBecomesReady) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);

  CoreAccountId account_id = identity_test_env()
                                 ->MakePrimaryAccountAvailable(
                                     kUserEmail, signin::ConsentLevel::kSignin)
                                 .GetAccountId();
  identity_test_env()->SetInvalidRefreshTokenForAccount(account_id);

  base::OnceCallback<void(bool)> reauth_callback =
      ExpectAndStartReauth(account_id);

  std::move(reauth_callback).Run(true);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);

  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  ExpectPendingReloadTo(test_url);
}

// Verifies that when the primary account is missing a refresh token, `SignIn()`
// delegates to `StartReauthFlow()`.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       Reauth_NoRefreshToken_StartsReauthFlow) {
  NavigateAndCommit(GURL(kTestUrl));

  CoreAccountId account_id = identity_test_env()
                                 ->MakePrimaryAccountAvailable(
                                     kUserEmail, signin::ConsentLevel::kSignin)
                                 .GetAccountId();
  identity_test_env()->RemoveRefreshTokenForPrimaryAccount();

  ExpectAndStartReauth(account_id);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that if the user cancels re-auth (`callback(false)`), the page is
// not reloaded even if the refresh token error subsequently clears.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       Reauth_CancelledEvenIfTokenErrorCleared_DoesNotReload) {
  NavigateAndCommit(GURL(kTestUrl));

  CoreAccountId account_id = identity_test_env()
                                 ->MakePrimaryAccountAvailable(
                                     kUserEmail, signin::ConsentLevel::kSignin)
                                 .GetAccountId();
  identity_test_env()->SetInvalidRefreshTokenForAccount(account_id);

  base::OnceCallback<void(bool)> reauth_callback =
      ExpectAndStartReauth(account_id);

  std::move(reauth_callback).Run(false);
  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

// Verifies that a double-tap while a re-auth flow is already in progress is
// ignored without re-invoking `PlatformDelegate` or clearing the pending
// reload.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       Reauth_DoubleTapWhileFlowInProgress_IgnoredWithoutClearingReload) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);

  CoreAccountId account_id = identity_test_env()
                                 ->MakePrimaryAccountAvailable(
                                     kUserEmail, signin::ConsentLevel::kSignin)
                                 .GetAccountId();
  identity_test_env()->SetInvalidRefreshTokenForAccount(account_id);

  base::OnceCallback<void(bool)> reauth_callback =
      ExpectAndStartReauth(account_id);
  delegate()->SignIn(web_contents());

  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  std::move(reauth_callback).Run(true);
  ExpectPendingReloadTo(test_url);
}

// Verifies that when `ShouldWaitForFlowCompletion(true)` is overridden to
// `false`, re-auth reloads immediately once the refresh token recovers.
TEST_F(EnterpriseProxyTabHelperDelegateTest,
       Reauth_WaitForFlowCompletionOverrideFalse_ReloadsOnTokenReady) {
  const GURL test_url(kTestUrl);
  NavigateAndCommit(test_url);
  platform_delegate()->set_wait_for_flow_completion_override(false);

  CoreAccountId account_id = identity_test_env()
                                 ->MakePrimaryAccountAvailable(
                                     kUserEmail, signin::ConsentLevel::kSignin)
                                 .GetAccountId();
  identity_test_env()->SetInvalidRefreshTokenForAccount(account_id);

  base::OnceCallback<void(bool)> reauth_callback =
      ExpectAndStartReauth(account_id);

  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  ExpectPendingReloadTo(test_url);
  std::move(reauth_callback).Run(true);
}

}  // namespace enterprise_net
