// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/supervised_user_session_metrics_provider.h"

#include <memory>
#include <string>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/metrics/metrics_features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/chrome_user_metrics_extension.pb.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/ash/settings/scoped_testing_cros_settings.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/scoped_user_manager.h"
#elif BUILDFLAG(IS_ANDROID)
#include "components/supervised_user/core/browser/android/android_parental_controls.h"
#else
#include "base/callback_list.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#endif

namespace supervised_user {
namespace {

constexpr char kTestEmail1[] = "test1@gmail.com";
constexpr char kTestEmail2[] = "test2@gmail.com";

#if BUILDFLAG(IS_CHROMEOS)
constexpr int kExpectedPerProfileSampleCount = 0;
#else
constexpr int kExpectedPerProfileSampleCount = 1;
#endif

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
// Registers a mock BrowserWindowInterface with a profile's
// BrowserManagerService and notifies close before destruction so
// BrowserManagerService::Shutdown() sees no dangling test browsers.
class ScopedTestBrowser {
 public:
  explicit ScopedTestBrowser(Profile* profile) {
    ON_CALL(browser_, GetProfile()).WillByDefault(testing::Return(profile));
    ON_CALL(browser_, IsDeleteScheduled()).WillByDefault([this]() {
      return is_delete_scheduled_;
    });
    ON_CALL(browser_, GetType())
        .WillByDefault(testing::Return(BrowserWindowInterface::TYPE_NORMAL));
    ON_CALL(browser_, RegisterBrowserDidClose(testing::_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback callback) {
              return did_close_callbacks_.Add(std::move(callback));
            });

    BrowserManagerServiceFactory::GetForProfile(profile)->AddBrowserForTesting(
        &browser_);
  }

  ScopedTestBrowser(const ScopedTestBrowser&) = delete;
  ScopedTestBrowser& operator=(const ScopedTestBrowser&) = delete;

  ~ScopedTestBrowser() { Close(); }

  void Close() {
    if (closed_) {
      return;
    }
    closed_ = true;
    is_delete_scheduled_ = true;
    did_close_callbacks_.Notify(&browser_);
  }

 private:
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  bool is_delete_scheduled_ = false;
  bool closed_ = false;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)>
      did_close_callbacks_;
};
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

class SupervisedUserSessionMetricsProviderTest : public testing::Test {
 protected:
  SupervisedUserSessionMetricsProviderTest()
      : test_profile_manager_(TestingBrowserProcess::GetGlobal()) {}

  // testing::Test:
  void SetUp() override { ASSERT_TRUE(test_profile_manager_.SetUp()); }

  void TearDown() override { test_profile_manager_.DeleteAllTestingProfiles(); }

  SupervisedUserSessionMetricsProvider* metrics_provider() {
    return &metrics_provider_;
  }

  void ProvideCurrentSessionData() {
    metrics::ChromeUserMetricsExtension uma_proto;
    metrics_provider_.ProvideCurrentSessionData(&uma_proto);
  }

  TestingProfileManager* test_profile_manager() {
    return &test_profile_manager_;
  }

  Profile* CreateTestingProfile(const std::string& profile_name) {
    return test_profile_manager()->CreateTestingProfile(
        profile_name, /*prefs=*/nullptr, base::UTF8ToUTF16(profile_name),
        /*avatar_id=*/0,
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories());
  }

  void SignInWithCapabilities(Profile* profile,
                              const std::string& email,
                              bool is_subject_to_parental_controls) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    AccountInfo account = signin::MakePrimaryAccountAvailable(
        identity_manager, email, signin::ConsentLevel::kSignin);
    SetParentalCapabilities(profile, account, is_subject_to_parental_controls);
  }

  void SetParentalCapabilities(Profile* profile,
                               AccountInfo account,
                               bool is_subject_to_parental_controls) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    AccountCapabilitiesTestMutator mutator(&account);
    mutator.set_is_subject_to_parental_controls(
        is_subject_to_parental_controls);
    signin::UpdateAccountInfoForAccount(identity_manager, account);
  }

#if BUILDFLAG(IS_CHROMEOS)
  ash::StubInstallAttributes* stub_install_attributes() {
    return install_attributes_.Get();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

 private:
  content::BrowserTaskEnvironment task_environment_;
#if BUILDFLAG(IS_CHROMEOS)
  // Must outlive `test_profile_manager_` so `CrosSettings` and
  // `InstallAttributes` are already registered before `TestingProfile` creates
  // `ScopedCrosSettingsTestHelper` (which also creates
  // `ScopedStubInstallAttributes`).
  ash::ScopedTestingCrosSettings scoped_testing_cros_settings_;
  ash::ScopedStubInstallAttributes install_attributes_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  TestingProfileManager test_profile_manager_;
  SupervisedUserSessionMetricsProvider metrics_provider_;
};

TEST_F(SupervisedUserSessionMetricsProviderTest,
       DoesNotEmitAccountWithoutOpenRegularProfilesWhileEmittingDeviceState) {
  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
  histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                      1);
}

TEST_F(SupervisedUserSessionMetricsProviderTest, IgnoresGuestProfile) {
  test_profile_manager()->CreateGuestProfile();

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
  histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                      1);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(SupervisedUserSessionMetricsProviderTest, IgnoresAshSigninProfile) {
  // On ChromeOS, "Default" (chrome::kInitialProfile) is the Ash sign-in
  // browser context rather than a regular user profile.
  CreateTestingProfile(chrome::kInitialProfile);

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
  histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                      1);
}

TEST_F(SupervisedUserSessionMetricsProviderTest, SkipsEmissionInDemoSession) {
  stub_install_attributes()->SetDemoMode();
  CreateTestingProfile("Profile 0");

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
  histogram_tester.ExpectTotalCount(kSupervisedByDeviceHistogramName, 0);
}

TEST_F(SupervisedUserSessionMetricsProviderTest,
       SkipsEmissionInManagedGuestSession) {
  CreateTestingProfile("Profile 0");
  ash::LoginState::Initialize();
  base::ScopedClosureRunner shutdown_login_state(
      base::BindOnce(&ash::LoginState::Shutdown));
  ash::LoginState::Get()->SetLoggedInState(
      ash::LoginState::LOGGED_IN_ACTIVE,
      ash::LoginState::LOGGED_IN_USER_PUBLIC_ACCOUNT);

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
  histogram_tester.ExpectTotalCount(kSupervisedByDeviceHistogramName, 0);
}

TEST_F(SupervisedUserSessionMetricsProviderTest, SkipsEmissionInKioskSession) {
  CreateTestingProfile("Profile 0");
  user_manager::TypedScopedUserManager<ash::FakeChromeUserManager> user_manager(
      std::make_unique<ash::FakeChromeUserManager>());
  const AccountId kiosk_account_id =
      AccountId::FromUserEmail("kiosk@example.com");
  user_manager->AddKioskChromeAppUser(kiosk_account_id);
  user_manager->LoginUser(kiosk_account_id);

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
  histogram_tester.ExpectTotalCount(kSupervisedByDeviceHistogramName, 0);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(SupervisedUserSessionMetricsProviderTest,
       RetriesOnCloseWhenCapabilitiesUnknownAtLogOpen) {
#if BUILDFLAG(IS_CHROMEOS)
  const char* const kRegularProfileName = "Profile 0";
#else
  const char* const kRegularProfileName = chrome::kInitialProfile;
#endif
  Profile* profile = CreateTestingProfile(kRegularProfileName);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  ScopedTestBrowser browser(profile);
#endif

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  AccountInfo account = signin::MakePrimaryAccountAvailable(
      identity_manager, kTestEmail1, signin::ConsentLevel::kSignin);

  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
    histogram_tester.ExpectTotalCount(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile0"}), 0);

    // Resolving capabilities before log close lets the close-time fallback emit
    // for the current log.
    SetParentalCapabilities(profile, account,
                            /*is_subject_to_parental_controls=*/true);
    ProvideCurrentSessionData();
    histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                        AccountSupervisionState::kSupervised,
                                        1);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile0"}),
        AccountSupervisionState::kSupervised, kExpectedPerProfileSampleCount);
  }

  // Subsequent logs see resolved capabilities immediately on open and do not
  // double-emit on close.
  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                      AccountSupervisionState::kSupervised, 1);
  ProvideCurrentSessionData();
  histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                      AccountSupervisionState::kSupervised, 1);
}

TEST_F(SupervisedUserSessionMetricsProviderTest,
       EmitsAcrossMultipleProfilesAndProfileVariants) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      metrics::features::kPerProfileMetrics);

#if BUILDFLAG(IS_CHROMEOS)
  const char* const kSignedOutProfileName = "test-user";
#else
  const char* const kSignedOutProfileName = chrome::kInitialProfile;
#endif
  [[maybe_unused]] Profile* signed_out_profile =
      CreateTestingProfile(kSignedOutProfileName);
  Profile* adult_profile = CreateTestingProfile("Profile 1");
  SignInWithCapabilities(adult_profile, kTestEmail1,
                         /*is_subject_to_parental_controls=*/false);
  Profile* child_profile = CreateTestingProfile("Profile 2");
  SignInWithCapabilities(child_profile, kTestEmail2,
                         /*is_subject_to_parental_controls=*/true);

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  ScopedTestBrowser signed_out_browser(signed_out_profile);
  ScopedTestBrowser adult_browser(adult_profile);
  ScopedTestBrowser child_browser(child_profile);
#endif

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();

  histogram_tester.ExpectBucketCount(kSupervisedByAccountHistogramName,
                                     AccountSupervisionState::kUnsupervised, 2);
  histogram_tester.ExpectBucketCount(kSupervisedByAccountHistogramName,
                                     AccountSupervisionState::kSupervised, 1);
  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 3);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSupervisedByAccountHistogramName, ".Profile0"}),
      AccountSupervisionState::kUnsupervised, kExpectedPerProfileSampleCount);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSupervisedByAccountHistogramName, ".Profile1"}),
      AccountSupervisionState::kUnsupervised, kExpectedPerProfileSampleCount);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSupervisedByAccountHistogramName, ".Profile2"}),
      AccountSupervisionState::kSupervised, kExpectedPerProfileSampleCount);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
TEST_F(SupervisedUserSessionMetricsProviderTest,
       RetainsLogOpenSampleAfterClosingBrowsersBeforeLogCloseOnDesktop) {
  Profile* profile = CreateTestingProfile(chrome::kInitialProfile);
  SignInWithCapabilities(profile, kTestEmail1,
                         /*is_subject_to_parental_controls=*/true);

  // Opening a log while only the Profile Picker (no open browser) is present
  // does not emit; if a browser opens before close, close-time fallback emits.
  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);

    ScopedTestBrowser browser(profile);
    ProvideCurrentSessionData();
    histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                        AccountSupervisionState::kSupervised,
                                        1);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile0"}),
        AccountSupervisionState::kSupervised, 1);
  }

  // Opening a log while a browser window is open records at log open, so
  // closing all browser windows before clean shutdown keeps the sample without
  // double-emitting.
  {
    ScopedTestBrowser browser(profile);
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                        AccountSupervisionState::kSupervised,
                                        1);
    browser.Close();
    ProvideCurrentSessionData();
    histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                        AccountSupervisionState::kSupervised,
                                        1);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile0"}),
        AccountSupervisionState::kSupervised, 1);
  }

  // A subsequent log opened after all windows closed emits nothing for
  // account supervision while still recording device supervision on close.
  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    ProvideCurrentSessionData();
    histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
    histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                        1);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

TEST_F(SupervisedUserSessionMetricsProviderTest,
       EmitsLateResolvingAndMidLogProfilesWithoutDoubleEmitting) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      metrics::features::kPerProfileMetrics);

#if BUILDFLAG(IS_CHROMEOS)
  const char* const kFirstProfileName = "test-user";
#else
  const char* const kFirstProfileName = chrome::kInitialProfile;
#endif
  [[maybe_unused]] Profile* ready_profile =
      CreateTestingProfile(kFirstProfileName);
  Profile* late_profile = CreateTestingProfile("Profile 1");
  signin::IdentityManager* late_identity_manager =
      IdentityManagerFactory::GetForProfile(late_profile);
  AccountInfo late_account = signin::MakePrimaryAccountAvailable(
      late_identity_manager, kTestEmail1, signin::ConsentLevel::kSignin);

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  ScopedTestBrowser ready_browser(ready_profile);
  ScopedTestBrowser late_browser(late_profile);
#endif

  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();

    // Only the ready profile emits when the log opens.
    histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                        AccountSupervisionState::kUnsupervised,
                                        1);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile0"}),
        AccountSupervisionState::kUnsupervised, kExpectedPerProfileSampleCount);
    histogram_tester.ExpectTotalCount(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile1"}), 0);

    // Resolving capabilities on `late_profile` and opening a new profile
    // mid-log records only those remaining profiles at log close without
    // double-emitting `ready_profile`.
    SetParentalCapabilities(late_profile, late_account,
                            /*is_subject_to_parental_controls=*/true);
    Profile* mid_log_profile = CreateTestingProfile("Profile 2");
    SignInWithCapabilities(mid_log_profile, kTestEmail2,
                           /*is_subject_to_parental_controls=*/false);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
    ScopedTestBrowser mid_log_browser(mid_log_profile);
#endif

    ProvideCurrentSessionData();
    histogram_tester.ExpectBucketCount(kSupervisedByAccountHistogramName,
                                       AccountSupervisionState::kUnsupervised,
                                       2);
    histogram_tester.ExpectBucketCount(kSupervisedByAccountHistogramName,
                                       AccountSupervisionState::kSupervised, 1);
    histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 3);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile0"}),
        AccountSupervisionState::kUnsupervised, kExpectedPerProfileSampleCount);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile1"}),
        AccountSupervisionState::kSupervised, kExpectedPerProfileSampleCount);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kSupervisedByAccountHistogramName, ".Profile2"}),
        AccountSupervisionState::kUnsupervised, kExpectedPerProfileSampleCount);
    histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                        1);

    // Creating a new log resets the per-log profile set so all three profiles
    // emit freshly for the next log.
    base::HistogramTester next_log_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    ProvideCurrentSessionData();
    next_log_tester.ExpectBucketCount(kSupervisedByAccountHistogramName,
                                      AccountSupervisionState::kUnsupervised,
                                      2);
    next_log_tester.ExpectBucketCount(kSupervisedByAccountHistogramName,
                                      AccountSupervisionState::kSupervised, 1);
    next_log_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 3);
    next_log_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                       1);
  }
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(SupervisedUserSessionMetricsProviderTest,
       EmitsAndroidDeviceParentalControlsStateAtLogClose) {
  TestingBrowserProcess::GetGlobal()
      ->android_parental_controls()
      .SetBrowserContentFiltersEnabledForTesting(true);
  {
    base::HistogramTester histogram_tester;
    ProvideCurrentSessionData();
    histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, true,
                                        1);
  }

  TestingBrowserProcess::GetGlobal()
      ->android_parental_controls()
      .SetBrowserContentFiltersEnabledForTesting(false);
  base::HistogramTester histogram_tester;
  ProvideCurrentSessionData();
  histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                      1);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace supervised_user
