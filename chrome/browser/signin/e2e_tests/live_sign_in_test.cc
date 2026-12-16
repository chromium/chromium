// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>

#include "base/strings/stringprintf.h"
#include "base/task/current_thread.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_constants.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/chrome_signin_client.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/dice_tab_helper.h"
#include "chrome/browser/signin/dice_web_signin_interceptor.h"
#include "chrome/browser/signin/dice_web_signin_interceptor_factory.h"
#include "chrome/browser/signin/e2e_tests/account_capabilities_observer.h"
#include "chrome/browser/signin/e2e_tests/accounts_removed_waiter.h"
#include "chrome/browser/signin/e2e_tests/live_test.h"
#include "chrome/browser/signin/e2e_tests/sign_in_test_observer.h"
#include "chrome/browser/signin/e2e_tests/signin_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/profiles/profile_picker_flow_delegate.h"
#include "chrome/browser/ui/profiles/profile_ui_test_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/signin/login_ui_test_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/signin/core/browser/account_reconcilor.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/signin/public/identity_manager/test_accounts.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/unexportable_keys/features.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/browsing_data_remover_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/features.h"
#include "net/base/schemeful_site.h"
#include "net/base/url_util.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_options.h"
#include "net/device_bound_sessions/session_event.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/dns/mock_host_resolver.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/device_bound_sessions.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/sync/sync_ui_util.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/signin_promo.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/ui/views/profiles/dice_web_signin_interception_bubble_view.h"
#include "chrome/browser/ui/views/profiles/profile_picker_view_test_utils.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin/history_sync_optin_ui.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace signin::test {
namespace {

using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ExplainMatchResult;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Not;

// Live tests for SignIn.
// These tests can be run with:
// browser_tests --gtest_filter=LiveSignInTest*.* --run-live-tests --run-manual
class LiveSignInTestBase : public LiveTest {
 public:
  LiveSignInTestBase() = default;
  ~LiveSignInTestBase() override = default;

  void SetUp() override {
    LiveTest::SetUp();
    // Always disable animation for stability.
    gfx::ScopedAnimationDurationScaleMode disable_animation(
        gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  }

  signin::IdentityManager* identity_manager() {
    return signin::test::identity_manager(browser());
  }
  syncer::SyncService* sync_service() {
    return signin::test::sync_service(browser());
  }
  AccountReconcilor* account_reconcilor() {
    return signin::test::account_reconcilor(browser());
  }

  SignInFunctions sign_in_functions = SignInFunctions(
      base::BindLambdaForTesting(
          [this]() -> BrowserWindowInterface* { return this->browser(); }),
      base::BindLambdaForTesting([this](int index,
                                        const GURL& url,
                                        ui::PageTransition transition) -> bool {
        return this->AddTabAtIndex(index, url, transition);
      }));
};

class LiveSignInTest : public LiveSignInTestBase {
 public:
  LiveSignInTest() = default;
};

// This test can pass. Marked as manual because it TIMED_OUT on Win7.
// See crbug.com/40107825.
// Signs in an account through the settings page and checks that the account is
// added to Chrome. Sync should be disabled because the test doesn't pass
// through the Sync confirmation dialog.
// Then, signs out from Chrome and checks that the account and cookies are
// removed from Chrome and there is no longer any primary account.
IN_PROC_BROWSER_TEST_F(LiveSignInTest, MANUAL_ChromeSigninAndSignout) {
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  CHECK(test_account.has_value());
  sign_in_functions.SignInFromSettingsWithSyncChoice(
      *test_account, 0,
      SignInFunctions::SyncChoice::kRejectOptionalDateTypesSync);

  const AccountsInCookieJarInfo& accounts_in_cookie_jar =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar.AreAccountsFresh());
  ASSERT_EQ(
      1u,
      accounts_in_cookie_jar.GetPotentiallyInvalidSignedInAccounts().size());
  EXPECT_TRUE(accounts_in_cookie_jar.GetSignedOutAccounts().empty());
  const gaia::ListedAccount& account =
      accounts_in_cookie_jar.GetPotentiallyInvalidSignedInAccounts()[0];
  EXPECT_TRUE(gaia::AreEmailsSame(test_account->user, account.email));
  EXPECT_TRUE(identity_manager()->HasAccountWithRefreshToken(account.id));
  EXPECT_FALSE(sync_service()->IsSyncFeatureEnabled());

  sign_in_functions.SignOut();

  const AccountsInCookieJarInfo& accounts_in_cookie_jar_after_signout =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar_after_signout.AreAccountsFresh());
  EXPECT_TRUE(accounts_in_cookie_jar_after_signout
                  .GetPotentiallyInvalidSignedInAccounts()
                  .empty());
  EXPECT_TRUE(identity_manager()->GetAccountsWithRefreshTokens().empty());
  EXPECT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// This test can pass. Marked as manual because it TIMED_OUT on Win7.
// See crbug.com/40107825.
// Signs in an account through the settings page and enables Sync/History Sync.
// Then, signs out on the web and checks that the account is removed from
// cookies and Sync paused / Signin pending error is displayed.
IN_PROC_BROWSER_TEST_F(LiveSignInTest, MANUAL_WebSignOut) {
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  CHECK(test_account.has_value());
  sign_in_functions.SignInFromSettingsWithSyncChoice(
      *test_account, 0,
      SignInFunctions::SyncChoice::kAcceptAllOptionalDataTypesSync);

  const CoreAccountInfo& primary_account =
      identity_manager()->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  EXPECT_FALSE(primary_account.IsEmpty());
  EXPECT_TRUE(gaia::AreEmailsSame(test_account->user, primary_account.email));
  EXPECT_FALSE(sync_service()->IsSyncFeatureEnabled());

  sign_in_functions.SignOutFromWeb();

  const AccountsInCookieJarInfo& accounts_in_cookie_jar =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar.AreAccountsFresh());
  ASSERT_TRUE(
      accounts_in_cookie_jar.GetPotentiallyInvalidSignedInAccounts().empty());
  ASSERT_EQ(1u, accounts_in_cookie_jar.GetSignedOutAccounts().size());
  EXPECT_TRUE(gaia::AreEmailsSame(
      test_account->user,
      accounts_in_cookie_jar.GetSignedOutAccounts()[0].email));
  EXPECT_TRUE(
      identity_manager()->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id));
  EXPECT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignInPending);
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(sync_service()->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kSignInNeedsUpdate);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

// This test can pass. Marked as manual because it TIMED_OUT on Win7.
// See crbug.com/40107825.
// Sings in two accounts on the web and checks that cookies and refresh tokens
// are added to Chrome. Sync should be disabled.
// Then, signs out on the web and checks that accounts are removed from Chrome.
IN_PROC_BROWSER_TEST_F(LiveSignInTest, MANUAL_WebSignInAndSignOut) {
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  CHECK(test_account.has_value());
  sign_in_functions.SignInFromWeb(*test_account, 0);

  const AccountsInCookieJarInfo& accounts_in_cookie_jar_1 =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar_1.AreAccountsFresh());
  ASSERT_EQ(
      1u,
      accounts_in_cookie_jar_1.GetPotentiallyInvalidSignedInAccounts().size());
  EXPECT_TRUE(accounts_in_cookie_jar_1.GetSignedOutAccounts().empty());
  const gaia::ListedAccount& account_1 =
      accounts_in_cookie_jar_1.GetPotentiallyInvalidSignedInAccounts()[0];
  EXPECT_TRUE(gaia::AreEmailsSame(test_account->user, account_1.email));
  EXPECT_TRUE(identity_manager()->HasAccountWithRefreshToken(account_1.id));
  // Web signin does not automatically propagate to Chrome.
  EXPECT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  std::optional<TestAccountSigninCredentials> test_account_2 =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_2");
  CHECK(test_account_2.has_value());
  sign_in_functions.SignInFromWeb(*test_account_2, 1);

  const AccountsInCookieJarInfo& accounts_in_cookie_jar_2 =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar_2.AreAccountsFresh());
  ASSERT_EQ(
      2u,
      accounts_in_cookie_jar_2.GetPotentiallyInvalidSignedInAccounts().size());
  EXPECT_TRUE(accounts_in_cookie_jar_2.GetSignedOutAccounts().empty());
  EXPECT_EQ(
      accounts_in_cookie_jar_2.GetPotentiallyInvalidSignedInAccounts()[0].id,
      account_1.id);
  const gaia::ListedAccount& account_2 =
      accounts_in_cookie_jar_2.GetPotentiallyInvalidSignedInAccounts()[1];
  EXPECT_TRUE(gaia::AreEmailsSame(test_account_2->user, account_2.email));
  EXPECT_TRUE(identity_manager()->HasAccountWithRefreshToken(account_2.id));
  EXPECT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  sign_in_functions.SignOutFromWeb();

  const AccountsInCookieJarInfo& accounts_in_cookie_jar_3 =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar_3.AreAccountsFresh());
  ASSERT_TRUE(
      accounts_in_cookie_jar_3.GetPotentiallyInvalidSignedInAccounts().empty());
  EXPECT_EQ(2u, accounts_in_cookie_jar_3.GetSignedOutAccounts().size());
  EXPECT_TRUE(identity_manager()->GetAccountsWithRefreshTokens().empty());
}

// In "Sync paused" or "Signin pending" state, when the primary account is
// invalid, signs out of Chrome from settings. Checks that the account is
// removed from Chrome. Regression test for https://crbug.com/40710922
IN_PROC_BROWSER_TEST_F(LiveSignInTest, MANUAL_ChromeSignOutWhenPending) {
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  CHECK(test_account.has_value());
  sign_in_functions.SignInFromSettingsWithSyncChoice(
      *test_account, 0,
      SignInFunctions::SyncChoice::kAcceptAllOptionalDataTypesSync);

  // Get in sync paused or signin pending state.
  sign_in_functions.SignOutFromWeb();

  const CoreAccountInfo& primary_account =
      identity_manager()->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  EXPECT_FALSE(primary_account.IsEmpty());
  EXPECT_TRUE(gaia::AreEmailsSame(test_account->user, primary_account.email));
  EXPECT_FALSE(sync_service()->IsSyncFeatureEnabled());
  EXPECT_TRUE(
      identity_manager()->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id));
  EXPECT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignInPending);

  sign_in_functions.SignOut();
  EXPECT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Wait until the signin manager clears the invalid token.
  AccountsRemovedWaiter accounts_removed_waiter(identity_manager());
  accounts_removed_waiter.Wait();
  EXPECT_TRUE(identity_manager()->GetAccountsWithRefreshTokens().empty());
}

// This test can pass. Marked as manual because it TIMED_OUT on Win7.
// See crbug.com/40107825.
// Starts the sign in flow from the settings page, enters credentials on the
// login page but cancels the Sync confirmation dialog. Checks that Sync is
// disabled but the account is still signed in to Chrome.
IN_PROC_BROWSER_TEST_F(LiveSignInTest, MANUAL_CancelSync) {
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  CHECK(test_account.has_value());
  sign_in_functions.SignInFromSettings(*test_account, 0);

  EXPECT_TRUE(login_ui_test_utils::RejectHistorySyncOptinDialog(
      browser(), kDialogTimeout));
  // The account is still signed in, but not syncing.
  EXPECT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSync));
  EXPECT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  const AccountsInCookieJarInfo& accounts_in_cookie_jar =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar.AreAccountsFresh());
  ASSERT_EQ(
      1u,
      accounts_in_cookie_jar.GetPotentiallyInvalidSignedInAccounts().size());
  EXPECT_TRUE(accounts_in_cookie_jar.GetSignedOutAccounts().empty());
  const gaia::ListedAccount& account =
      accounts_in_cookie_jar.GetPotentiallyInvalidSignedInAccounts()[0];
  EXPECT_TRUE(gaia::AreEmailsSame(test_account->user, account.email));
  EXPECT_TRUE(identity_manager()->HasAccountWithRefreshToken(account.id));
  EXPECT_FALSE(sync_service()->IsSyncFeatureEnabled());
}

// Verifies that all supported account capabilities are fetched on sign-in for
// both primary adult and secondary minor accounts, and spot-checks a capability
// whose value differs between adult and minor accounts.
IN_PROC_BROWSER_TEST_F(LiveSignInTest,
                       MANUAL_AccountCapabilities_FetchedOnSignIn) {
  // Test primary adult account.
  {
    AccountCapabilitiesObserver capabilities_observer(identity_manager());

    std::optional<TestAccountSigninCredentials> test_account =
        GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
    CHECK(test_account.has_value());
    sign_in_functions.SignInFromSettings(*test_account, 0);

    CoreAccountInfo core_account_info =
        identity_manager()->GetPrimaryAccountInfo(ConsentLevel::kSignin);
    ASSERT_TRUE(
        gaia::AreEmailsSame(core_account_info.email, test_account->user));

    capabilities_observer.WaitForCapabilitiesFetchAndExpectAllKnown(
        core_account_info.account_id);
    AccountInfo account_info =
        identity_manager()->FindExtendedAccountInfoByAccountId(
            core_account_info.account_id);
    EXPECT_EQ(
        account_info.GetAccountCapabilities()
            .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
        Tribool::kTrue);
  }

  // Test secondary minor account.
  {
    AccountCapabilitiesObserver capabilities_observer(identity_manager());

    std::optional<TestAccountSigninCredentials> test_account =
        GetTestAccounts()->GetAccount("TEST_ACCOUNT_MINOR");
    sign_in_functions.SignInFromWeb(*test_account,
                                    /*previously_signed_in_accounts=*/1);

    AccountInfo secondary_account_info =
        identity_manager()->FindExtendedAccountInfoByEmailAddress(
            test_account->user);
    ASSERT_FALSE(secondary_account_info.IsEmpty());

    capabilities_observer.WaitForCapabilitiesFetchAndExpectAllKnown(
        secondary_account_info.GetAccountId());
    AccountInfo account_info =
        identity_manager()->FindExtendedAccountInfoByAccountId(
            secondary_account_info.GetAccountId());
    EXPECT_EQ(
        account_info.GetAccountCapabilities()
            .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
        Tribool::kFalse);
  }
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(LiveSignInTest, MANUAL_CreateSignedInProfile) {
  base::HistogramTester histogram_tester;
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  CHECK(test_account.has_value());

  // Check there is only one profile.
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  EXPECT_EQ(profile_manager->GetNumberOfProfiles(), 1U);
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1U);

  // Open the profile picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuAddNewProfile));
  profiles::testing::WaitForPickerUrl(
      GURL("chrome://profile-picker/new-profile"));

  // Simulate a click on the signin button.
  base::test::TestFuture<bool> proceed_future;
  ProfilePickerFlowDelegate* flow_delegate =
      ProfilePickerFlowDelegate::FromWebContentsForTesting(
          ProfilePicker::GetWebViewForTesting()->GetWebContents());
  ASSERT_NE(flow_delegate, nullptr);
  flow_delegate->SwitchToSignIn(SK_ColorRED, proceed_future.GetCallback());
  EXPECT_TRUE(proceed_future.Get());

  // Signin on Gaia.
  content::WebContents* picker_contents =
      ProfilePicker::GetWebViewForTesting()->GetWebContents();
  Profile* new_profile =
      Profile::FromBrowserContext(picker_contents->GetBrowserContext());
  EXPECT_EQ(profile_manager->GetNumberOfProfiles(), 2U);
  EXPECT_NE(browser()->GetProfile(), new_profile);
  sign_in_functions.SignInFromCurrentPage(picker_contents, *test_account,
                                          /*previously_signed_in_accounts=*/0,
                                          PrimaryAccountWait::kWaitForAdded);

  // User is signed in, but Sync is off.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(new_profile);
  ASSERT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Confirm History Sync Opt-in.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  GURL history_sync_optin_url =
      HistorySyncOptinUI::AppendHistorySyncOptinQueryParams(
          GURL(chrome::kChromeUIHistorySyncOptinURL),
          HistorySyncOptinLaunchContext::kWindow);
  profiles::testing::WaitForPickerUrl(history_sync_optin_url);

  EXPECT_TRUE(base::test::RunUntil([picker_contents]() {
    return content::EvalJs(picker_contents,
                           profiles::testing::GetAcceptHistoryOptinScript())
        .ExtractBool();
  }));

  // Wait for browser to open.
  profiles::testing::WaitForPickerClosed();
  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  EXPECT_EQ(new_browser->GetProfile(), new_profile);
  EXPECT_EQ(GetPrimaryAccountConsentLevel(identity_manager),
            signin::ConsentLevel::kSignin);
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(new_profile);
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().HasAll(
      {syncer::UserSelectableType::kHistory,
       syncer::UserSelectableType::kTabs}));

  // Both LST and Sync Header are received so their time difference must be
  // recorded.
  histogram_tester.ExpectTotalCount(
      "Signin.SigninManager.SyncHeaderArrivalTimeWindowAfterLst", 1);
}

class LiveSignInGaiaIntegrationTest : public LiveSignInTest {};

// Regression test for crbug.com/420635510.
// Tests that a doing a web signin from a tab that was previously opened for
// a browser signin, does not sign in the user in the browser.
// TODO(crbug.com/467170772): Remove the logging once flakiness reason is
// identified.
IN_PROC_BROWSER_TEST_F(LiveSignInGaiaIntegrationTest,
                       MANUAL_WebSignInFromExistingChromeSignInTab) {
  base::HistogramTester histogram_tester;
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  CHECK(test_account.has_value());

  sign_in_functions.SignInFromSettings(test_account.value(), 0,
                                       /*complete_signin_operation=*/false);
  int current_tab_count = browser()->GetTabStripModel()->count();
  auto* signin_tab = browser()->GetTabStripModel()->GetActiveWebContents();
  DiceTabHelper* dice_tab_helper = DiceTabHelper::FromWebContents(signin_tab);
  ASSERT_TRUE(dice_tab_helper->IsChromeSigninInProgress());

  // Use the same tab for a web sign-in.
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GaiaUrls::GetInstance()->add_account_url(),
          ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_TYPED);
  content::WebContents* contents =
      signin_tab->OpenURL(params, /*navigation_handle_callback=*/{});
  ASSERT_EQ(current_tab_count, browser()->GetTabStripModel()->count());
  ASSERT_EQ(signin_tab, contents);

  GURL interception_bubble_url(
      chrome::kChromeUIDiceWebSigninInterceptChromeSigninURL);
  content::TestNavigationObserver interception_bubble_observer(
      interception_bubble_url);
  interception_bubble_observer.StartWatchingNewWebContents();

  sign_in_functions.SignInFromCurrentPage(signin_tab, *test_account, 0);

  const AccountsInCookieJarInfo& accounts_in_cookie_jar_1 =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(accounts_in_cookie_jar_1.AreAccountsFresh());
  ASSERT_EQ(
      1u,
      accounts_in_cookie_jar_1.GetPotentiallyInvalidSignedInAccounts().size());
  EXPECT_TRUE(accounts_in_cookie_jar_1.GetSignedOutAccounts().empty());
  const gaia::ListedAccount& account_1 =
      accounts_in_cookie_jar_1.GetPotentiallyInvalidSignedInAccounts()[0];
  EXPECT_TRUE(gaia::AreEmailsSame(test_account->user, account_1.email));
  EXPECT_TRUE(identity_manager()->HasAccountWithRefreshToken(account_1.id));
  // Web signin does not automatically propagate to Chrome.
  EXPECT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  ASSERT_EQ(current_tab_count, browser()->GetTabStripModel()->count());
  interception_bubble_observer.Wait();
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin, 1);

  // The user should not be signed-in in the browser.
  EXPECT_FALSE(identity_manager()->HasPrimaryAccount(ConsentLevel::kSignin));
}

MATCHER_P2(HasBoundSession, session_id, site_url, "") {
  return ExplainMatchResult(
      Contains(
          AllOf(Field(&net::device_bound_sessions::SessionKey::id,
                      net::device_bound_sessions::SessionKey::Id(session_id)),
                Field(&net::device_bound_sessions::SessionKey::site,
                      net::SchemefulSite(site_url)))),
      arg, result_listener);
}

class TestDeviceBoundSessionObserver
    : public network::mojom::DeviceBoundSessionEventObserver {
 public:
  TestDeviceBoundSessionObserver(
      network::mojom::DeviceBoundSessionManager* manager,
      std::string target_session_id)
      : target_session_id_(std::move(target_session_id)) {
    manager->AddEventObserver(receiver_.BindNewPipeAndPassRemote());
  }
  ~TestDeviceBoundSessionObserver() override = default;

  void WaitForRegistration() {
    registration_run_loop_->Run();
    registration_run_loop_.emplace();
  }

  void WaitForTermination() {
    termination_run_loop_->Run();
    termination_run_loop_.emplace();
  }

  void WaitForRefresh() {
    refresh_run_loop_->Run();
    refresh_run_loop_.emplace();
  }

  // network::mojom::DeviceBoundSessionEventObserver:
  void OnDeviceBoundSessionEventReceived(
      const net::device_bound_sessions::SessionEvent& event) override {
    if (event.session_id != target_session_id_) {
      return;
    }

    if (std::holds_alternative<
            net::device_bound_sessions::CreationEventDetails>(
            event.event_type_details)) {
      registration_run_loop_->Quit();
    } else if (std::holds_alternative<
                   net::device_bound_sessions::TerminationEventDetails>(
                   event.event_type_details)) {
      termination_run_loop_->Quit();
    } else if (std::holds_alternative<
                   net::device_bound_sessions::RefreshEventDetails>(
                   event.event_type_details)) {
      refresh_run_loop_->Quit();
    }
  }

  void AddDeviceBoundSessionDisplays(
      const std::vector<net::device_bound_sessions::SessionDisplay>&
          session_displays) override {}

 private:
  const std::string target_session_id_;
  mojo::Receiver<network::mojom::DeviceBoundSessionEventObserver> receiver_{
      this};

  std::optional<base::RunLoop> registration_run_loop_{std::in_place};
  std::optional<base::RunLoop> termination_run_loop_{std::in_place};
  std::optional<base::RunLoop> refresh_run_loop_{std::in_place};
};

class DeviceBoundSessionsLiveSignInTest : public LiveSignInTestBase {
 public:
  DeviceBoundSessionsLiveSignInTest() {
    feature_list_.InitWithFeatures(
        {net::features::kDeviceBoundSessions,
         net::features::kDeviceBoundSessionsForRestrictedSites,
         switches::kEnableChromeRefreshTokenBinding,
         switches::kEnableOAuthMultiloginStandardCookiesBinding,
         network::features::kUseUnexportableKeyServiceInBrowserProcess,
         unexportable_keys::
             kEnableBoundSessionCredentialsSoftwareKeysForManualTesting},
        {});
  }

  void SetUpInProcessBrowserTestFixture() override {
    LiveSignInTestBase::SetUpInProcessBrowserTestFixture();
    // google.com is needed to fetch .well-known/device-bound-sessions to
    // verify that accounts.google.com is allowed to create a session.
    host_resolver()->AllowDirectLookup("google.com");
  }

  void SetUpOnMainThread() override {
    LiveSignInTestBase::SetUpOnMainThread();
    session_manager_ =
        ChromeSigninClientFactory::GetForProfile(browser()->GetProfile())
            ->GetDeviceBoundSessionManager();
    ASSERT_TRUE(session_manager_);
    observer_.emplace(session_manager_, "sidts_session");
  }

  void TearDownOnMainThread() override {
    observer_.reset();
    session_manager_ = nullptr;
    LiveSignInTestBase::TearDownOnMainThread();
  }

  network::mojom::DeviceBoundSessionManager* session_manager() {
    return session_manager_;
  }

  TestDeviceBoundSessionObserver& observer() { return *observer_; }

  std::string GetCookies(const GURL& url) {
    network::mojom::CookieManager* cookie_manager =
        browser()
            ->GetProfile()
            ->GetDefaultStoragePartition()
            ->GetCookieManagerForBrowserProcess();
    net::CookieOptions options;
    options.set_include_httponly();
    options.set_same_site_cookie_context(
        net::CookieOptions::SameSiteCookieContext::MakeInclusive());
    base::test::TestFuture<const net::CookieAccessResultList&,
                           const net::CookieAccessResultList&>
        future;
    cookie_manager->GetCookieList(
        url, options, net::CookiePartitionKeyCollection::ContainsAll(),
        future.GetCallback());
    return net::CanonicalCookie::BuildCookieLine(std::get<0>(future.Get()));
  }

  void DeleteCookie(const std::string& cookie_name, const std::string& domain) {
    network::mojom::CookieManager* cookie_manager =
        browser()
            ->GetProfile()
            ->GetDefaultStoragePartition()
            ->GetCookieManagerForBrowserProcess();

    auto filter = network::mojom::CookieDeletionFilter::New();
    filter->cookie_name = cookie_name;
    filter->including_domains = std::vector<std::string>{domain};

    base::test::TestFuture<uint32_t> delete_future;
    cookie_manager->DeleteCookies(std::move(filter),
                                  delete_future.GetCallback());
    EXPECT_GT(delete_future.Get(), 0u);
  }

  std::vector<net::device_bound_sessions::SessionKey> GetAllSessions() {
    base::test::TestFuture<
        const std::vector<net::device_bound_sessions::SessionKey>&>
        sessions_future;
    session_manager()->GetAllSessions(sessions_future.GetCallback());
    return sessions_future.Get();
  }

  testing::AssertionResult SignInAndVerifyBoundSession() {
    std::optional<TestAccountSigninCredentials> test_account =
        GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
    CHECK(test_account.has_value());

    SignInTestObserver token_observer(identity_manager(), account_reconcilor(),
                                      ConsentLevel::kSignin);

    sign_in_functions.SignInFromSettings(*test_account, 0);

    // Wait for the bound session to be created.
    observer().WaitForRegistration();
    // Verify the bound session exists.
    EXPECT_THAT(GetAllSessions(),
                HasBoundSession("sidts_session", GURL("https://google.com")));

    // Wait for the refresh token to be updated.
    token_observer.WaitForAccountChanges(1, PrimaryAccountWait::kWaitForAdded);
    CoreAccountId account_id =
        identity_manager()->GetPrimaryAccountId(ConsentLevel::kSignin);
    EXPECT_TRUE(
        identity_manager()->HasAccountWithBoundRefreshToken(account_id));

    if (HasFailure()) {
      return testing::AssertionFailure()
             << "SignInAndVerifyBoundSession failed";
    }
    return testing::AssertionSuccess();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<network::mojom::DeviceBoundSessionManager> session_manager_ = nullptr;
  std::optional<TestDeviceBoundSessionObserver> observer_;
};

// Signs in an account and checks that both the refresh token and cookies are
// bound to device.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionsLiveSignInTest,
                       MANUAL_SessionsAreBoundAfterSignIn) {
  ASSERT_TRUE(SignInAndVerifyBoundSession());

  // Delete the bound __Secure-1PSIDRTS cookie.
  DeleteCookie("__Secure-1PSIDRTS", "google.com");

  std::string cookies_after_delete = GetCookies(GURL("https://google.com"));
  EXPECT_THAT(cookies_after_delete, Not(HasSubstr("__Secure-1PSIDRTS")));

  // Navigate to google.com to trigger cookie refresh.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://google.com")));

  // Wait for the bound session to be refreshed.
  observer().WaitForRefresh();

  std::string cookies_after_refresh = GetCookies(GURL("https://google.com"));
  EXPECT_THAT(cookies_after_refresh, HasSubstr("__Secure-1PSIDRTS"));
}

// Checks that OAuthMultilogin rebuilds bound session after site data deletion.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionsLiveSignInTest,
                       MANUAL_OAuthMultiloginRebuildsBoundSession) {
  ASSERT_TRUE(SignInAndVerifyBoundSession());

  // Delete all browsing data on google.com.
  content::BrowsingDataRemover* remover =
      browser()->GetProfile()->GetBrowsingDataRemover();
  content::BrowsingDataRemoverCompletionObserver completion_observer(remover);

  auto filter_builder = content::BrowsingDataFilterBuilder::Create(
      content::BrowsingDataFilterBuilder::Mode::kDelete);
  filter_builder->AddRegisterableDomain("google.com");

  remover->RemoveWithFilterAndReply(
      base::Time(), base::Time::Max(),
      chrome_browsing_data_remover::DATA_TYPE_SITE_DATA,
      content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB,
      std::move(filter_builder), &completion_observer);
  completion_observer.BlockUntilCompletion();

  // Wait for the bound session to be deleted.
  observer().WaitForTermination();

  // Verify that bound session is gone.
  EXPECT_THAT(
      GetAllSessions(),
      Not(HasBoundSession("sidts_session", GURL("https://google.com"))));

  // Wait until the new cookies are created via OAML.
  observer().WaitForRegistration();

  // Verify that a new bound session is created.
  EXPECT_THAT(GetAllSessions(),
              HasBoundSession("sidts_session", GURL("https://google.com")));

  // Delete the bound __Secure-1PSIDRTS cookie.
  DeleteCookie("__Secure-1PSIDRTS", "google.com");

  std::string cookies_after_delete = GetCookies(GURL("https://google.com"));
  EXPECT_THAT(cookies_after_delete, Not(HasSubstr("__Secure-1PSIDRTS")));

  // Navigate to google.com to trigger cookie refresh.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://google.com")));

  // Wait for the bound session to be refreshed.
  observer().WaitForRefresh();

  std::string cookies_after_refresh = GetCookies(GURL("https://google.com"));
  EXPECT_THAT(cookies_after_refresh, HasSubstr("__Secure-1PSIDRTS"));
}

class LiveSignInReauthSkipIdentifierPageTest : public LiveSignInTest {
 public:
  LiveSignInReauthSkipIdentifierPageTest() = default;

  content::WebContents* OpenReauthTabForPrimaryAccount() {
    signin_ui_util::ShowReauthForPrimaryAccountWithAuthError(
        browser()->GetProfile(),
        signin_metrics::AccessPoint::kProfileMenuPrimaryButton);
    content::WebContents* reauth_tab =
        browser()->GetTabStripModel()->GetActiveWebContents();
    CHECK(reauth_tab);
    EXPECT_TRUE(content::WaitForLoadStop(reauth_tab));
    return reauth_tab;
  }

  void ClearGoogleCookiesAndWaitForUpdate() {
    content::BrowsingDataRemover* remover =
        browser()->GetProfile()->GetBrowsingDataRemover();
    content::BrowsingDataRemoverCompletionObserver completion_observer(remover);

    auto filter_builder = content::BrowsingDataFilterBuilder::Create(
        content::BrowsingDataFilterBuilder::Mode::kDelete);
    filter_builder->AddRegisterableDomain("google.com");

    remover->RemoveWithFilterAndReply(
        base::Time(), base::Time::Max(),
        chrome_browsing_data_remover::DATA_TYPE_SITE_DATA,
        content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB,
        std::move(filter_builder), &completion_observer);
    completion_observer.BlockUntilCompletion();

    ASSERT_TRUE(base::test::RunUntil([this]() {
      const AccountsInCookieJarInfo cookies =
          identity_manager()->GetAccountsInCookieJar();
      return cookies.AreAccountsFresh() && cookies.GetAllAccounts().empty();
    }));
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      switches::kReauthSkipIdentifierPage};
};

// Signs in an account, signs out on the web to enter the sign-in pending state,
// and re-authenticates. Verifies that `/AccountChooser?ptc=1` skips Gaia's
// identifier page, lands directly on the password challenge page, and restores
// the signed-in state once the password is submitted.
IN_PROC_BROWSER_TEST_F(LiveSignInReauthSkipIdentifierPageTest,
                       MANUAL_ReauthWhenSignedOutSkipsIdentifierPage) {
  base::HistogramTester histogram_tester;
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  ASSERT_TRUE(test_account.has_value());

  sign_in_functions.SignInFromSettingsWithSyncChoice(
      *test_account, /*previously_signed_in_accounts=*/0,
      SignInFunctions::SyncChoice::kRejectOptionalDateTypesSync);
  const CoreAccountInfo primary_account =
      identity_manager()->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  ASSERT_FALSE(primary_account.IsEmpty());

  sign_in_functions.SignOutFromWeb();
  ASSERT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignInPending);
  ASSERT_EQ(1u, identity_manager()
                    ->GetAccountsInCookieJar()
                    .GetSignedOutAccounts()
                    .size());

  content::WebContents* reauth_tab = OpenReauthTabForPrimaryAccount();
  DiceTabHelper* dice_tab_helper = DiceTabHelper::FromWebContents(reauth_tab);
  ASSERT_TRUE(dice_tab_helper);
  const GURL reauth_url = dice_tab_helper->signin_url();
  EXPECT_EQ(reauth_url.path(),
            GaiaUrls::GetInstance()->reauth_chrome_dice().path());
  std::string ptc_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(reauth_url, "ptc", &ptc_value));
  EXPECT_EQ("1", ptc_value);
  histogram_tester.ExpectUniqueSample(
      "Signin.Reauth.ProceedToChallengeResult2",
      ReauthProceedToChallengeResult::kProceedToChallenge, 1);

  // Verify that real Gaia skips the identifier page (auto-advancing through
  // `/v3/signin/proceedtochallenge` without user interaction) and navigates
  // directly to `/v3/signin/challenge/...`. Avoid `content::EvalJs` inside
  // `base::test::RunUntil` as nested RunLoops crash on macOS
  // (crbug.com/396521947).
  ASSERT_TRUE(base::test::RunUntil([reauth_tab]() {
    return reauth_tab->GetLastCommittedURL().path().contains("/challenge/");
  }));

  sign_in_functions.SignInFromPasswordChallengePage(
      reauth_tab, test_account->password, /*previously_signed_in_accounts=*/0,
      PrimaryAccountWait::kWaitForAdded);

  EXPECT_FALSE(
      identity_manager()->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id));
  EXPECT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignedIn);
  const AccountsInCookieJarInfo& cookies_after_reauth =
      identity_manager()->GetAccountsInCookieJar();
  EXPECT_TRUE(cookies_after_reauth.AreAccountsFresh());
  ASSERT_EQ(1u, cookies_after_reauth.GetValidSignedInAccounts().size());
  EXPECT_TRUE(gaia::AreEmailsSame(
      test_account->user,
      cookies_after_reauth.GetValidSignedInAccounts()[0].email));
}

// Signs in an account, signs out on the web, and clears Google cookies so the
// account is no longer in Gaia's cookie jar. Verifies that `/AccountChooser`
// with `ptc=1` gracefully falls back on Gaia to showing the prefilled
// identifier page and still completes re-authentication.
IN_PROC_BROWSER_TEST_F(LiveSignInReauthSkipIdentifierPageTest,
                       MANUAL_ReauthWhenCookiesClearedShowsIdentifierPage) {
  base::HistogramTester histogram_tester;
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  ASSERT_TRUE(test_account.has_value());

  sign_in_functions.SignInFromSettingsWithSyncChoice(
      *test_account, /*previously_signed_in_accounts=*/0,
      SignInFunctions::SyncChoice::kRejectOptionalDateTypesSync);
  const CoreAccountInfo primary_account =
      identity_manager()->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  ASSERT_FALSE(primary_account.IsEmpty());

  sign_in_functions.SignOutFromWeb();
  ClearGoogleCookiesAndWaitForUpdate();
  ASSERT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignInPending);

  content::WebContents* reauth_tab = OpenReauthTabForPrimaryAccount();
  DiceTabHelper* dice_tab_helper = DiceTabHelper::FromWebContents(reauth_tab);
  ASSERT_TRUE(dice_tab_helper);
  const GURL reauth_url = dice_tab_helper->signin_url();
  EXPECT_EQ(reauth_url.path(),
            GaiaUrls::GetInstance()->reauth_chrome_dice().path());
  std::string ptc_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(reauth_url, "ptc", &ptc_value));
  EXPECT_EQ("1", ptc_value);
  histogram_tester.ExpectUniqueSample(
      "Signin.Reauth.ProceedToChallengeResult2",
      ReauthProceedToChallengeResult::kAccountNotInCookies, 1);

  // Without the account in cookies, Gaia falls back to `/v3/signin/identifier`
  // with the email prefilled.
  ASSERT_TRUE(base::test::RunUntil([reauth_tab]() {
    return reauth_tab->GetLastCommittedURL().path().contains("/identifier");
  }));
  ASSERT_TRUE(content::WaitForLoadStop(reauth_tab));
  login_ui_test_utils::WaitForSigninPageToLoad(reauth_tab);
  const std::string prefilled_email =
      content::EvalJs(reauth_tab,
                      "document.getElementById('identifierId').value")
          .ExtractString();
  ASSERT_TRUE(gaia::AreEmailsSame(test_account->user, prefilled_email))
      << "Expected prefilled email matching " << test_account->user << ", got "
      << prefilled_email;
  ASSERT_TRUE(content::ExecJs(
      reauth_tab, "document.getElementById('identifierNext').click();"));

  sign_in_functions.SignInFromPasswordChallengePage(
      reauth_tab, test_account->password, /*previously_signed_in_accounts=*/0,
      PrimaryAccountWait::kWaitForAdded);

  EXPECT_FALSE(
      identity_manager()->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id));
  EXPECT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignedIn);
}

// Signs in an account and invalidates Chrome's refresh token while keeping the
// Gaia web session valid in cookies. Verifies that Chrome falls back to
// `/AddSession` (without `ptc=1`) so Gaia forces a fresh challenge and issues a
// new refresh token instead of silently completing `/AccountChooser`.
IN_PROC_BROWSER_TEST_F(LiveSignInReauthSkipIdentifierPageTest,
                       MANUAL_ReauthWithValidWebSessionFallsBackToAddSession) {
  base::HistogramTester histogram_tester;
  std::optional<TestAccountSigninCredentials> test_account =
      GetTestAccounts()->GetAccount("TEST_ACCOUNT_1");
  ASSERT_TRUE(test_account.has_value());

  sign_in_functions.SignInFromSettingsWithSyncChoice(
      *test_account, /*previously_signed_in_accounts=*/0,
      SignInFunctions::SyncChoice::kRejectOptionalDateTypesSync);
  const CoreAccountInfo primary_account =
      identity_manager()->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  ASSERT_FALSE(primary_account.IsEmpty());
  ASSERT_EQ(1u, identity_manager()
                    ->GetAccountsInCookieJar()
                    .GetValidSignedInAccounts()
                    .size());

  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager(), primary_account.account_id,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  ASSERT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignInPending);

  content::WebContents* reauth_tab = OpenReauthTabForPrimaryAccount();
  DiceTabHelper* dice_tab_helper = DiceTabHelper::FromWebContents(reauth_tab);
  ASSERT_TRUE(dice_tab_helper);
  const GURL reauth_url = dice_tab_helper->signin_url();
  EXPECT_EQ(reauth_url.path(),
            GaiaUrls::GetInstance()->add_account_url().path());
  std::string ptc_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(reauth_url, "ptc", &ptc_value));
  histogram_tester.ExpectUniqueSample(
      "Signin.Reauth.ProceedToChallengeResult2",
      ReauthProceedToChallengeResult::kAddSessionFallbackValidSession, 1);

  sign_in_functions.SignInFromCurrentPage(reauth_tab, *test_account,
                                          /*previously_signed_in_accounts=*/0,
                                          PrimaryAccountWait::kWaitForAdded);

  EXPECT_FALSE(
      identity_manager()->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id));
  EXPECT_EQ(signin::GetSignedInState(identity_manager()),
            signin::SignedInState::kSignedIn);
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

}  // namespace
}  // namespace signin::test
