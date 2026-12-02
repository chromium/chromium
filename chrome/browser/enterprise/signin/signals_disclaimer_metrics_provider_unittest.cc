// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/signin/signals_disclaimer_metrics_provider.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/signin/signals_disclaimer_metrics.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include <cstdint>

#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection_platform_delegate.h"
#include "components/signin/public/base/signin_prefs.h"
#else
#include <utility>

#include "base/callback_list.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/common/chrome_switches.h"
#include "components/device_signals/core/browser/pref_names.h"
#include "components/policy/core/common/features.h"
#include "components/signin/public/base/signin_switches.h"
#endif

namespace {

using Status = EnterpriseSignalsDisclaimerConsentStatus;
using testing::NiceMock;
using testing::Return;

#if BUILDFLAG(IS_ANDROID)
// Mirrors `ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE` in Java.
constexpr std::string_view kFirstRunDisabledSwitch = "disable-fre";
constexpr BrowserWindowInterface::Type kNonNormalBrowserType =
    BrowserWindowInterface::TYPE_CUSTOM_TAB;
#else
constexpr std::string_view kFirstRunDisabledSwitch = switches::kNoFirstRun;
constexpr BrowserWindowInterface::Type kNonNormalBrowserType =
    BrowserWindowInterface::TYPE_APP;
#endif

// Registers a `MockBrowserWindowInterface` with the profile's browser
// collection for the duration of its lifetime and cleanly removes it on
// destruction.
class ScopedTestBrowser {
 public:
  ScopedTestBrowser(Profile* profile,
                    BrowserWindowInterface::Type type,
                    bool is_delete_scheduled = false) {
    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile));
    ON_CALL(browser_, GetType()).WillByDefault(Return(type));
    ON_CALL(browser_, IsDeleteScheduled())
        .WillByDefault(Return(is_delete_scheduled));

#if BUILDFLAG(IS_ANDROID)
    GlobalBrowserCollection::GetInstance()
        ->GetPlatformDelegate()
        ->OnBrowserCreated(
            nullptr, reinterpret_cast<int64_t>(
                         static_cast<BrowserWindowInterface*>(&browser_)));
#else
    ON_CALL(browser_, RegisterBrowserDidClose)
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback cb) {
              return did_close_callbacks_.Add(std::move(cb));
            });
    BrowserManagerServiceFactory::GetForProfile(profile)->AddBrowserForTesting(
        &browser_);
#endif
  }

  ScopedTestBrowser(const ScopedTestBrowser&) = delete;
  ScopedTestBrowser& operator=(const ScopedTestBrowser&) = delete;

  ~ScopedTestBrowser() {
#if BUILDFLAG(IS_ANDROID)
    GlobalBrowserCollection::GetInstance()
        ->GetPlatformDelegate()
        ->OnBrowserClosed(nullptr,
                          reinterpret_cast<int64_t>(
                              static_cast<BrowserWindowInterface*>(&browser_)));
#else
    did_close_callbacks_.Notify(&browser_);
#endif
  }

 private:
  NiceMock<MockBrowserWindowInterface> browser_;
#if !BUILDFLAG(IS_ANDROID)
  base::RepeatingCallbackList<void(BrowserWindowInterface*)>
      did_close_callbacks_;
#endif
};

std::vector<base::test::FeatureRef> GetDefaultEnabledFeatures() {
#if BUILDFLAG(IS_ANDROID)
  return {chrome::android::kAndroidDeviceSignalsDisclaimer};
#else
  return {policy::features::kDeviceSignalsBackfillDisclaimer,
          switches::kEnforceManagementDisclaimer};
#endif
}

const base::Feature& GetPrimaryDisclaimerFeature() {
#if BUILDFLAG(IS_ANDROID)
  return chrome::android::kAndroidDeviceSignalsDisclaimer;
#else
  return policy::features::kDeviceSignalsBackfillDisclaimer;
#endif
}

class SignalsDisclaimerMetricsProviderTest : public testing::Test {
 public:
  explicit SignalsDisclaimerMetricsProviderTest(
      const std::vector<base::test::FeatureRef>& enabled_features =
          GetDefaultEnabledFeatures(),
      const std::vector<base::test::FeatureRef>& disabled_features = {}) {
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  // testing::Test:
  void SetUp() override {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
  }

  void TearDown() override {
    // Destroy browsers and management overrides before tearing down profiles.
    test_browsers_.clear();
    management_overrides_.clear();
    identity_adaptors_.clear();
    profile_manager_.reset();
  }

  std::vector<Profile*> GetTestProfiles() {
    if (custom_profiles_.has_value()) {
      return *custom_profiles_;
    }
    return profile_manager_
               ? profile_manager_->profile_manager()->GetLoadedProfiles()
               : std::vector<Profile*>{};
  }

  TestingProfile* CreateProfile(const std::string& name) {
    TestingProfile* profile = profile_manager_->CreateTestingProfile(
        name, IdentityTestEnvironmentProfileAdaptor::
                  GetIdentityTestEnvironmentFactories());
    identity_adaptors_.emplace(
        profile,
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile));
    return profile;
  }

  AccountInfo SignInUser(TestingProfile* profile,
                         const std::string& email,
                         bool is_managed) {
    signin::IdentityTestEnvironment* identity_env =
        identity_adaptors_.at(profile)->identity_test_env();
    AccountInfo account_info = identity_env->MakePrimaryAccountAvailable(
        email, signin::ConsentLevel::kSignin);

    management_overrides_.push_back(
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(profile),
            is_managed ? policy::EnterpriseManagementAuthority::CLOUD
                       : policy::EnterpriseManagementAuthority::NONE));
#if !BUILDFLAG(IS_ANDROID)
    if (is_managed) {
      enterprise_util::SetUserAcceptedAccountManagement(profile, true);
      // `SetUserAcceptedAccountManagement()` also grants permanent device
      // signals consent on Desktop; reset it so tests explicitly opt in.
      profile->GetPrefs()->SetBoolean(
          device_signals::prefs::kDeviceSignalsPermanentConsentReceived, false);
    }
#endif
    return account_info;
  }

  void GrantPermanentConsent(TestingProfile* profile,
                             const AccountInfo& account_info) {
#if BUILDFLAG(IS_ANDROID)
    SigninPrefs(*profile->GetPrefs())
        .SetDeviceSignalsPermanentConsentReceived(account_info.GetGaiaId(),
                                                  true);
#else
    profile->GetPrefs()->SetBoolean(
        device_signals::prefs::kDeviceSignalsPermanentConsentReceived, true);
#endif
  }

  void OpenBrowser(Profile* profile,
                   BrowserWindowInterface::Type type,
                   bool is_delete_scheduled = false) {
    test_browsers_.push_back(std::make_unique<ScopedTestBrowser>(
        profile, type, is_delete_scheduled));
  }

  void ExpectNoSample() {
    base::HistogramTester histogram_tester;
    metrics_provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);
    histogram_tester.ExpectTotalCount(kEnterpriseSignalsDisclaimerConsentStatus,
                                      0);
  }

  void ExpectUniqueStatus(Status status) {
    base::HistogramTester histogram_tester;
    metrics_provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);
    histogram_tester.ExpectUniqueSample(
        kEnterpriseSignalsDisclaimerConsentStatus, status, 1);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedCommandLine scoped_command_line_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  std::map<Profile*, std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>>
      identity_adaptors_;
  std::vector<
      std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>>
      management_overrides_;
  std::vector<std::unique_ptr<ScopedTestBrowser>> test_browsers_;
  std::optional<std::vector<Profile*>> custom_profiles_;
  SignalsDisclaimerMetricsProvider metrics_provider_{base::BindRepeating(
      &SignalsDisclaimerMetricsProviderTest::GetTestProfiles,
      base::Unretained(this))};
};

class SignalsDisclaimerMetricsProviderPrimaryFeatureDisabledTest
    : public SignalsDisclaimerMetricsProviderTest {
 public:
  SignalsDisclaimerMetricsProviderPrimaryFeatureDisabledTest()
      : SignalsDisclaimerMetricsProviderTest(
            /*enabled_features=*/{},
            /*disabled_features=*/{GetPrimaryDisclaimerFeature()}) {}
};

#if !BUILDFLAG(IS_ANDROID)
class SignalsDisclaimerMetricsProviderEnforceDisclaimerDisabledTest
    : public SignalsDisclaimerMetricsProviderTest {
 public:
  SignalsDisclaimerMetricsProviderEnforceDisclaimerDisabledTest()
      : SignalsDisclaimerMetricsProviderTest(
            /*enabled_features=*/{policy::features::
                                      kDeviceSignalsBackfillDisclaimer},
            /*disabled_features=*/{switches::kEnforceManagementDisclaimer}) {}
};
#endif

TEST_F(SignalsDisclaimerMetricsProviderTest, SkipsIneligibleProfiles) {
  // No profiles loaded.
  ExpectNoSample();

  // Null and non-regular (OTR) profiles are skipped.
  TestingProfile* profile = CreateProfile("regular");
  SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  OpenBrowser(otr_profile, BrowserWindowInterface::TYPE_NORMAL);

  custom_profiles_ = std::vector<Profile*>{nullptr, otr_profile};
  ExpectNoSample();
}

TEST_F(SignalsDisclaimerMetricsProviderTest, SkipsIneligibleBrowsers) {
  TestingProfile* profile = CreateProfile("managed");
  SignInUser(profile, "user@managed.com", /*is_managed=*/true);

  // Zero open browsers.
  ExpectNoSample();

  // Only a delete-scheduled browser.
  OpenBrowser(profile, BrowserWindowInterface::TYPE_NORMAL,
              /*is_delete_scheduled=*/true);
  ExpectNoSample();

#if !BUILDFLAG(IS_ANDROID)
  // Only a DevTools browser (plus the closing normal browser above).
  OpenBrowser(profile, BrowserWindowInterface::TYPE_DEVTOOLS);
  ExpectNoSample();
#endif
}

TEST_F(SignalsDisclaimerMetricsProviderTest,
       SkipsSignedOutOrUnmanagedProfiles) {
  TestingProfile* signed_out = CreateProfile("signed_out");
  OpenBrowser(signed_out, BrowserWindowInterface::TYPE_NORMAL);

  TestingProfile* unmanaged = CreateProfile("unmanaged");
  SignInUser(unmanaged, "user@gmail.com", /*is_managed=*/false);
  OpenBrowser(unmanaged, BrowserWindowInterface::TYPE_NORMAL);

  ExpectNoSample();
}

TEST_F(SignalsDisclaimerMetricsProviderPrimaryFeatureDisabledTest,
       SkipsReportingWhenPrimaryFeatureDisabled) {
  TestingProfile* profile = CreateProfile("feature_disabled");
  AccountInfo account =
      SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  GrantPermanentConsent(profile, account);
  OpenBrowser(profile, BrowserWindowInterface::TYPE_NORMAL);

  ExpectNoSample();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(SignalsDisclaimerMetricsProviderEnforceDisclaimerDisabledTest,
       SkipsReportingWhenEnforceDisclaimerDisabled) {
  TestingProfile* profile = CreateProfile("enforce_disclaimer_disabled");
  SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  OpenBrowser(profile, BrowserWindowInterface::TYPE_NORMAL);

  ExpectNoSample();
}
#endif

TEST_F(SignalsDisclaimerMetricsProviderTest, RecordsConsented) {
  // Permanent consent takes precedence over first-run disabled and
  // non-normal-only windows.
  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      kFirstRunDisabledSwitch);

  TestingProfile* profile = CreateProfile("consented");
  AccountInfo account =
      SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  GrantPermanentConsent(profile, account);
  OpenBrowser(profile, kNonNormalBrowserType);

  ExpectUniqueStatus(Status::kConsented);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(SignalsDisclaimerMetricsProviderTest,
       NonPermanentConsentDoesNotCountAsConsented) {
  TestingProfile* profile = CreateProfile("non_permanent_consent");
  SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived, true);
  profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived, false);
  OpenBrowser(profile, BrowserWindowInterface::TYPE_NORMAL);

  ExpectUniqueStatus(Status::kMissingConsentUnexpected);
}

TEST_F(SignalsDisclaimerMetricsProviderTest,
       RecordsMissingConsentManagementNotAccepted) {
  // Takes precedence over a stale permanent-consent pref, first-run disabled,
  // and non-normal-only windows.
  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      kFirstRunDisabledSwitch);

  TestingProfile* profile = CreateProfile("mgmt_not_accepted");
  AccountInfo account =
      SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  enterprise_util::SetUserAcceptedAccountManagement(profile, false);
  // Simulate a stale permanent-consent pref left behind after signout.
  GrantPermanentConsent(profile, account);
  OpenBrowser(profile, kNonNormalBrowserType);

  ExpectUniqueStatus(Status::kMissingConsentManagementNotAccepted);
}
#endif

TEST_F(SignalsDisclaimerMetricsProviderTest,
       RecordsMissingConsentFirstRunDisabled) {
  // Takes precedence over non-normal-only windows.
  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      kFirstRunDisabledSwitch);

  TestingProfile* profile = CreateProfile("first_run_disabled");
  SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  OpenBrowser(profile, kNonNormalBrowserType);

  ExpectUniqueStatus(Status::kMissingConsentFirstRunDisabled);
}

TEST_F(SignalsDisclaimerMetricsProviderTest,
       RecordsMissingConsentNonNormalWindowOnly) {
  TestingProfile* profile = CreateProfile("non_normal_only");
  SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  // A closing normal browser does not count as an open normal window.
  OpenBrowser(profile, BrowserWindowInterface::TYPE_NORMAL,
              /*is_delete_scheduled=*/true);
  OpenBrowser(profile, kNonNormalBrowserType);

  ExpectUniqueStatus(Status::kMissingConsentNonNormalWindowOnly);
}

TEST_F(SignalsDisclaimerMetricsProviderTest, RecordsMissingConsentUnexpected) {
  TestingProfile* profile = CreateProfile("unexpected");
  SignInUser(profile, "user@managed.com", /*is_managed=*/true);
  // Having both a non-normal and a normal browser counts as having a normal
  // browser.
  OpenBrowser(profile, kNonNormalBrowserType);
  OpenBrowser(profile, BrowserWindowInterface::TYPE_NORMAL);

  ExpectUniqueStatus(Status::kMissingConsentUnexpected);
}

TEST_F(SignalsDisclaimerMetricsProviderTest,
       MultipleProfilesReportsEachEligibleProfile) {
  TestingProfile* consented_profile = CreateProfile("profile_consented");
  AccountInfo consented_account =
      SignInUser(consented_profile, "a@managed.com", /*is_managed=*/true);
  GrantPermanentConsent(consented_profile, consented_account);
  OpenBrowser(consented_profile, BrowserWindowInterface::TYPE_NORMAL);

  TestingProfile* unexpected_profile = CreateProfile("profile_unexpected");
  SignInUser(unexpected_profile, "b@managed.com", /*is_managed=*/true);
  OpenBrowser(unexpected_profile, BrowserWindowInterface::TYPE_NORMAL);

  TestingProfile* unmanaged_profile = CreateProfile("profile_unmanaged");
  SignInUser(unmanaged_profile, "c@gmail.com", /*is_managed=*/false);
  OpenBrowser(unmanaged_profile, BrowserWindowInterface::TYPE_NORMAL);

  TestingProfile* no_window_profile = CreateProfile("profile_no_window");
  SignInUser(no_window_profile, "d@managed.com", /*is_managed=*/true);

  base::HistogramTester histogram_tester;
  metrics_provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);
  histogram_tester.ExpectTotalCount(kEnterpriseSignalsDisclaimerConsentStatus,
                                    2);
  histogram_tester.ExpectBucketCount(kEnterpriseSignalsDisclaimerConsentStatus,
                                     Status::kConsented, 1);
  histogram_tester.ExpectBucketCount(kEnterpriseSignalsDisclaimerConsentStatus,
                                     Status::kMissingConsentUnexpected, 1);
}

}  // namespace
