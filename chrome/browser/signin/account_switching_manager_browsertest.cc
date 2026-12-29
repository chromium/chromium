// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/account_switching_manager_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/test_account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/data_type.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/network_connection_change_simulator.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/base/network_change_notifier.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace signin {

namespace {

constexpr char kPrimaryEmail[] = "primary@gmail.com";
constexpr char kSecondaryEmail[] = "secondary@gmail.com";

void PersistSwitchingCandidate(PrefService* prefs, const GaiaId& gaia_id) {
  base::DictValue dict;
  dict.Set("gaia_id", gaia_id.ToString());
  prefs->SetDict(prefs::kAccountPreviewSwitchingPreference, std::move(dict));
}

class AccountSwitchingManagerDisabledBrowserTest : public InProcessBrowserTest {
 public:
  AccountSwitchingManagerDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(
        switches::kEnableAccountPreviewSwitchingAccount);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerDisabledBrowserTest,
                       NotCreatedWhenFeatureDisabled) {
  EXPECT_EQ(
      AccountSwitchingManagerFactory::GetForProfile(browser()->GetProfile()),
      nullptr);
}

class AccountSwitchingManagerBrowserTest : public InProcessBrowserTest {
 public:
  AccountSwitchingManagerBrowserTest() {
    feature_list_.InitWithFeatures(
        {switches::kEnableAccountPreviewData,
         switches::kEnableAccountPreviewSwitchingAccount},
        {});
  }
  ~AccountSwitchingManagerBrowserTest() override = default;

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    InProcessBrowserTest::SetUpBrowserContextKeyedServices(context);
    if (std::string_view(
            testing::UnitTest::GetInstance()->current_test_info()->name())
            .starts_with("PRE_")) {
      // Avoid real `AccountPreviewDataServiceImpl` observer-triggered fetches
      // during `PRE_` setup asynchronously clearing the persisted candidate
      // pref before restart.
      AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
          context,
          base::BindRepeating(
              [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                return std::make_unique<TestAccountPreviewDataService>();
              }));
    }
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    if (!std::string_view(
             testing::UnitTest::GetInstance()->current_test_info()->name())
             .starts_with("PRE_")) {
      // Install the interceptor before profile creation so cold-startup
      // `AccountPreviewDataServiceImpl::GetPreviewDataForAccount()` cache
      // warming and promo fetches are deterministically intercepted.
      url_loader_interceptor_ = std::make_unique<content::URLLoaderInterceptor>(
          base::BindRepeating([](content::URLLoaderInterceptor::RequestParams*
                                     params) {
            const GURL& url = params->url_request.url;
            if (url == GaiaUrls::GetInstance()->oauth2_token_url() ||
                url == GaiaUrls::GetInstance()->mtls_oauth2_token_url()) {
              content::URLLoaderInterceptor::WriteResponse(
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json\r\n\r\n",
                  R"({"access_token":"fake_token","expires_in":3600,)"
                  R"("token_type":"Bearer"})",
                  params->client.get());
              return true;
            }
            if (url == GaiaUrls::GetInstance()->oauth2_issue_token_url() ||
                url == GaiaUrls::GetInstance()->mtls_oauth2_issue_token_url()) {
              const std::string response = base::StrCat(
                  {R"({"issueAdvice":"auto","expiresIn":"3600",)"
                   R"("token":"fake_minted_token","grantedScopes":")",
                   GaiaConstants::kChromeSyncPreviewOAuth2Scope, R"("})"});
              content::URLLoaderInterceptor::WriteResponse(
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json\r\n\r\n",
                  response, params->client.get());
              return true;
            }
            if (url.path() == "/v1/dataTypes/-/dataTypesStatistics") {
              const std::string response = base::StrCat(
                  {R"({"dataTypeStatistics":[)", R"({"name":"dataTypes/)",
                   base::NumberToString(
                       syncer::GetSpecificsFieldNumberFromDataType(
                           syncer::PASSWORDS)),
                   R"(/dataTypeStatistics","count":"12"},)",
                   R"({"name":"dataTypes/)",
                   base::NumberToString(
                       syncer::GetSpecificsFieldNumberFromDataType(
                           syncer::BOOKMARKS)),
                   R"(/dataTypeStatistics","count":"34"},)",
                   R"({"name":"dataTypes/)",
                   base::NumberToString(
                       syncer::GetSpecificsFieldNumberFromDataType(
                           syncer::AUTOFILL)),
                   R"(/dataTypeStatistics","count":"5"}]})"});
              content::URLLoaderInterceptor::WriteResponse(
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json\r\n\r\n",
                  response, params->client.get());
              return true;
            }
            if (url.path() ==
                base::StrCat({"/v1/dataTypes/",
                              base::NumberToString(
                                  syncer::GetSpecificsFieldNumberFromDataType(
                                      syncer::DEVICE_INFO)),
                              "/entitiesPreviews"})) {
              content::URLLoaderInterceptor::WriteResponse(
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/json\r\n\r\n",
                  R"({"entitiesPreviews":[]})", params->client.get());
              return true;
            }
            return false;
          }));
    }
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    if (!std::string_view(
             testing::UnitTest::GetInstance()->current_test_info()->name())
             .starts_with("PRE_")) {
      // Simulate an online connection so
      // `WaitForNetworkCallbackHelperChrome::DelayNetworkCall()` does not park
      // `AccountPreviewDataServiceImpl`'s intercepted fetches in
      // network-isolated test environments.
      content::NetworkConnectionChangeSimulator().SetConnectionType(
          net::NetworkChangeNotifier::CONNECTION_ETHERNET);
    }
  }

  void TearDownOnMainThread() override {
    url_loader_interceptor_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  IdentityManager* GetIdentityManager() {
    return IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  }

  AccountSwitchingManager* GetAccountSwitchingManager() {
    return AccountSwitchingManagerFactory::GetForProfile(
        browser()->GetProfile());
  }

  // Configures an eligible primary + secondary consumer account pair persisted
  // to disk for cold-startup tests.
  AccountInfo SetupPersistedEligibleAccounts(bool persist_candidate) {
    IdentityManager* identity_manager = GetIdentityManager();
    signin::WaitForRefreshTokensLoaded(identity_manager);

    AccountInfo primary = signin::MakePrimaryAccountAvailable(
        identity_manager, kPrimaryEmail, ConsentLevel::kSignin);
    AccountInfo secondary =
        signin::MakeAccountAvailable(identity_manager, kSecondaryEmail);

    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    SigninPrefs(*prefs).SetChromeLastSigninTime(
        primary.GetGaiaId(),
        base::Time::Now() -
            AccountSwitchingManager::kPrimaryAccountSigninGracePeriod -
            base::Days(1));
    // Stamp last preview update as recent so `AccountPreviewDataServiceImpl`'s
    // periodic timer does not trigger a network refresh during startup.
    prefs->SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

    if (persist_candidate) {
      PersistSwitchingCandidate(prefs, secondary.GetGaiaId());
    }
    return secondary;
  }

 protected:
  base::HistogramTester histogram_tester_;

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<content::URLLoaderInterceptor> url_loader_interceptor_;
};

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerBrowserTest,
                       PRE_ColdStartupTriggersPromoOnce) {
  SetupPersistedEligibleAccounts(/*persist_candidate=*/true);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerBrowserTest,
                       ColdStartupTriggersPromoOnce) {
  // Wait for the cold-startup bubble before calling `GetForProfile()` to verify
  // `AccountSwitchingManager` was instantiated automatically with the profile.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return SigninViewController::From(browser())->ShowsOrHasPendingBubble() &&
           histogram_tester_.GetBucketCount(
               "Signin.AccountSwitchingPromo.ShownCount", 1) == 1;
  }));
  histogram_tester_.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShownCount", 1, 1);

  AccountSwitchingManager* manager = GetAccountSwitchingManager();
  ASSERT_NE(manager, nullptr);
  EXPECT_TRUE(manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(manager->IsPromoActiveForTesting());

  // Dismiss the active promo and open a second normal browser window; the
  // cold-startup trigger must not fire a second time in the same session.
  SigninViewController::From(browser())->CloseBubbleSignin();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !manager->IsPromoActiveForTesting(); }));
  histogram_tester_.ExpectUniqueSample("Signin.AccountSwitchingPromo.Result",
                                       AccountSwitchingPromoResult::kIgnored,
                                       1);

  CreateBrowser(browser()->GetProfile());
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(manager->IsPromoActiveForTesting());
}

IN_PROC_BROWSER_TEST_F(
    AccountSwitchingManagerBrowserTest,
    PRE_PRE_ColdStartupShowsOnNextStartupAfterCandidatePersisted) {
  SetupPersistedEligibleAccounts(/*persist_candidate=*/false);
}

IN_PROC_BROWSER_TEST_F(
    AccountSwitchingManagerBrowserTest,
    PRE_ColdStartupShowsOnNextStartupAfterCandidatePersisted) {
  AccountSwitchingManager* manager = GetAccountSwitchingManager();
  ASSERT_NE(manager, nullptr);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return manager->HasCompletedStartupEvaluationForTesting(); }));
  EXPECT_FALSE(manager->IsPromoActiveForTesting());
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());

  // Persisting a switching candidate mid-session does not trigger the promo
  // until the next startup.
  AccountInfo secondary =
      GetIdentityManager()->FindExtendedAccountInfoByEmailAddress(
          kSecondaryEmail);
  ASSERT_FALSE(secondary.IsEmpty());
  PersistSwitchingCandidate(browser()->GetProfile()->GetPrefs(),
                            secondary.GetGaiaId());
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(manager->IsPromoActiveForTesting());
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerBrowserTest,
                       ColdStartupShowsOnNextStartupAfterCandidatePersisted) {
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return SigninViewController::From(browser())->ShowsOrHasPendingBubble();
  }));
  EXPECT_TRUE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
}

// Holds the cold-startup timer at a long test delay so competing-UI tests can
// reliably set up UI and refresh tokens before firing startup evaluation.
class AccountSwitchingManagerCompetingUiBrowserTest
    : public AccountSwitchingManagerBrowserTest {
 private:
  base::AutoReset<std::optional<base::TimeDelta>> startup_delay_override_{
      AccountSwitchingManager::SetStartupEvaluationDelayForTesting(
          base::Days(1))};
};

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerCompetingUiBrowserTest,
                       PRE_DoesNotOverlapActiveToast) {
  SetupPersistedEligibleAccounts(/*persist_candidate=*/true);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerCompetingUiBrowserTest,
                       DoesNotOverlapActiveToast) {
  signin::WaitForRefreshTokensLoaded(GetIdentityManager());
  AccountSwitchingManager* manager = GetAccountSwitchingManager();
  ASSERT_NE(manager, nullptr);

  ToastController* toast_controller = ToastController::From(browser());
  ASSERT_NE(toast_controller, nullptr);
  ASSERT_TRUE(toast_controller->MaybeShowToast(
      ToastParams(ToastId::kDiceUserMigrated)));
  ASSERT_TRUE(toast_controller->IsShowingToast());

  manager->TriggerStartupEvaluationForTesting();
  EXPECT_TRUE(manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(manager->CanShowPromoForTesting());
  EXPECT_FALSE(manager->IsPromoActiveForTesting());
  histogram_tester_.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedCompetingUi, 1);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerCompetingUiBrowserTest,
                       PRE_DoesNotOverlapModalSigninDialog) {
  SetupPersistedEligibleAccounts(/*persist_candidate=*/true);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerCompetingUiBrowserTest,
                       DoesNotOverlapModalSigninDialog) {
  signin::WaitForRefreshTokensLoaded(GetIdentityManager());
  AccountSwitchingManager* manager = GetAccountSwitchingManager();
  ASSERT_NE(manager, nullptr);

  SigninViewController* controller = SigninViewController::From(browser());
  ASSERT_NE(controller, nullptr);
  controller->ShowModalProfileCustomizationDialog(
      ProfileCustomizationStyle::kEditProfile);
  ASSERT_TRUE(controller->ShowsModalDialog());

  manager->TriggerStartupEvaluationForTesting();
  EXPECT_TRUE(manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(manager->CanShowPromoForTesting());
  EXPECT_FALSE(manager->IsPromoActiveForTesting());
  histogram_tester_.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedCompetingUi, 1);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerCompetingUiBrowserTest,
                       PRE_DoesNotOverlapAvatarExplicitState) {
  SetupPersistedEligibleAccounts(/*persist_candidate=*/true);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingManagerCompetingUiBrowserTest,
                       DoesNotOverlapAvatarExplicitState) {
  signin::WaitForRefreshTokensLoaded(GetIdentityManager());
  AccountSwitchingManager* manager = GetAccountSwitchingManager();
  ASSERT_NE(manager, nullptr);

  ToolbarButtonProvider* provider = ToolbarButtonProvider::From(browser());
  ASSERT_NE(provider, nullptr);
  AvatarToolbarButtonInterface* avatar_button =
      provider->GetAvatarToolbarButtonInterface();
  ASSERT_NE(avatar_button, nullptr);
  base::ScopedClosureRunner clear_state = avatar_button->SetExplicitButtonState(
      u"Other promo", /*accessibility_label=*/std::nullopt,
      /*explicit_action=*/std::nullopt);

  manager->TriggerStartupEvaluationForTesting();
  EXPECT_TRUE(manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(manager->CanShowPromoForTesting());
  EXPECT_FALSE(manager->IsPromoActiveForTesting());
  histogram_tester_.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedCompetingUi, 1);
}

}  // namespace

}  // namespace signin
