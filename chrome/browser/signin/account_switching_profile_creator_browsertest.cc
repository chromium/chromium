// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_profile_creator.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_attributes_storage_observer.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/themes/theme_syncable_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/webui/signin/login_ui_test_utils.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/base/command_line_switches.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom.h"
#include "url/gurl.h"

namespace signin {

namespace {

constexpr char kPrimaryEmail[] = "alice@example.com";
constexpr char kCandidateEmail[] = "bob@example.com";

constexpr char kMultiloginSuccessResponse[] =
    R"()]}'
       {
         "status": "OK",
         "cookies":[
           {
             "name":"SID",
             "value":"SID_value",
             "domain":".google.com",
             "path":"/",
             "isSecure":true,
             "isHttpOnly":false,
             "priority":"HIGH",
             "maxAge":63070000
           }
         ]
       }
      )";

std::unique_ptr<KeyedService> CreateTestSyncService(
    content::BrowserContext* context) {
  auto sync_service = std::make_unique<syncer::TestSyncService>();
  // Disable History/Tabs sync by default so History Sync opt-in would be
  // eligible if it were not skipped.
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, {syncer::UserSelectableType::kBookmarks,
                                  syncer::UserSelectableType::kPasswords,
                                  syncer::UserSelectableType::kPreferences,
                                  syncer::UserSelectableType::kThemes});
  return sync_service;
}

class MockProfileAttributesStorageObserver
    : public ProfileAttributesStorageObserver {
 public:
  MOCK_METHOD(void, OnProfilesOrderChanged, (), (override));
};

std::vector<base::FilePath> GetProfilePaths(
    const std::vector<ProfileAttributesEntry*>& entries) {
  std::vector<base::FilePath> paths;
  paths.reserve(entries.size());
  for (const ProfileAttributesEntry* entry : entries) {
    paths.push_back(entry->GetPath());
  }
  return paths;
}

}  // namespace

class AccountSwitchingProfileCreatorBrowserTest : public SigninBrowserTestBase {
 public:
  AccountSwitchingProfileCreatorBrowserTest()
      : SigninBrowserTestBase(/*use_main_profile=*/true) {}

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateTestSyncService));
  }

  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    EnableAutomaticIssueOfAccessTokensForAllProfiles();
    SetupGaiaResponses();
  }

  AccountInfo SetupPrimaryAndCandidateAccounts() {
    AccountInfo primary = identity_test_env()->MakePrimaryAccountAvailable(
        kPrimaryEmail, ConsentLevel::kSignin);
    PopulateConsumerAccountInfo(primary, "Alice");

    AccountInfo candidate =
        identity_test_env()->MakeAccountAvailable(kCandidateEmail);
    return PopulateConsumerAccountInfo(candidate, "Bob");
  }

  void StartProfileCreation(Profile* source_profile,
                            const CoreAccountId& target_account_id,
                            AccountSwitchingProfileCreationCallback callback) {
    StartAccountSwitchingProfileCreation(
        source_profile->GetPrefs(),
        ChromeSigninClientFactory::GetForProfile(source_profile),
        IdentityManagerFactory::GetForProfile(source_profile),
        SyncServiceFactory::GetForProfile(source_profile),
        ProfileMetricsServiceFactory::GetForProfile(source_profile),
        TemplateURLServiceFactory::GetForProfile(source_profile),
        source_profile->GetPath(), target_account_id, std::move(callback));
  }

 protected:
  const GURL kProfileCustomizationUrl = AppendProfileCustomizationQueryParams(
      GURL(chrome::kChromeUIProfileCustomizationURL),
      ProfileCustomizationStyle::kSignedInProfileCreation);

 private:
  void SetupGaiaResponses() {
    network::TestURLLoaderFactory* loader_factory = test_url_loader_factory();
    loader_factory->SetInterceptor(base::BindLambdaForTesting(
        [loader_factory](const network::ResourceRequest& request) {
          const std::string path = request.url.GetPath();
          if (path == "/GetCheckConnectionInfo") {
            loader_factory->AddResponse(request.url.spec(), "[]");
            return;
          }
          if (path == "/ListAccounts") {
            loader_factory->AddResponse(request.url.spec(), std::string());
            return;
          }
          if (path == "/oauth/multilogin") {
            loader_factory->AddResponse(request.url.spec(),
                                        kMultiloginSuccessResponse);
            return;
          }
        }));
  }

  AccountInfo PopulateConsumerAccountInfo(const AccountInfo& base_info,
                                          const std::string& given_name) {
    AccountInfo info = AccountInfo::Builder(base_info)
                           .SetFullName(given_name + " Example")
                           .SetGivenName(given_name)
                           .SetHostedDomain(std::string())
                           .SetAvatarUrl("https://example.com/avatar.png")
                           .SetLocale("en")
                           .Build();
    AccountCapabilitiesTestMutator mutator(&info);
    mutator.set_is_subject_to_parental_controls(false);
    mutator.set_is_subject_to_enterprise_features(false);
    mutator.set_is_subject_to_account_level_enterprise_policies(false);
    identity_test_env()->UpdateAccountInfoForAccount(info);
    return info;
  }
};

// Creates a new signed-in profile, opens its browser window, skips Profile
// Customization when the target account already has a synced theme, and invokes
// the completion callback with the new profile and browser window.
IN_PROC_BROWSER_TEST_F(AccountSwitchingProfileCreatorBrowserTest,
                       SkipCustomizationWhenAccountHasSyncedTheme) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();
  base::HistogramTester histogram_tester;

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                       result_future.GetCallback());

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  Profile* new_profile = new_browser->GetProfile();
  ASSERT_NE(new_profile, GetProfile());

  IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(new_profile);
  EXPECT_EQ(new_identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin),
            candidate.GetAccountId());
  EXPECT_EQ(SigninPrefs(*new_profile->GetPrefs())
                .GetChromeSigninInterceptionUserChoice(candidate.GetGaiaId()),
            ChromeSigninUserChoice::kSignin);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Started",
      signin_metrics::AccessPoint::kAccountSwitchingPromo, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kAccountSwitchingPromo, 1);

  // Wait for the modal FRE dialog to attach on `new_browser`, then simulate a
  // synced user color arriving for `candidate`.
  SigninViewController* new_controller =
      SigninViewController::From(new_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return new_controller->ShowsModalDialog(); }));
  EXPECT_FALSE(result_future.IsReady());

  ThemeService* new_theme_service =
      ThemeServiceFactory::GetForProfile(new_profile);
  new_theme_service->SetUserColorAndBrowserColorVariant(
      SK_ColorGREEN, ui::mojom::BrowserColorVariant::kTonalSpot);
  new_theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_EQ(result.new_profile.get(), new_profile);
  EXPECT_EQ(result.new_browser.get(), new_browser);
  EXPECT_FALSE(new_controller->ShowsModalDialog());
  EXPECT_EQ(new_theme_service->GetUserColor(), SK_ColorGREEN);
  histogram_tester.ExpectTotalCount("Signin.Intercept.FRE.Event", 0);
  histogram_tester.ExpectUniqueSample("Signin.AccountSwitchingPromo.FRE.Event",
                                      /* kStart */ 0, 1);
  histogram_tester.ExpectUniqueSample(
      "Profile.AddNewUser", ProfileMetrics::ProfileAdd::kAccountSwitching, 1);
  histogram_tester.ExpectUniqueSample("Profile.NetUserCount",
                                      /* ADD_NEW_USER */ 0, 1);
}

// Creates a new signed-in profile, applies a default profile color and shows
// Profile Customization when the target account has no synced theme, and
// invokes the completion callback once the user finishes customization.
IN_PROC_BROWSER_TEST_F(AccountSwitchingProfileCreatorBrowserTest,
                       ShowCustomizationWhenAccountHasNoSyncedTheme) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();
  base::HistogramTester histogram_tester;

  content::TestNavigationObserver customization_observer(
      kProfileCustomizationUrl);
  customization_observer.StartWatchingNewWebContents();

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                       result_future.GetCallback());

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  Profile* new_profile = new_browser->GetProfile();

  SigninViewController* new_controller =
      SigninViewController::From(new_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return new_controller->ShowsModalDialog(); }));

  ThemeService* new_theme_service =
      ThemeServiceFactory::GetForProfile(new_profile);
  // Before theme sync resolves, no user color has been prematurely set.
  EXPECT_EQ(new_theme_service->GetUserColor(), std::nullopt);

  new_theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kFailed);

  customization_observer.Wait();
  EXPECT_TRUE(new_theme_service->GetUserColor().has_value());
  EXPECT_FALSE(result_future.IsReady());

  EXPECT_TRUE(
      login_ui_test_utils::CompleteProfileCustomizationDialog(new_browser));

  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_EQ(result.new_profile.get(), new_profile);
  EXPECT_EQ(result.new_browser.get(), new_browser);
  EXPECT_FALSE(new_controller->ShowsModalDialog());
  EXPECT_FALSE(
      BrowserUserEducationInterface::From(new_browser)
          ->IsFeaturePromoActive(feature_engagement::kIPHProfileSwitchFeature));
  histogram_tester.ExpectTotalCount("Signin.Intercept.FRE.Event", 0);
  histogram_tester.ExpectBucketCount("Signin.AccountSwitchingPromo.FRE.Event",
                                     /* kStart */ 0, 1);
  histogram_tester.ExpectBucketCount("Signin.AccountSwitchingPromo.FRE.Event",
                                     /* kShowProfileCustomization */ 5, 1);
  histogram_tester.ExpectBucketCount("Signin.AccountSwitchingPromo.FRE.Event",
                                     /* kProfileCustomizationClickDone */ 6, 1);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitchingPromo.FRE.Event",
                                    3);
}

// Closing the new profile's browser window while Profile Customization is open
// resolves the completion callback with `new_browser == nullptr` without
// crashing.
IN_PROC_BROWSER_TEST_F(AccountSwitchingProfileCreatorBrowserTest,
                       ClosingNewBrowserDuringCustomizationClearsBrowserPtr) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();

  content::TestNavigationObserver customization_observer(
      kProfileCustomizationUrl);
  customization_observer.StartWatchingNewWebContents();

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                       result_future.GetCallback());

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  Profile* new_profile = new_browser->GetProfile();

  SigninViewController* new_controller =
      SigninViewController::From(new_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return new_controller->ShowsModalDialog(); }));
  ThemeServiceFactory::GetForProfile(new_profile)
      ->GetThemeSyncableService()
      ->NotifyOnSyncStartedForTesting(
          ThemeSyncableService::ThemeSyncState::kFailed);
  customization_observer.Wait();

  base::WeakPtr<Profile> weak_new_profile = new_profile->GetWeakPtr();
  CloseBrowserSynchronously(new_browser);

  AccountSwitchingProfileCreationResult result = result_future.Get();
  // `OnProfileWillBeDestroyed()` may finish with a null `new_profile` before
  // the posted FRE close callback runs, even while `OriginalProfileDestroyer`
  // temporarily keeps the `Profile` object alive.
  EXPECT_TRUE(!result.new_profile ||
              result.new_profile.get() == weak_new_profile.get());
  EXPECT_EQ(result.new_browser.get(), nullptr);
}

// Invalid or missing refresh token fails asynchronously with null pointers.
IN_PROC_BROWSER_TEST_F(AccountSwitchingProfileCreatorBrowserTest,
                       MissingRefreshTokenFailsAsynchronously) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;
  StartProfileCreation(GetProfile(),
                       CoreAccountId::FromGaiaId(GaiaId("missing_gaia")),
                       result_future.GetCallback());
  // Never called synchronously.
  EXPECT_FALSE(result_future.IsReady());

  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_EQ(result.new_profile.get(), nullptr);
  EXPECT_EQ(result.new_browser.get(), nullptr);
  histogram_tester.ExpectTotalCount("Profile.AddNewUser", 0);
  histogram_tester.ExpectTotalCount("Profile.NetUserCount", 0);
}

// Passing `source_profile`'s own primary account fails asynchronously without
// signing out `source_profile`.
IN_PROC_BROWSER_TEST_F(AccountSwitchingProfileCreatorBrowserTest,
                       PrimaryAccountTargetFailsAsynchronously) {
  SetupPrimaryAndCandidateAccounts();
  CoreAccountId primary_id =
      identity_manager()->GetPrimaryAccountId(ConsentLevel::kSignin);
  ASSERT_FALSE(primary_id.empty());

  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;
  StartProfileCreation(GetProfile(), primary_id, result_future.GetCallback());
  EXPECT_FALSE(result_future.IsReady());

  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_EQ(result.new_profile.get(), nullptr);
  EXPECT_EQ(result.new_browser.get(), nullptr);
  EXPECT_EQ(identity_manager()->GetPrimaryAccountId(ConsentLevel::kSignin),
            primary_id);
}

// A `ConsentLevel::kSync` primary account or a user-actionable Sync error in
// `source_profile` fails asynchronously without creating a new profile.
IN_PROC_BROWSER_TEST_F(AccountSwitchingProfileCreatorBrowserTest,
                       SyncConsentOrSyncErrorFailsAsynchronously) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();

  // 1. User-actionable Sync error blocks new-profile creation.
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(GetProfile()));
  ASSERT_NE(sync_service, nullptr);
  sync_service->SetTrustedVaultKeyRequired(true);
  {
    base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;
    StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                         result_future.GetCallback());
    EXPECT_FALSE(result_future.IsReady());
    AccountSwitchingProfileCreationResult result = result_future.Get();
    EXPECT_EQ(result.new_profile.get(), nullptr);
    EXPECT_EQ(result.new_browser.get(), nullptr);
  }
  sync_service->SetTrustedVaultKeyRequired(false);

  // 2. Legacy `ConsentLevel::kSync` primary account blocks new-profile
  // creation.
  identity_test_env()->SetPrimaryAccount(kPrimaryEmail, ConsentLevel::kSync);
  ASSERT_TRUE(identity_manager()->HasPrimaryAccount(ConsentLevel::kSync));
  {
    base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;
    StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                         result_future.GetCallback());
    EXPECT_FALSE(result_future.IsReady());
    AccountSwitchingProfileCreationResult result = result_future.Get();
    EXPECT_EQ(result.new_profile.get(), nullptr);
    EXPECT_EQ(result.new_browser.get(), nullptr);
  }
}

class AccountSwitchingProfileCreatorSyncDisabledBrowserTest
    : public AccountSwitchingProfileCreatorBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    AccountSwitchingProfileCreatorBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(syncer::kDisableSync);
  }

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    // Skip installing `TestSyncService` so `SyncServiceFactory` returns null
    // as with `--disable-sync`.
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);
  }
};

// A primary account in sign-in pending state fails asynchronously even when
// `SyncService` is null (e.g. `--disable-sync`).
IN_PROC_BROWSER_TEST_F(AccountSwitchingProfileCreatorSyncDisabledBrowserTest,
                       SigninPendingFailsAsynchronously) {
  ASSERT_EQ(SyncServiceFactory::GetForProfile(GetProfile()), nullptr);
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();
  CoreAccountId primary_id =
      identity_manager()->GetPrimaryAccountId(ConsentLevel::kSignin);
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_id,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  ASSERT_TRUE(signin_util::IsSigninPending(identity_manager()));

  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;
  StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                       result_future.GetCallback());
  EXPECT_FALSE(result_future.IsReady());

  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_EQ(result.new_profile.get(), nullptr);
  EXPECT_EQ(result.new_browser.get(), nullptr);
}

class AccountSwitchingProfileCreatorReorderingBrowserTest
    : public base::test::WithFeatureOverride,
      public AccountSwitchingProfileCreatorBrowserTest {
 public:
  AccountSwitchingProfileCreatorReorderingBrowserTest()
      : base::test::WithFeatureOverride(switches::kProfilesReordering) {}
};

// Places the newly created profile first (index 0) in
// `ProfileAttributesStorage` when `switches::kProfilesReordering` is enabled,
// and leaves profile ordering untouched when disabled.
IN_PROC_BROWSER_TEST_P(AccountSwitchingProfileCreatorReorderingBrowserTest,
                       PlacesNewProfileFirstWhenReorderingEnabled) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();

  // Create an additional pre-existing profile whose name sorts alphabetically
  // before both the source profile and the newly created profile ("Bob").
  Profile& extra_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  ProfileAttributesEntry* extra_entry =
      storage.GetProfileAttributesWithPath(extra_profile.GetPath());
  ASSERT_NE(extra_entry, nullptr);
  extra_entry->SetLocalProfileName(u"Aaron", /*is_default_name=*/false);

  const std::vector<base::FilePath> initial_display_paths =
      GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay());
  ASSERT_EQ(initial_display_paths.size(), 2u);

  testing::NiceMock<MockProfileAttributesStorageObserver> storage_observer;
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorageObserver>
      observation{&storage_observer};
  observation.Observe(&storage);
  EXPECT_CALL(storage_observer, OnProfilesOrderChanged())
      .Times(IsParamFeatureEnabled() ? 1 : 0);

  base::HistogramTester histogram_tester;
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                       result_future.GetCallback());

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  Profile* new_profile = new_browser->GetProfile();
  ASSERT_NE(new_profile, GetProfile());

  SigninViewController* new_controller =
      SigninViewController::From(new_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return new_controller->ShowsModalDialog(); }));
  ThemeService* new_theme_service =
      ThemeServiceFactory::GetForProfile(new_profile);
  new_theme_service->SetUserColorAndBrowserColorVariant(
      SK_ColorGREEN, ui::mojom::BrowserColorVariant::kTonalSpot);
  new_theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  AccountSwitchingProfileCreationResult result = result_future.Get();
  ASSERT_EQ(result.new_profile.get(), new_profile);

  if (IsParamFeatureEnabled()) {
    const std::vector<base::FilePath> expected_paths = {
        new_profile->GetPath(), initial_display_paths[0],
        initial_display_paths[1]};
    EXPECT_EQ(
        GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay()),
        expected_paths);
    EXPECT_EQ(
        GetProfilePaths(
            storage
                .GetAllProfilesAttributesSortedByLocalProfileNameWithCheck()),
        expected_paths);
    EXPECT_EQ(GetProfilePaths(
                  storage.GetAllProfilesAttributesSortedByNameWithCheck()),
              expected_paths);
    histogram_tester.ExpectUniqueSample(
        "Profile.ProfilesOrderChanged",
        ProfileOrderUpdateType::kAccountSwitching, 1);
  } else {
    const std::vector<base::FilePath> expected_display_paths = {
        initial_display_paths[0], initial_display_paths[1],
        new_profile->GetPath()};
    EXPECT_EQ(
        GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay()),
        expected_display_paths);
    EXPECT_EQ(
        storage.GetAllProfilesAttributesSortedByLocalProfileNameWithCheck()[0]
            ->GetPath(),
        extra_profile.GetPath());
    histogram_tester.ExpectTotalCount("Profile.ProfilesOrderChanged", 0);
  }
}

// Closing the new browser window during Profile Customization still keeps the
// newly created profile at index 0 when `switches::kProfilesReordering` is
// enabled.
IN_PROC_BROWSER_TEST_P(AccountSwitchingProfileCreatorReorderingBrowserTest,
                       ClosingNewBrowserDuringCustomizationPreservesPlacement) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();

  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  const std::vector<base::FilePath> initial_display_paths =
      GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay());
  ASSERT_EQ(initial_display_paths.size(), 1u);

  content::TestNavigationObserver customization_observer(
      kProfileCustomizationUrl);
  customization_observer.StartWatchingNewWebContents();

  base::HistogramTester histogram_tester;
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreation(GetProfile(), candidate.GetAccountId(),
                       result_future.GetCallback());

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  Profile* new_profile = new_browser->GetProfile();
  const base::FilePath new_profile_path = new_profile->GetPath();

  auto expect_profile_order = [&]() {
    if (IsParamFeatureEnabled()) {
      const std::vector<base::FilePath> expected_paths = {
          new_profile_path, initial_display_paths[0]};
      EXPECT_EQ(
          GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay()),
          expected_paths);
      EXPECT_EQ(
          GetProfilePaths(
              storage
                  .GetAllProfilesAttributesSortedByLocalProfileNameWithCheck()),
          expected_paths);
      histogram_tester.ExpectUniqueSample(
          "Profile.ProfilesOrderChanged",
          ProfileOrderUpdateType::kAccountSwitching, 1);
    } else {
      const std::vector<base::FilePath> expected_display_paths = {
          initial_display_paths[0], new_profile_path};
      EXPECT_EQ(
          GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay()),
          expected_display_paths);
      histogram_tester.ExpectTotalCount("Profile.ProfilesOrderChanged", 0);
    }
  };

  // Reordering runs immediately on profile creation, before the FRE dialog
  // completes or the browser closes.
  EXPECT_FALSE(result_future.IsReady());
  expect_profile_order();

  SigninViewController* new_controller =
      SigninViewController::From(new_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return new_controller->ShowsModalDialog(); }));
  ThemeServiceFactory::GetForProfile(new_profile)
      ->GetThemeSyncableService()
      ->NotifyOnSyncStartedForTesting(
          ThemeSyncableService::ThemeSyncState::kFailed);
  customization_observer.Wait();

  CloseBrowserSynchronously(new_browser);
  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_EQ(result.new_browser.get(), nullptr);
  expect_profile_order();
}

// Failing profile creation before a profile is created never reorders profiles.
IN_PROC_BROWSER_TEST_P(AccountSwitchingProfileCreatorReorderingBrowserTest,
                       FailedCreationDoesNotReorderProfiles) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();
  profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());

  const std::vector<base::FilePath> initial_display_paths =
      GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay());
  ASSERT_EQ(initial_display_paths.size(), 2u);

  testing::NiceMock<MockProfileAttributesStorageObserver> storage_observer;
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorageObserver>
      observation{&storage_observer};
  observation.Observe(&storage);
  EXPECT_CALL(storage_observer, OnProfilesOrderChanged()).Times(0);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;
  StartProfileCreation(GetProfile(),
                       CoreAccountId::FromGaiaId(GaiaId("missing_gaia")),
                       result_future.GetCallback());

  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_EQ(result.new_profile.get(), nullptr);
  EXPECT_EQ(result.new_browser.get(), nullptr);
  EXPECT_EQ(GetProfilePaths(storage.GetAllProfilesAttributesSortedForDisplay()),
            initial_display_paths);
  histogram_tester.ExpectTotalCount("Profile.ProfilesOrderChanged", 0);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    AccountSwitchingProfileCreatorReorderingBrowserTest);

}  // namespace signin
