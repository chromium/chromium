// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_impl.h"

#import <memory>
#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/callback_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/optimization_guide/core/model_quality/model_quality_util.h"
#import "components/policy/core/common/management/management_service.h"
#import "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "google_apis/gaia/core_account_id.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/policy/model/browser_management_service.h"
#import "ios/chrome/browser/policy/model/browser_management_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/signin/model/signin_test_util.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Policy integer value for enabling `prefs::kGeminiActOnWebSettings`.
constexpr int kGeminiActOnWebSettingsEnabled = 0;

// Records `CanActOnWeb()` synchronously when `OnPrimaryAccountChanged()` fires
// a `kSignin` `kSet` event.
class SigninActuationEligibilityObserver
    : public signin::IdentityManager::Observer {
 public:
  SigninActuationEligibilityObserver(
      signin::IdentityManager* identity_manager,
      actor::EnterprisePolicyChecker* policy_checker)
      : policy_checker_(policy_checker) {
    observation_.Observe(identity_manager);
  }

  std::optional<bool> can_act_on_signin() const { return can_act_on_signin_; }

  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event) override {
    if (event.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
        signin::PrimaryAccountChangeEvent::Type::kSet) {
      can_act_on_signin_ = policy_checker_->CanActOnWeb();
    }
  }

 private:
  raw_ptr<actor::EnterprisePolicyChecker> policy_checker_ = nullptr;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      observation_{this};
  std::optional<bool> can_act_on_signin_;
};

// Unconditionally creates an instance of GeminiServiceImpl.
std::unique_ptr<KeyedService> BuildGeminiServiceImpl(ProfileIOS& profile) {
  return std::make_unique<GeminiServiceImpl>(
      AuthenticationServiceFactory::GetForProfile(profile),
      IdentityManagerFactory::GetForProfile(profile), profile.GetPrefs(),
      OptimizationGuideServiceFactory::GetForProfile(profile),
      policy::BrowserManagementServiceFactory::GetForProfile(profile),
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      GetApplicationContext()->GetLocalState());
}

}  // namespace

class GeminiServiceImplTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder = CreateProfileBuilder();
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    InitializeGeminiServiceForProfile(
        profile_manager_.AddProfileWithBuilder(std::move(builder)));
  }

  TestProfileIOS::Builder CreateProfileBuilder() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(GeminiServiceFactory::GetInstance(),
                              base::BindOnce(&BuildGeminiServiceImpl));
    return builder;
  }

  // Initializes `profile_` and its associated services for `profile`.
  void InitializeGeminiServiceForProfile(TestProfileIOS* profile) {
    profile_ = profile;
    pref_service_ = profile->GetPrefs();
    auth_service_ = AuthenticationServiceFactory::GetForProfile(profile_);
    identity_manager_ = IdentityManagerFactory::GetForProfile(profile_);
    optimization_guide_service_ =
        OptimizationGuideServiceFactory::GetForProfile(profile_);
    // The cast is safe since we've installed a custom TestingFactory with
    // the GeminiServiceFactory that creates a GeminiServiceImpl instance.
    gemini_service_ = static_cast<GeminiServiceImpl*>(
        GeminiServiceFactory::GetForProfile(profile_));
  }

  // Signs in an unmanaged account and sets their model execution capability.
  void SignInUnmanagedAccountWithCapability(signin::Tribool capability) {
    std::string email = "unmanaged@gmail.com";
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    fake_system_identity_manager()->AddIdentity(identity);
    auth_service_->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
    if (capability != signin::Tribool::kUnknown) {
      SetCapabilityForAccount(
          identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
          signin::TriboolToBoolOrDie(capability));
    }
  }

  // Signs in a managed account and sets their model execution capability.
  void SignInManagedAccountWithCapability(signin::Tribool capability) {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeManagedIdentity];
    InitializeGeminiServiceForProfile(AddManagedProfileWithBuilder(
        profile_manager_, identity, CreateProfileBuilder()));
    if (capability != signin::Tribool::kUnknown) {
      SetCapabilityForAccount(
          identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
          signin::TriboolToBoolOrDie(capability));
    }
  }

  // Sets the workspace eligibility.
  void SetWorkspaceEligibility(std::optional<bool> is_disabled) {
    gemini_service_->SetIsDisabledByGeminiPolicy(is_disabled);
  }

  void SetCapabilityForAccount(const CoreAccountId& account_id,
                               bool capability) {
    AccountInfo account_info =
        identity_manager_->FindExtendedAccountInfoByAccountId(account_id);
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(capability);
    mutator.set_can_use_gemini_in_chrome(capability);
    signin::UpdateAccountInfoForAccount(identity_manager_, account_info);
  }

  FakeSystemIdentityManager* fake_system_identity_manager() {
    return FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager());
  }

  // Environment objects are declared first, so they are destroyed last.
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  base::test::ScopedFeatureList scoped_feature_list_;

  // Active profile under test (personal profile by default, or managed profile
  // after `SignInManagedAccountWithCapability`) and its associated services.
  raw_ptr<TestProfileIOS> profile_;
  raw_ptr<PrefService> pref_service_;
  raw_ptr<AuthenticationService> auth_service_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<OptimizationGuideService> optimization_guide_service_;
  raw_ptr<GeminiServiceImpl> gemini_service_;

  base::HistogramTester histogram_tester_;
};

// Tests that a user is considered eligible if they are signed in and their
// account has the `can_use_model_execution_features` capability.
TEST_F(GeminiServiceImplTest, IsProfileEligibleForGemini_WhenUserIsEligible) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/false);

  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());
  histogram_tester_.ExpectTotalCount(kGeminiIneligibilityReasonHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram,
                                       /*sample=*/true,
                                       /*expected_count=*/1);
}

// Tests that a user is ineligible if they are signed in but their account
// capability is explicitly false.
TEST_F(GeminiServiceImplTest,
       IsProfileEligibleForGemini_IneligibleByCapability) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kFalse);
  SetWorkspaceEligibility(/*is_disabled=*/false);
  pref_service_->SetInteger(prefs::kGeminiEnabledByPolicy,
                            static_cast<int>(gemini::SettingsPolicy::kAllowed));

  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
  histogram_tester_.ExpectUniqueSample(
      kGeminiIneligibilityReasonHistogram,
      IOSGeminiIneligibilityReason::kInsufficientAccountCapability, 1);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram,
                                       /*sample=*/false,
                                       /*expected_count=*/1);
}

// Tests that a user is ineligible if the Gemini policy is disabled.
TEST_F(GeminiServiceImplTest,
       IsProfileEligibleForGemini_IneligibleByGeminiPolicy) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/false);
  pref_service_->SetInteger(
      prefs::kGeminiEnabledByPolicy,
      static_cast<int>(gemini::SettingsPolicy::kNotAllowed));

  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
  histogram_tester_.ExpectUniqueSample(
      kGeminiIneligibilityReasonHistogram,
      IOSGeminiIneligibilityReason::kChromeEnterpriseDisabled, 1);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram,
                                       /*sample=*/false,
                                       /*expected_count=*/1);
}

// Tests that a user is eligible if the Gemini policy is explicitly allowed,
// even when `kGenAiEnabledByPolicy` is `kNotAllowed`.
TEST_F(GeminiServiceImplTest, IsProfileEligibleForGemini_EligibleByPolicy) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/false);
  pref_service_->SetInteger(
      prefs::kGenAiEnabledByPolicy,
      static_cast<int>(gemini::GenAiDefaultSettingsPolicy::kNotAllowed));
  pref_service_->SetInteger(prefs::kGeminiEnabledByPolicy,
                            static_cast<int>(gemini::SettingsPolicy::kAllowed));

  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());
  histogram_tester_.ExpectTotalCount(kGeminiIneligibilityReasonHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram,
                                       /*sample=*/true,
                                       /*expected_count=*/1);
}

// Tests that a user is ineligible if they are not signed in to a primary
// account.
TEST_F(GeminiServiceImplTest,
       IsProfileEligibleForGemini_IneligibleWhenSignedOut) {
  // The default state is signed out.
  EXPECT_FALSE(
      identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
  histogram_tester_.ExpectBucketCount(
      kGeminiIneligibilityReasonHistogram,
      IOSGeminiIneligibilityReason::kAccountUnauthenticated, 1);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram,
                                       /*sample=*/false,
                                       /*expected_count=*/1);
}

// Tests that a user is ineligible if they are signed in to a primary
// account but their account capabilities are unknown.
TEST_F(GeminiServiceImplTest,
       IsProfileEligibleForGemini_IneligibleWhenCapabilityIsUnknown) {
  // Sign in without setting any capabilities.
  SignInUnmanagedAccountWithCapability(signin::Tribool::kUnknown);

  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
  histogram_tester_.ExpectUniqueSample(
      kGeminiIneligibilityReasonHistogram,
      IOSGeminiIneligibilityReason::kInsufficientAccountCapability, 1);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram,
                                       /*sample=*/false,
                                       /*expected_count=*/1);
}

// Tests that a user is ineligible if the Gemini workspace is restricted.
TEST_F(GeminiServiceImplTest,
       IsProfileEligibleForGemini_IneligibleWithRestrictedWorkspace) {
  // Sign in with workspace set to non eligible
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/true);

  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
  histogram_tester_.ExpectUniqueSample(
      kGeminiIneligibilityReasonHistogram,
      IOSGeminiIneligibilityReason::kWorkspaceRestricted, 1);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram,
                                       /*sample=*/false,
                                       /*expected_count=*/1);
}

// Tests that for a managed account, the user is ineligible until the
// workspace response arrives, but we don't log the workspace restriction.
TEST_F(GeminiServiceImplTest,
       IsProfileEligibleForGemini_ManagedAccountPending) {
  SignInManagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/std::nullopt);

  // Should be ineligible because it's managed and response is pending.
  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());

  // Verify that the primary identity is now flagged as managed.
  EXPECT_TRUE(auth_service_->HasPrimaryIdentityManaged());

  // Workspace restriction should NOT be logged.
  histogram_tester_.ExpectBucketCount(
      kGeminiIneligibilityReasonHistogram,
      IOSGeminiIneligibilityReason::kWorkspaceRestricted, 0);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram, false, 1);
}

// Tests that for a managed account, once the workspace response arrives and
// confirms it is restricted, we do log the workspace restriction.
TEST_F(GeminiServiceImplTest,
       IsProfileEligibleForGemini_ManagedAccountRestricted) {
  SignInManagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/true);

  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());

  // Workspace restriction SHOULD be logged.
  histogram_tester_.ExpectBucketCount(
      kGeminiIneligibilityReasonHistogram,
      IOSGeminiIneligibilityReason::kWorkspaceRestricted, 1);
  histogram_tester_.ExpectUniqueSample(kEligibilityHistogram, false, 1);
}

// Tests that LogUserConsentState correctly logs the consent flow state when
// the profile is eligible.
TEST_F(GeminiServiceImplTest, LogUserConsentState_LogsWhenEligible) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/false);

  // Explicitly set to no consent.
  pref_service_->SetBoolean(prefs::kIOSBwgConsent, false);
  // Triggering IsProfileEligibleForGemini should log the state.
  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());

  histogram_tester_.ExpectUniqueSample(kGeminiFirstRunStateHistogram,
                                       gemini::FirstRunState::kPending, 1);

  // Changing state and checking eligibility again should log the new state.
  pref_service_->SetBoolean(prefs::kIOSBwgConsent, true);
  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());

  histogram_tester_.ExpectBucketCount(kGeminiFirstRunStateHistogram,
                                      gemini::FirstRunState::kCompleted, 1);
  histogram_tester_.ExpectTotalCount(kGeminiFirstRunStateHistogram, 2);
}

// Tests that when the user is signed out, the workspace policy check is not
// pending, and the user is ineligible.
TEST_F(GeminiServiceImplTest, CheckGeminiEnterpriseEligibility_SignedOut) {
  // Ensure we are signed out.
  ASSERT_FALSE(
      identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Call the check (or trigger it).
  gemini_service_->CheckGeminiEnterpriseEligibilityIfNeeded();

  // The check should not be pending.
  EXPECT_FALSE(gemini_service_->IsWorkspacePolicyCheckPending());
  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
}

// Tests that when the user signs in, the workspace policy check becomes pending
// (std::nullopt) synchronously.
TEST_F(GeminiServiceImplTest, CheckGeminiEnterpriseEligibility_SignInPending) {
  // Start signed out.
  gemini_service_->CheckGeminiEnterpriseEligibilityIfNeeded();
  ASSERT_FALSE(gemini_service_->IsWorkspacePolicyCheckPending());

  // Sign in. This triggers OnPrimaryAccountChanged, which calls
  // CheckGeminiEnterpriseEligibility.
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);

  // It should now be pending (std::nullopt) synchronously.
  EXPECT_TRUE(gemini_service_->IsWorkspacePolicyCheckPending());
}

// Tests that updating the primary account's extended info (e.g. capabilities)
// correctly updates the service's eligibility.
TEST_F(GeminiServiceImplTest, OnExtendedAccountInfoUpdated_UpdatesEligibility) {
  // Sign in with unknown capability first.
  SignInUnmanagedAccountWithCapability(signin::Tribool::kUnknown);
  SetWorkspaceEligibility(/*is_disabled=*/false);

  // User should be ineligible because capabilities are unknown.
  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());

  // Trigger extended account info update for the primary account, setting
  // capabilities to true.
  AccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByAccountId(
          identity_manager_->GetPrimaryAccountId(
              signin::ConsentLevel::kSignin));
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(true);
  mutator.set_can_use_gemini_in_chrome(true);
  signin::UpdateAccountInfoForAccount(identity_manager_, account_info);

  // User should now be eligible.
  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());
}

// Tests that a refresh token error state update for the primary account
// correctly updates the service's eligibility.
TEST_F(GeminiServiceImplTest,
       OnErrorStateOfRefreshTokenUpdatedForAccount_UpdatesEligibility) {
  // Sign in as eligible.
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/false);
  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());

  // Trigger refresh token error state update to make it invalid.
  CoreAccountId account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager_, account_id,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  // User should now be ineligible.
  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
}

// Tests that changing the Gemini policy pref dynamically updates the service's
// eligibility.
TEST_F(GeminiServiceImplTest, OnPolicyPrefChanged_UpdatesEligibility) {
  // Sign in as eligible.
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  SetWorkspaceEligibility(/*is_disabled=*/false);
  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());

  // Trigger Gemini policy preference change (disallow).
  pref_service_->SetInteger(
      prefs::kGeminiEnabledByPolicy,
      static_cast<int>(gemini::SettingsPolicy::kNotAllowed));
  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());

  // Re-allow Gemini policy and verify the user is eligible again.
  pref_service_->SetInteger(prefs::kGeminiEnabledByPolicy,
                            static_cast<int>(gemini::SettingsPolicy::kAllowed));
  EXPECT_TRUE(gemini_service_->IsProfileEligibleForGemini());
}

// Tests that the MQLS client ID is returned by default for an unmanaged account
// with the model execution capability.
TEST_F(GeminiServiceImplTest, GetModelQualityClientID_UnmanagedAccount) {
  scoped_feature_list_.InitAndEnableFeature(kGeminiModelQualityClientID);
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(),
            optimization_guide::GetOrCreateGlicModelQualityClientId(
                GetApplicationContext()->GetLocalState()));
}

// Tests that no MQLS client ID is returned when `kGeminiModelQualityClientID`
// is disabled.
TEST_F(GeminiServiceImplTest, GetModelQualityClientID_NulloptWhenDisabled) {
  scoped_feature_list_.InitAndDisableFeature(kGeminiModelQualityClientID);
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(), std::nullopt);
}

// Tests that no MQLS client ID is returned when the account lacks the model
// execution capability.
TEST_F(GeminiServiceImplTest,
       GetModelQualityClientID_NulloptWithoutModelExecutionCapability) {
  scoped_feature_list_.InitAndEnableFeature(kGeminiModelQualityClientID);
  SignInUnmanagedAccountWithCapability(signin::Tribool::kFalse);

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(), std::nullopt);
}

// Tests that no MQLS client ID is returned when `GenAiDefaultSettings` does not
// allow improving models.
TEST_F(GeminiServiceImplTest,
       GetModelQualityClientID_NulloptWhenPolicyDisallowsImprovingModels) {
  scoped_feature_list_.InitAndEnableFeature(kGeminiModelQualityClientID);
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  pref_service_->SetInteger(
      prefs::kGenAiEnabledByPolicy,
      static_cast<int>(
          gemini::GenAiDefaultSettingsPolicy::kAllowedWithoutImprovingModels));

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(), std::nullopt);
}

// Tests that a managed browser requires `GenAiDefaultSettings` to be explicitly
// set to allow improving models.
TEST_F(GeminiServiceImplTest,
       GetModelQualityClientID_ManagedBrowserRequiresExplicitPolicy) {
  scoped_feature_list_.InitAndEnableFeature(kGeminiModelQualityClientID);
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::EnterpriseManagementAuthority::CLOUD);

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(), std::nullopt);

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGenAiEnabledByPolicy,
      base::Value(static_cast<int>(
          gemini::GenAiDefaultSettingsPolicy::kAllowedImprovingModels)));
  EXPECT_EQ(gemini_service_->GetModelQualityClientID(),
            optimization_guide::GetOrCreateGlicModelQualityClientId(
                GetApplicationContext()->GetLocalState()));
}

// Tests that a platform-managed device requires `GenAiDefaultSettings` to be
// explicitly set to allow improving models.
TEST_F(GeminiServiceImplTest,
       GetModelQualityClientID_PlatformManagedRequiresExplicitPolicy) {
  scoped_feature_list_.InitAndEnableFeature(kGeminiModelQualityClientID);
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(), std::nullopt);

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGenAiEnabledByPolicy,
      base::Value(static_cast<int>(
          gemini::GenAiDefaultSettingsPolicy::kAllowedImprovingModels)));
  EXPECT_EQ(gemini_service_->GetModelQualityClientID(),
            optimization_guide::GetOrCreateGlicModelQualityClientId(
                GetApplicationContext()->GetLocalState()));
}

// Tests that a managed account requires `GenAiDefaultSettings` to be explicitly
// set to allow improving models.
TEST_F(GeminiServiceImplTest,
       GetModelQualityClientID_ManagedAccountRequiresExplicitPolicy) {
  scoped_feature_list_.InitAndEnableFeature(kGeminiModelQualityClientID);
  SignInManagedAccountWithCapability(signin::Tribool::kTrue);

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(), std::nullopt);

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGenAiEnabledByPolicy,
      base::Value(static_cast<int>(
          gemini::GenAiDefaultSettingsPolicy::kAllowedImprovingModels)));
  EXPECT_EQ(gemini_service_->GetModelQualityClientID(),
            optimization_guide::GetOrCreateGlicModelQualityClientId(
                GetApplicationContext()->GetLocalState()));
}

// Tests that an account whose hosted domain is not yet known is treated as
// managed and requires `GenAiDefaultSettings` to be explicitly set to allow
// improving models.
TEST_F(GeminiServiceImplTest,
       GetModelQualityClientID_UnknownHostedDomainRequiresExplicitPolicy) {
  scoped_feature_list_.InitAndEnableFeature(kGeminiModelQualityClientID);
  // Prevent hosted domain fetches from completing so the account's managed
  // status stays `kUnknown`.
  base::ScopedClosureRunner reset_hosted_domain_override =
      fake_system_identity_manager()->OverrideGetHostedDomainImplementation(
          base::BindRepeating(
              [](id<SystemIdentity>,
                 SystemIdentityManager::HostedDomainCallback) {}));
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentity(identity);
  profile_manager_.GetProfileAttributesStorage()
      ->UpdateAttributesForProfileWithName(
          profile_->GetProfileName(),
          base::BindOnce(
              [](const GaiaId& gaia_id, ProfileAttributesIOS& attr) {
                auto gaia_ids = attr.GetAttachedGaiaIds();
                gaia_ids.insert(gaia_id);
                attr.SetAttachedGaiaIds(gaia_ids);
              },
              identity.gaiaId));
  auth_service_->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
  const CoreAccountId account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  SetCapabilityForAccount(account_id, /*capability=*/true);
  ASSERT_EQ(identity_manager_->FindExtendedAccountInfoByAccountId(account_id)
                .IsManaged(),
            signin::Tribool::kUnknown);

  EXPECT_EQ(gemini_service_->GetModelQualityClientID(), std::nullopt);

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGenAiEnabledByPolicy,
      base::Value(static_cast<int>(
          gemini::GenAiDefaultSettingsPolicy::kAllowedImprovingModels)));
  EXPECT_EQ(gemini_service_->GetModelQualityClientID(),
            optimization_guide::GetOrCreateGlicModelQualityClientId(
                GetApplicationContext()->GetLocalState()));
}

// Tests that creating a `GeminiServiceImpl` records the state of the Gemini
// suggestions preference when contextual cues are enabled.
TEST_F(GeminiServiceImplTest, RecordsSuggestionsSettingWhenCuesEnabled) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu, contextual_cueing::kGeminiContextualSuggestionsCues},
      {});

  base::HistogramTester enabled_histogram_tester;
  GeminiServiceImpl enabled_service(
      auth_service_, identity_manager_, pref_service_,
      optimization_guide_service_,
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      GetApplicationContext()->GetLocalState());
  enabled_histogram_tester.ExpectUniqueSample(
      kGeminiSuggestionsSettingEnabledHistogram, true, 1);
  enabled_service.Shutdown();

  pref_service_->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, false);
  base::HistogramTester disabled_histogram_tester;
  GeminiServiceImpl disabled_service(
      auth_service_, identity_manager_, pref_service_,
      optimization_guide_service_,
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      GetApplicationContext()->GetLocalState());
  disabled_histogram_tester.ExpectUniqueSample(
      kGeminiSuggestionsSettingEnabledHistogram, false, 1);
  disabled_service.Shutdown();
}

// Tests that creating a `GeminiServiceImpl` does not record the state of the
// Gemini suggestions preference when contextual cues are disabled.
TEST_F(GeminiServiceImplTest, DoesNotRecordSuggestionsSettingWhenCuesDisabled) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu}, {contextual_cueing::kGeminiContextualSuggestionsCues});

  base::HistogramTester histogram_tester;
  GeminiServiceImpl service(
      auth_service_, identity_manager_, pref_service_,
      optimization_guide_service_,
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      GetApplicationContext()->GetLocalState());
  histogram_tester.ExpectTotalCount(kGeminiSuggestionsSettingEnabledHistogram,
                                    0);
  service.Shutdown();
}

// Tests that creating a `GeminiServiceImpl` records the state of the Gemini
// Auto Browse preference when Gemini Actor is enabled.
TEST_F(GeminiServiceImplTest, RecordsAutoBrowseSettingWhenActorEnabled) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu, kActorTools, kGeminiActor}, {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini Actor is unsupported on this form factor.";
  }

  base::HistogramTester enabled_histogram_tester;
  GeminiServiceImpl enabled_service(
      auth_service_, identity_manager_, pref_service_,
      optimization_guide_service_,
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      GetApplicationContext()->GetLocalState());
  enabled_histogram_tester.ExpectUniqueSample(
      kGeminiAutoBrowseSettingEnabledHistogram, true, 1);
  enabled_service.Shutdown();

  pref_service_->SetBoolean(prefs::kIOSGeminiAutoBrowseSetting, false);
  base::HistogramTester disabled_histogram_tester;
  GeminiServiceImpl disabled_service(
      auth_service_, identity_manager_, pref_service_,
      optimization_guide_service_,
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      GetApplicationContext()->GetLocalState());
  disabled_histogram_tester.ExpectUniqueSample(
      kGeminiAutoBrowseSettingEnabledHistogram, false, 1);
  disabled_service.Shutdown();
}

// Tests that creating a `GeminiServiceImpl` does not record the state of the
// Gemini Auto Browse preference when Gemini Actor is disabled.
TEST_F(GeminiServiceImplTest, DoesNotRecordAutoBrowseSettingWhenActorDisabled) {
  scoped_feature_list_.InitWithFeatures({kPageActionMenu}, {kGeminiActor});

  base::HistogramTester histogram_tester;
  GeminiServiceImpl service(
      auth_service_, identity_manager_, pref_service_,
      optimization_guide_service_,
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::BrowserManagementServiceFactory::GetForPlatform(),
      GetApplicationContext()->GetLocalState());
  histogram_tester.ExpectTotalCount(kGeminiAutoBrowseSettingEnabledHistogram,
                                    0);
  service.Shutdown();
}

// Tests that `GetActuationPolicyChecker()` returns a live policy checker before
// `Shutdown()` and resets it (invalidating weak pointers) on `Shutdown()`.
TEST_F(GeminiServiceImplTest, ActuationPolicyCheckerResetsOnShutdown) {
  actor::EnterprisePolicyChecker* policy_checker =
      gemini_service_->GetActuationPolicyChecker();
  ASSERT_NE(nullptr, policy_checker);
  base::WeakPtr<actor::EnterprisePolicyChecker> weak_checker =
      policy_checker->GetWeakPtr();
  ASSERT_TRUE(weak_checker);

  gemini_service_->Shutdown();

  EXPECT_EQ(nullptr, gemini_service_->GetActuationPolicyChecker());
  EXPECT_FALSE(weak_checker);
}

// Tests that `GeminiServiceImpl` forwards Gemini Workspace policy results to
// its actuation policy checker for both consumer and managed accounts.
TEST_F(GeminiServiceImplTest, ActuationPolicyCheckerReflectsWorkspacePolicy) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  actor::EnterprisePolicyChecker* consumer_checker =
      gemini_service_->GetActuationPolicyChecker();
  ASSERT_NE(nullptr, consumer_checker);
  EXPECT_TRUE(consumer_checker->CanActOnWeb());

  SetWorkspaceEligibility(/*is_disabled=*/true);
  EXPECT_FALSE(consumer_checker->CanActOnWeb());

  SetWorkspaceEligibility(/*is_disabled=*/false);
  EXPECT_TRUE(consumer_checker->CanActOnWeb());

  SignInManagedAccountWithCapability(signin::Tribool::kTrue);
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::EnterpriseManagementAuthority::CLOUD);
  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGeminiActOnWebSettings,
      base::Value(kGeminiActOnWebSettingsEnabled));
  actor::EnterprisePolicyChecker* managed_checker =
      gemini_service_->GetActuationPolicyChecker();
  ASSERT_NE(nullptr, managed_checker);

  // Starts pending on a fresh managed profile, failing open to match desktop.
  EXPECT_TRUE(managed_checker->CanActOnWeb());

  SetWorkspaceEligibility(/*is_disabled=*/true);
  EXPECT_FALSE(managed_checker->CanActOnWeb());

  SetWorkspaceEligibility(/*is_disabled=*/false);
  EXPECT_TRUE(managed_checker->CanActOnWeb());

  // Resetting to pending after a restriction clears the block and fails open.
  SetWorkspaceEligibility(/*is_disabled=*/true);
  ASSERT_FALSE(managed_checker->CanActOnWeb());
  SetWorkspaceEligibility(/*is_disabled=*/std::nullopt);
  EXPECT_TRUE(managed_checker->CanActOnWeb());
}

// Tests that signing out clears a cached workspace restriction so a subsequent
// consumer sign-in does not inherit the prior account's restriction.
TEST_F(GeminiServiceImplTest,
       ActuationPolicyCheckerResetsWorkspacePolicyOnSignOut) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  actor::EnterprisePolicyChecker* checker =
      gemini_service_->GetActuationPolicyChecker();
  ASSERT_NE(nullptr, checker);
  SetWorkspaceEligibility(/*is_disabled=*/true);
  ASSERT_FALSE(checker->CanActOnWeb());

  auth_service_->SignOut(signin_metrics::ProfileSignout::kTest);
  EXPECT_FALSE(checker->CanActOnWeb());

  FakeSystemIdentity* second_identity = [FakeSystemIdentity fakeIdentity2];
  fake_system_identity_manager()->AddIdentity(second_identity);
  auth_service_->SignIn(second_identity,
                        signin_metrics::AccessPoint::kStartPage);
  SetCapabilityForAccount(
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
      /*capability=*/true);

  EXPECT_TRUE(checker->CanActOnWeb());
}

// Tests that a same-account refresh-token update preserves a cached workspace
// restriction while the new eligibility check is in flight.
TEST_F(GeminiServiceImplTest,
       RefreshTokenUpdatePreservesCachedWorkspaceRestriction) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  actor::EnterprisePolicyChecker* checker =
      gemini_service_->GetActuationPolicyChecker();
  ASSERT_NE(nullptr, checker);
  SetWorkspaceEligibility(/*is_disabled=*/true);
  ASSERT_FALSE(checker->CanActOnWeb());

  gemini_service_->OnRefreshTokenUpdatedForAccount(
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));

  EXPECT_FALSE(checker->CanActOnWeb());
  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
}

// Tests that updating workspace policy after `Shutdown()` does not crash when
// the actuation policy checker has already been reset.
TEST_F(GeminiServiceImplTest, SetWorkspacePolicyAfterShutdownDoesNotCrash) {
  gemini_service_->Shutdown();
  ASSERT_EQ(nullptr, gemini_service_->GetActuationPolicyChecker());

  SetWorkspaceEligibility(/*is_disabled=*/true);
  EXPECT_EQ(nullptr, gemini_service_->GetActuationPolicyChecker());
}

// Tests that a non-`kSignin` primary account event for the same account does
// not reset a cached workspace restriction or briefly fail open.
TEST_F(GeminiServiceImplTest,
       NonSigninPrimaryAccountEventPreservesCachedWorkspaceRestriction) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  actor::EnterprisePolicyChecker* checker =
      gemini_service_->GetActuationPolicyChecker();
  ASSERT_NE(nullptr, checker);
  SetWorkspaceEligibility(/*is_disabled=*/true);
  ASSERT_FALSE(checker->CanActOnWeb());

  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  const signin::PrimaryAccountChangeEvent::State signin_state(
      primary_account, signin::ConsentLevel::kSignin);
  const signin::PrimaryAccountChangeEvent non_signin_event(
      signin_state, signin_state, signin_metrics::AccessPoint::kStartPage);
  ASSERT_EQ(non_signin_event.GetEventTypeFor(signin::ConsentLevel::kSignin),
            signin::PrimaryAccountChangeEvent::Type::kNone);

  gemini_service_->OnPrimaryAccountChanged(non_signin_event);

  EXPECT_FALSE(checker->CanActOnWeb());
  EXPECT_FALSE(gemini_service_->IsProfileEligibleForGemini());
}

// Tests that switching accounts from a restricted account to an already-capable
// account clears the cached workspace restriction before downstream observers
// react and notifies `AddCanActOnWebChangedCallback()` with true once.
TEST_F(GeminiServiceImplTest,
       ActuationPolicyCheckerResetsWorkspacePolicyOnAccountSwitch) {
  SignInUnmanagedAccountWithCapability(signin::Tribool::kTrue);
  actor::EnterprisePolicyChecker* checker =
      gemini_service_->GetActuationPolicyChecker();
  ASSERT_NE(nullptr, checker);
  SetWorkspaceEligibility(/*is_disabled=*/true);
  ASSERT_FALSE(checker->CanActOnWeb());

  FakeSystemIdentity* second_identity = [FakeSystemIdentity fakeIdentity2];
  fake_system_identity_manager()->AddIdentity(second_identity);
  AccountCapabilitiesTestMutator* second_mutator =
      fake_system_identity_manager()->GetPendingCapabilitiesMutator(
          second_identity);
  second_mutator->set_can_use_model_execution_features(true);
  second_mutator->set_can_use_gemini_in_chrome(true);

  std::vector<bool> notifications;
  base::CallbackListSubscription subscription =
      checker->AddCanActOnWebChangedCallback(
          base::BindRepeating([](std::vector<bool>* values,
                                 bool can_act) { values->push_back(can_act); },
                              &notifications));
  SigninActuationEligibilityObserver observer(identity_manager_, checker);

  {
    base::ScopedClosureRunner batch =
        identity_manager_->StartBatchOfPrimaryAccountChanges();
    auth_service_->SignOut(signin_metrics::ProfileSignout::kTest);
    // `SignOut()` reloads accounts into `IdentityManager`; flush async
    // capability fetches so `second_identity` is already capable when `SignIn`
    // fires `OnPrimaryAccountChanged()`.
    fake_system_identity_manager()->WaitForServiceCallbacksToComplete();
    ASSERT_EQ(identity_manager_
                  ->FindExtendedAccountInfoByAccountId(
                      CoreAccountId::FromGaiaId(second_identity.gaiaId))
                  .GetAccountCapabilities()
                  .can_use_model_execution_features(),
              signin::Tribool::kTrue);
    auth_service_->SignIn(second_identity,
                          signin_metrics::AccessPoint::kStartPage);
  }

  EXPECT_EQ(observer.can_act_on_signin(), std::optional<bool>(true));
  EXPECT_EQ(notifications, std::vector<bool>{true});
  EXPECT_TRUE(checker->CanActOnWeb());
}
