// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/profiles/signin_intercept_first_run_experience_dialog.h"

#include <string_view>

#include "base/command_line.h"
#include "base/containers/enum_set.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service_factory.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/themes/theme_syncable_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/profiles/signin_intercept_first_run_experience_options.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/toolbar/avatar_toolbar_iph_controller.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin/history_sync_optin_ui.h"
#include "chrome/browser/ui/webui/signin/login_ui_test_utils.h"
#include "chrome/browser/ui/webui/signin/profile_customization_handler.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/enterprise/browser/enterprise_switches.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/sync/test/test_sync_service.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "google_apis/gaia/core_account_id.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom.h"
#include "url/gurl.h"

namespace {

// Sync might use email address as an heuristic to determine whether an account
// might be managed.
const char kConsumerEmail[] = "test@example.com";
const char kEnterpriseEmail[] = "test@managed.com";

std::unique_ptr<KeyedService> CreateTestSyncService(content::BrowserContext*) {
  return std::make_unique<syncer::TestSyncService>();
}

}  // namespace

// Browser tests for SigninInterceptFirstRunExperienceDialog.
using TestBase = InteractiveFeaturePromoTestMixin<SigninBrowserTestBase>;

class SigninInterceptFirstRunExperienceDialogBrowserTestBase : public TestBase {
 public:
  using DialogEvent = SigninInterceptFirstRunExperienceDialog::DialogEvent;
  using DialogEventSet =
      base::EnumSet<DialogEvent, DialogEvent::kStart, DialogEvent::kMaxValue>;

  SigninInterceptFirstRunExperienceDialogBrowserTestBase()
      : TestBase(UseDefaultTrackerAllowingPromos(
                     {feature_engagement::kIPHProfileSwitchFeature},
                     TrackerInitializationMode::kDoNotWait),
                 ClockMode::kUseTestClock,
                 InitialSessionState::kOutsideGracePeriod,
                 /*use_main_profile=*/true),
        scoped_iph_delay_(
            AvatarToolbarIphController::
                SetScopedIPHMinDelayAfterCreationForTesting(base::Seconds(0))) {
  }

  ~SigninInterceptFirstRunExperienceDialogBrowserTestBase() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    TestBase::SetUpInProcessBrowserTestFixture();

#if !BUILDFLAG(IS_CHROMEOS)
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kEnableChromeBrowserCloudManagement);
#endif
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    TestBase::OnWillCreateBrowserContextServices(context);

    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateTestSyncService));
    policy::UserPolicySigninServiceFactory::GetInstance()->SetTestingFactory(
        context,
        GetEmail() == kEnterpriseEmail
            ? base::BindRepeating(
                  &policy::FakeUserPolicySigninService::BuildForEnterprise)
            : base::BindRepeating(&policy::FakeUserPolicySigninService::Build));
  }

  void SetUpOnMainThread() override {
    TestBase::SetUpOnMainThread();
    identity_test_env()->SetAutomaticIssueOfAccessTokens(true);
    SetUpNavigationObservers();
  }

  void SetUpNavigationObservers() {
    history_sync_observer_ =
        std::make_unique<content::TestNavigationObserver>(kHistorySyncUrl);
    profile_customization_observer_ =
        std::make_unique<content::TestNavigationObserver>(
            kProfileCustomizationUrl);
  }

  // Returns true if the profile switch IPH has been shown.
  bool ProfileSwitchPromoHasBeenShown() {
    return RunTestSequence(
        WaitForPromo(feature_engagement::kIPHProfileSwitchFeature));
  }

  void UpdateChromePolicy(const policy::PolicyMap& policy) {
    policy_provider_.UpdateChromePolicy(policy);
  }

  void SignIn(bool update_extended_account_info = true,
              bool disable_history_sync = true) {
    account_id_ = identity_test_env()
                      ->MakePrimaryAccountAvailable(
                          GetEmail(), signin::ConsentLevel::kSignin)
                      .GetAccountId();
    EXPECT_EQ(
        identity_manager()->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
        account_id());
    // In the testing framework by default all data types are enabled for
    // syncing, unless we explicitly disable them.
    ASSERT_TRUE(sync_service()->GetUserSettings()->IsSyncEverythingEnabled());
    // Disable history, tabs and tab groups syncing so that the history sync
    // optin screen is offered, if all the necessary conditions are met.
    if (disable_history_sync) {
      DisableHistorySync();
    }
    if (update_extended_account_info) {
      UpdateExtendedAccountInfo();
    }
  }

  void ExpectAndApproveHistorySyncOptinDialog() {
    history_sync_observer_->Wait();
    EXPECT_EQ(
        dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
        kHistorySyncUrl);

    EXPECT_TRUE(login_ui_test_utils::ConfirmHistorySyncOptinDialog(
        browser(), login_ui_test_utils::kSyncConfirmationDialogTimeout, false));

    ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);
    // The dialog still shows the history sync opt-in while waiting for the
    // synced theme to be applied.
    EXPECT_TRUE(controller()->ShowsModalDialog());
    EXPECT_EQ(
        dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
        kHistorySyncUrl);
  }

  void SimulateProfileCustomizationDoneButtonClicked() {
    dialog()->ProfileCustomizationCloseOnCompletion(
        ProfileCustomizationHandler::CustomizationResult::kDone);
  }

  void SimulateProfileCustomizationSkipButtonClicked() {
    dialog()->ProfileCustomizationCloseOnCompletion(
        ProfileCustomizationHandler::CustomizationResult::kSkip);
  }

  void ExpectRecordedEvents(
      DialogEventSet events,
      std::string_view histogram_name = "Signin.Intercept.FRE.Event") {
    std::vector<base::Bucket> expected_buckets;
    for (DialogEvent event : events) {
      expected_buckets.emplace_back(static_cast<int>(event), 1);
    }
    EXPECT_THAT(histogram_tester_.GetAllSamples(histogram_name),
                ::testing::ContainerEq(expected_buckets));
  }

 protected:
  // `kSignin` consent level means that Sync should be disabled.
  void ExpectPrimaryAccountWithExactConsentLevel(
      signin::ConsentLevel consent_level) {
    EXPECT_EQ(
        identity_manager()->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
        account_id());
    EXPECT_EQ(consent_level,
              signin::GetPrimaryAccountConsentLevel(identity_manager()));
  }

  syncer::TestSyncService* sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(GetProfile()));
  }

  ThemeService* theme_service() {
    return ThemeServiceFactory::GetForProfile(GetProfile());
  }

  SigninViewController* controller() {
    return SigninViewController::From(browser());
  }

  SigninInterceptFirstRunExperienceDialog* dialog() {
    return static_cast<SigninInterceptFirstRunExperienceDialog*>(
        controller()->GetModalDialogForTesting());
  }

  CoreAccountId account_id() { return account_id_; }

  void DisableHistorySync() {
    sync_service()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kHistory, false);
    sync_service()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kTabs, false);
    sync_service()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kSavedTabGroups, false);
  }

  virtual std::string GetEmail() = 0;

  void UpdateExtendedAccountInfo() {
    AccountInfo account_info =
        identity_manager()->FindExtendedAccountInfoByAccountId(account_id());
    std::string hosted_domain =
        GetEmail() == kEnterpriseEmail ? "managed.com" : "";
    account_info = AccountInfo::Builder(account_info)
                       .SetFullName("fullname")
                       .SetGivenName("givenname")
                       .SetLocale("en")
                       .SetAvatarUrl("https://example.com")
                       .SetHostedDomain(hosted_domain)
                       .Build();
    identity_test_env()->UpdateAccountInfoForAccount(account_info);
  }

 protected:
  const GURL kHistorySyncUrl =
      HistorySyncOptinUI::AppendHistorySyncOptinQueryParams(
          GURL("chrome://history-sync-optin"),
          HistorySyncOptinLaunchContext::kModal);
  const GURL kProfileCustomizationUrl = AppendProfileCustomizationQueryParams(
      GURL("chrome://profile-customization"),
      ProfileCustomizationStyle::kSignedInProfileCreation);

  std::unique_ptr<content::TestNavigationObserver> history_sync_observer_;
  std::unique_ptr<content::TestNavigationObserver>
      profile_customization_observer_;

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  // Needed for profile switch IPH testing.
  base::AutoReset<base::TimeDelta> scoped_iph_delay_;
  base::HistogramTester histogram_tester_;

  CoreAccountId account_id_;
};

class SigninInterceptFirstRunExperienceDialogBrowserTest
    : public SigninInterceptFirstRunExperienceDialogBrowserTestBase,
      public ::testing::WithParamInterface<std::string> {
 public:
  std::string GetEmail() override { return GetParam(); }
};

class SigninInterceptFirstRunExperienceDialogEnterpriseUserBrowserTest
    : public SigninInterceptFirstRunExperienceDialogBrowserTestBase {
 public:
  std::string GetEmail() override { return kEnterpriseEmail; }
};

// Shows and closes the fre dialog.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       ShowAndCloseDialog) {
  SignIn();
  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());
  controller()->CloseModalSignin();
  EXPECT_FALSE(controller()->ShowsModalDialog());
}

// Goes through all steps of the fre dialog. The user enables history sync.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       AcceptSync) {
  SignIn();
  history_sync_observer_->StartWatchingNewWebContents();
  profile_customization_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);

  ExpectAndApproveHistorySyncOptinDialog();

  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());

  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowHistorySyncOptinScreen,
                        DialogEvent::kHistorySyncOptinAccept,
                        DialogEvent::kShowProfileCustomization,
                        DialogEvent::kProfileCustomizationClickDone});
}

// Goes through all steps of the fre dialog in the case that the history sync
// optin dialog is not offered (e.g. because the user is already opted in).
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       HistorySyncOptinDialogNotOffered) {
  // Setting `disable_history_sync` to false means that all the syncable
  // data types are enabled by default, as if the user had already opted in.
  SignIn(/*update_extended_account_info=*/true,
         /*disable_history_sync=*/false);

  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);
  profile_customization_observer_->StartWatchingNewWebContents();

  // History sync screen is skipped.
  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);
  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);
  // Sync consent should not be granted since the user hasn't seen any consent
  // UI.
  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());
}

// TODO(crbug.com/418143300): Add a test case for the history sync optin screen
// for managed users with a delayed execution of the management handling
// callback to ensure the history sync optin is eventually shown.

// Goes through all steps of the fre dialog and skips profile customization.
// The user enables history sync.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       AcceptSyncSkipCustomization) {
  SignIn();
  history_sync_observer_->StartWatchingNewWebContents();
  profile_customization_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());

  ExpectAndApproveHistorySyncOptinDialog();

  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);

  SimulateProfileCustomizationSkipButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());

  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowHistorySyncOptinScreen,
                        DialogEvent::kHistorySyncOptinAccept,
                        DialogEvent::kShowProfileCustomization,
                        DialogEvent::kProfileCustomizationClickSkip});
  // TODO(crbug.com/40209493): test that the Skip button undoes the
  // changes in the theme color and the profile name.
}

// The user enables history sync and has a synced extension theme. Tests that
// the dialog waits on the history sync opt-in page until the extension theme is
// applied.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       AcceptSyncExtensionTheme) {
  SignIn();

  history_sync_observer_->StartWatchingNewWebContents();
  profile_customization_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());

  ExpectAndApproveHistorySyncOptinDialog();

  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kWaitingForExtensionInstallation);

  EXPECT_TRUE(controller()->ShowsModalDialog());
  // The dialog still shows the history sync opt-in while waiting for the
  // extension theme to be downloaded and applied.
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kHistorySyncUrl);

  // Trigger a new theme being applied. Use an autogenerated theme instead of an
  // extension theme because it's easier to trigger and doesn't make any
  // difference for this test.
  theme_service()->BuildAutogeneratedThemeFromColor(SK_ColorGREEN);
  theme_service()
      ->GetThemeSyncableService()
      ->NotifyOnSyncStartedForTesting(  // why the former is not enough to
                                        // trigger the update?
          ThemeSyncableService::ThemeSyncState::kApplied);

  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());
}

// Tests that the profile customization is not shown when the account has a
// custom passphrase.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       AcceptSyncCustomPassphrase) {
  SignIn();
  history_sync_observer_->StartWatchingNewWebContents();
  profile_customization_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());

  // Note: For this test case it does not matter whether we accept or reject
  // this dialog.
  ExpectAndApproveHistorySyncOptinDialog();
  sync_service()->SetPassphraseRequired();
  sync_service()->FireStateChanged();
  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !controller()->ShowsModalDialog(); }));
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());

  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowHistorySyncOptinScreen,
                        DialogEvent::kHistorySyncOptinAccept});
}

// Goes through all steps of the fre dialog. The user declines history sync.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       DeclineSync) {
  SignIn();
  history_sync_observer_->StartWatchingNewWebContents();
  profile_customization_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());

  history_sync_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kHistorySyncUrl);
  EXPECT_TRUE(login_ui_test_utils::RejectHistorySyncOptinDialog(
      browser(), login_ui_test_utils::kSyncConfirmationDialogTimeout, false));

  // Declining the history sync screen has no impact on theme syncing.
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);
  EXPECT_TRUE(controller()->ShowsModalDialog());
  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());

  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowHistorySyncOptinScreen,
                        DialogEvent::kHistorySyncOptinReject,
                        DialogEvent::kShowProfileCustomization,
                        DialogEvent::kProfileCustomizationClickDone});
}

// Tests the case when the account has a profile color policy. Tests that the
// FRE dialog skips the profile customization step.
IN_PROC_BROWSER_TEST_F(
    SigninInterceptFirstRunExperienceDialogEnterpriseUserBrowserTest,
    ProfileColorPolicy) {
  // We set the mocked policies before the user is signed-in and the extended
  // account info fetching triggers the management handling flow (policy
  // registration & fetching).
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kBrowserThemeColor,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value("#000000"),
                 /*external_data_fetcher=*/nullptr);
  UpdateChromePolicy(policy_map);

  SignIn();
  history_sync_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());

  ExpectAndApproveHistorySyncOptinDialog();

  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !controller()->ShowsModalDialog(); }));
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());

  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowHistorySyncOptinScreen,
                        DialogEvent::kHistorySyncOptinAccept});
}

// Tests the case when sync is disabled by policy. The fre dialog skips history
// sync opt-in and starts with the profile customization UI.
IN_PROC_BROWSER_TEST_F(
    SigninInterceptFirstRunExperienceDialogEnterpriseUserBrowserTest,
    SyncDisabled) {
  SignIn();
  sync_service()->SetAllowedByEnterprisePolicy(false);
  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);
  profile_customization_observer_->StartWatchingNewWebContents();

  // History sync opt-in is skipped.
  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);
  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);
  // Sync consent should not be granted since the user hasn't seen any consent
  // UI.
  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());

  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowProfileCustomization,
                        DialogEvent::kProfileCustomizationClickDone});
}

// Tests the case when the user went through the forced intercept dialog. The
// FRE dialog should skip the history sync opt-in.
IN_PROC_BROWSER_TEST_F(
    SigninInterceptFirstRunExperienceDialogEnterpriseUserBrowserTest,
    ForcedIntercept) {
  SignIn();
  profile_customization_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience,
      {.is_forced_intercept = true});
  EXPECT_TRUE(controller()->ShowsModalDialog());

  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  profile_customization_observer_->Wait();

  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());
  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowProfileCustomization,
                        DialogEvent::kProfileCustomizationClickDone});
}

// Tests the case when promotional tabs are disabled by policy. The FRE dialog
// should skip the history sync opt-in.
IN_PROC_BROWSER_TEST_F(
    SigninInterceptFirstRunExperienceDialogEnterpriseUserBrowserTest,
    PromotionalTabsDisabled) {
  // We set the mocked policies before the user is signed-in and the extended
  // account info fetching triggers the management handling flow (policy
  // registration & fetching).
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kPromotionalTabsEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(false),
                 /*external_data_fetcher=*/nullptr);
  UpdateChromePolicy(policy_map);

  SignIn();
  profile_customization_observer_->StartWatchingNewWebContents();

  // History sync opt-in is skipped.
  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_TRUE(controller()->ShowsModalDialog());
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);
  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);
  // Sync consent should not be granted since the user hasn't seen any consent
  // UI.
  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());
  ExpectRecordedEvents({DialogEvent::kStart,
                        DialogEvent::kShowProfileCustomization,
                        DialogEvent::kProfileCustomizationClickDone});
}

// Tests the case when the user went through the forced intercept dialog and the
// account has a profile color policy. Tests that the FRE dialog exits
// immediately and displays the profile switch IPH.
IN_PROC_BROWSER_TEST_F(
    SigninInterceptFirstRunExperienceDialogEnterpriseUserBrowserTest,
    ForcedIntercept_ProfileColorPolicy) {
  // We set the mocked policies before the user is signed-in and the extended
  // account info fetching triggers the management handling flow (policy
  // registration & fetching).
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kBrowserThemeColor,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value("#000000"),
                 /*external_data_fetcher=*/nullptr);
  UpdateChromePolicy(policy_map);

  SignIn();
  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience,
      {.is_forced_intercept = true});

  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !controller()->ShowsModalDialog(); }));

  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);
  EXPECT_TRUE(ProfileSwitchPromoHasBeenShown());
  ExpectRecordedEvents({DialogEvent::kStart});
}

// Skips profile customization and preserves the synced theme when
// `skip_profile_customization_if_synced_theme` is enabled and a synced user
// color is applied.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       SkipCustomizationWhenSyncedThemeExists) {
  SignIn();
  history_sync_observer_->StartWatchingNewWebContents();

  bool dialog_closed_when_callback_ran = false;
  base::test::TestFuture<void> close_future;
  SigninInterceptFirstRunExperienceOptions options;
  options.skip_profile_customization_if_synced_theme = true;
  options.default_profile_color = SK_ColorBLUE;
  options.show_profile_switch_iph = false;

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(), signin_metrics::AccessPoint::kAccountSwitchingPromo,
      options, base::BindLambdaForTesting([&]() {
        dialog_closed_when_callback_ran = !controller()->ShowsModalDialog();
        close_future.SetValue();
      }));
  EXPECT_TRUE(controller()->ShowsModalDialog());

  ExpectAndApproveHistorySyncOptinDialog();

  theme_service()->SetUserColorAndBrowserColorVariant(
      SK_ColorRED, ui::mojom::BrowserColorVariant::kTonalSpot);
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  EXPECT_TRUE(close_future.Wait());
  EXPECT_TRUE(dialog_closed_when_callback_ran);
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_EQ(theme_service()->GetUserColor(), SK_ColorRED);
  auto* user_ed = BrowserUserEducationInterface::From(browser());
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHProfileSwitchFeature));
  EXPECT_FALSE(user_ed->IsFeaturePromoQueued(
      feature_engagement::kIPHProfileSwitchFeature));

  // Account switching emits its own FRE histogram instead of
  // `Signin.Intercept.FRE.Event`.
  ExpectRecordedEvents({});
  ExpectRecordedEvents(
      {DialogEvent::kStart, DialogEvent::kShowHistorySyncOptinScreen,
       DialogEvent::kHistorySyncOptinAccept},
      "Signin.AccountSwitchingPromo.FRE.Event");
}

// Applies `default_profile_color` and shows profile customization when
// `skip_profile_customization_if_synced_theme` is enabled and the account has
// no synced theme.
IN_PROC_BROWSER_TEST_P(SigninInterceptFirstRunExperienceDialogBrowserTest,
                       ShowCustomizationAndApplyDefaultColorWhenNoSyncedTheme) {
  SignIn();
  history_sync_observer_->StartWatchingNewWebContents();
  profile_customization_observer_->StartWatchingNewWebContents();

  bool dialog_closed_when_callback_ran = false;
  base::test::TestFuture<void> close_future;
  SigninInterceptFirstRunExperienceOptions options;
  options.skip_profile_customization_if_synced_theme = true;
  options.default_profile_color = SK_ColorBLUE;
  options.show_profile_switch_iph = false;

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(), signin_metrics::AccessPoint::kAccountSwitchingPromo,
      options, base::BindLambdaForTesting([&]() {
        dialog_closed_when_callback_ran = !controller()->ShowsModalDialog();
        close_future.SetValue();
      }));
  EXPECT_TRUE(controller()->ShowsModalDialog());

  ExpectAndApproveHistorySyncOptinDialog();

  // No remote theme exists (`kFailed`), leaving the profile on the default
  // theme until `default_profile_color` is applied.
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kFailed);

  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);
  EXPECT_EQ(theme_service()->GetUserColor(), SK_ColorBLUE);
  EXPECT_FALSE(close_future.IsReady());

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_TRUE(close_future.Wait());
  EXPECT_TRUE(dialog_closed_when_callback_ran);
  EXPECT_FALSE(controller()->ShowsModalDialog());
  auto* user_ed = BrowserUserEducationInterface::From(browser());
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHProfileSwitchFeature));
  EXPECT_FALSE(user_ed->IsFeaturePromoQueued(
      feature_engagement::kIPHProfileSwitchFeature));

  ExpectRecordedEvents({});
  ExpectRecordedEvents(
      {DialogEvent::kStart, DialogEvent::kShowHistorySyncOptinScreen,
       DialogEvent::kHistorySyncOptinAccept,
       DialogEvent::kShowProfileCustomization,
       DialogEvent::kProfileCustomizationClickDone},
      "Signin.AccountSwitchingPromo.FRE.Event");
}

// Skips both History Sync opt-in and Profile Customization when
// `skip_history_sync_optin` and `skip_profile_customization_if_synced_theme`
// are enabled and the account has a synced grayscale theme.
// TODO(crbug.com/593593899): Re-enable once flaky teardown crash is fixed.
IN_PROC_BROWSER_TEST_P(
    SigninInterceptFirstRunExperienceDialogBrowserTest,
    DISABLED_SkipHistorySyncOptinAndSkipCustomizationWhenSyncedThemeExists) {
  SignIn();

  bool dialog_closed_when_callback_ran = false;
  base::test::TestFuture<void> close_future;
  SigninInterceptFirstRunExperienceOptions options;
  options.skip_history_sync_optin = true;
  options.skip_profile_customization_if_synced_theme = true;
  options.default_profile_color = SK_ColorBLUE;
  options.show_profile_switch_iph = false;

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(), signin_metrics::AccessPoint::kAccountSwitchingPromo,
      options, base::BindLambdaForTesting([&]() {
        dialog_closed_when_callback_ran = !controller()->ShowsModalDialog();
        close_future.SetValue();
      }));
  EXPECT_TRUE(controller()->ShowsModalDialog());

  theme_service()->SetIsGrayscale(true);
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  // The dialog closes synchronously, while `on_close_callback` is posted
  // asynchronously to avoid re-entrancy inside `CloseModalSignin()`/`Show()`.
  EXPECT_FALSE(controller()->ShowsModalDialog());
  EXPECT_FALSE(close_future.IsReady());
  EXPECT_TRUE(close_future.Wait());
  EXPECT_TRUE(dialog_closed_when_callback_ran);
  EXPECT_TRUE(theme_service()->GetIsGrayscale());
  EXPECT_EQ(theme_service()->GetUserColor(), std::nullopt);
  auto* user_ed = BrowserUserEducationInterface::From(browser());
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHProfileSwitchFeature));
  EXPECT_FALSE(user_ed->IsFeaturePromoQueued(
      feature_engagement::kIPHProfileSwitchFeature));
  ExpectRecordedEvents({});
  ExpectRecordedEvents({DialogEvent::kStart},
                       "Signin.AccountSwitchingPromo.FRE.Event");
}

// Skips History Sync opt-in and proceeds directly to Profile Customization when
// `skip_history_sync_optin` is enabled and the account has no synced theme.
IN_PROC_BROWSER_TEST_P(
    SigninInterceptFirstRunExperienceDialogBrowserTest,
    SkipHistorySyncOptinAndShowCustomizationWhenNoSyncedTheme) {
  SignIn();
  profile_customization_observer_->StartWatchingNewWebContents();

  base::test::TestFuture<void> close_future;
  SigninInterceptFirstRunExperienceOptions options;
  options.skip_history_sync_optin = true;
  options.skip_profile_customization_if_synced_theme = true;
  options.default_profile_color = SK_ColorBLUE;
  options.show_profile_switch_iph = false;

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(), signin_metrics::AccessPoint::kAccountSwitchingPromo,
      options, close_future.GetCallback());
  EXPECT_TRUE(controller()->ShowsModalDialog());

  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kFailed);

  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);
  EXPECT_EQ(theme_service()->GetUserColor(), SK_ColorBLUE);

  // Exercise the actual WebUI Done callback (and `show_profile_switch_iph`
  // wiring on the `CreateProfileCustomizationDelegate()` path).
  EXPECT_TRUE(
      login_ui_test_utils::CompleteProfileCustomizationDialog(browser()));
  EXPECT_TRUE(close_future.Wait());
  EXPECT_FALSE(controller()->ShowsModalDialog());
  auto* user_ed = BrowserUserEducationInterface::From(browser());
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHProfileSwitchFeature));
  EXPECT_FALSE(user_ed->IsFeaturePromoQueued(
      feature_engagement::kIPHProfileSwitchFeature));
  ExpectRecordedEvents({});
  ExpectRecordedEvents(
      {DialogEvent::kStart, DialogEvent::kShowProfileCustomization,
       DialogEvent::kProfileCustomizationClickDone},
      "Signin.AccountSwitchingPromo.FRE.Event");
}

// Keeps the synced custom theme instead of overwriting it with
// `default_profile_color` when `skip_profile_customization_if_synced_theme` is
// disabled.
IN_PROC_BROWSER_TEST_P(
    SigninInterceptFirstRunExperienceDialogBrowserTest,
    ShowCustomizationWithoutOverwritingSyncedThemeWithDefaultColor) {
  SignIn();
  profile_customization_observer_->StartWatchingNewWebContents();

  base::test::TestFuture<void> close_future;
  SigninInterceptFirstRunExperienceOptions options;
  options.skip_history_sync_optin = true;
  options.skip_profile_customization_if_synced_theme = false;
  options.default_profile_color = SK_ColorBLUE;
  options.show_profile_switch_iph = false;

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(), signin_metrics::AccessPoint::kAccountSwitchingPromo,
      options, close_future.GetCallback());
  EXPECT_TRUE(controller()->ShowsModalDialog());

  theme_service()->SetUserColorAndBrowserColorVariant(
      SK_ColorRED, ui::mojom::BrowserColorVariant::kTonalSpot);
  theme_service()->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  profile_customization_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kProfileCustomizationUrl);
  EXPECT_EQ(theme_service()->GetUserColor(), SK_ColorRED);

  SimulateProfileCustomizationDoneButtonClicked();
  EXPECT_TRUE(close_future.Wait());
  EXPECT_FALSE(controller()->ShowsModalDialog());
  ExpectRecordedEvents({});
  ExpectRecordedEvents(
      {DialogEvent::kStart, DialogEvent::kShowProfileCustomization,
       DialogEvent::kProfileCustomizationClickDone},
      "Signin.AccountSwitchingPromo.FRE.Event");
}

INSTANTIATE_TEST_SUITE_P(All,
                         SigninInterceptFirstRunExperienceDialogBrowserTest,
                         ::testing::Values(kConsumerEmail, kEnterpriseEmail),
                         [](const auto& info) {
                           return info.param == kConsumerEmail
                                      ? "ForConsumer"
                                      : "ForEnterprise";
                         });

class
    SigninInterceptFirstRunExperienceDialogEnterpriseManagementHandlingBrowserTest
    : public SigninInterceptFirstRunExperienceDialogEnterpriseUserBrowserTest,
      public ::testing::WithParamInterface</*with_policies=*/bool> {
 public:
  SigninInterceptFirstRunExperienceDialogEnterpriseManagementHandlingBrowserTest() {
    if (GetParam()) {
      // Set a policy not affecting the interception dialog's flow.
      policy::PolicyMap policy_map;
      policy_map.Set(policy::key::kCloudReportingEnabled,
                     policy::POLICY_LEVEL_MANDATORY,
                     policy::POLICY_SCOPE_MACHINE, policy::POLICY_SOURCE_CLOUD,
                     base::Value(true), nullptr);
      UpdateChromePolicy(policy_map);
    }
  }
};

// Tests that management is accepted for managed users, without any action from
// the user, once the dialog is shown.
IN_PROC_BROWSER_TEST_P(
    SigninInterceptFirstRunExperienceDialogEnterpriseManagementHandlingBrowserTest,
    ManagementIsAutoAccepted) {
  SignIn(/*update_extended_account_info=*/false);
  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);
  history_sync_observer_->StartWatchingNewWebContents();

  controller()->ShowModalInterceptFirstRunExperienceDialog(
      account_id(),
      signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);

  EXPECT_TRUE(controller()->ShowsModalDialog());
  // Management handling requires the extended account info being available.
  // Trigger the update after the dialog is already created.
  UpdateExtendedAccountInfo();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return enterprise_util::UserAcceptedAccountManagement(GetProfile());
  }));
  policy::FakeUserPolicySigninService* fake_policy_service =
      static_cast<policy::FakeUserPolicySigninService*>(
          policy::UserPolicySigninServiceFactory::GetForProfile(GetProfile()));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return fake_policy_service->policy_fetched(); }));
  ExpectPrimaryAccountWithExactConsentLevel(signin::ConsentLevel::kSignin);

  // Ensures that the history sync screen is shown.
  history_sync_observer_->Wait();
  EXPECT_EQ(
      dialog()->GetModalDialogWebContentsForTesting()->GetLastCommittedURL(),
      kHistorySyncUrl);

  // Keep the dialog open to ensure the browser's teardown happens smoothly when
  // a dialog is showing.
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SigninInterceptFirstRunExperienceDialogEnterpriseManagementHandlingBrowserTest,
    ::testing::Bool(),
    [](const auto& info) {
      return info.param ? "WithPolicies" : "NoPolicies";
    });
