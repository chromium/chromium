// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_native_fre_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/android_info.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/host/glic_webui.mojom-shared.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

class FakeDelegate : public GlicNativeFreController::Delegate {
 public:
  struct PromoteActiveCall {
    mojom::InvocationSource invocation_source;
    std::optional<std::string> prompt_suggestion;
  };
  struct UpdateInactiveCall {
    mojom::InvocationSource invocation_source;
    std::optional<std::string> prompt_suggestion;
    mojom::FreOverride fre_override;
  };

  bool HasActiveEmbedder() const override { return has_active_embedder_; }
  bool HasPrimaryWebClient() const override { return has_primary_web_client_; }

  void PromoteActiveEmbedderToNativeFre(
      mojom::InvocationSource invocation_source,
      std::optional<std::string> prompt_suggestion) override {
    promote_active_calls_.push_back(
        {invocation_source, std::move(prompt_suggestion)});
    if (on_promote_active_) {
      std::move(on_promote_active_).Run();
    }
  }

  void UpdateInactivePendingFreOverride(
      mojom::InvocationSource invocation_source,
      std::optional<std::string> prompt_suggestion,
      mojom::FreOverride fre_override) override {
    update_inactive_calls_.push_back(
        {invocation_source, std::move(prompt_suggestion), fre_override});
  }

  bool has_active_embedder_ = false;
  bool has_primary_web_client_ = false;
  base::OnceClosure on_promote_active_;
  std::vector<PromoteActiveCall> promote_active_calls_;
  std::vector<UpdateInactiveCall> update_inactive_calls_;
};

class GlicNativeFreControllerTest : public testing::Test {
 protected:
  GlicNativeFreControllerTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlic, features::kGlicRollout,
         features::kGlicShowForSignedOut, features::kGlicNativeFreAndroid},
        {features::kGlicCountryFiltering, features::kGlicLocaleFiltering,
         features::kGlicUserStatusCheck, features::kGlicMessageFirstFre,
         features::kGlicActionFirstFRE});
  }

  void SetUp() override {
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "Glic requires Android S+";
    }
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kTestType);
    GlicEnabling::SetSystemRequirementMetForTesting(true);
    management_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForPlatform(),
            policy::EnterpriseManagementAuthority::NONE);
    testing_profile_manager_ =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
    profile_ = testing_profile_manager_->CreateTestingProfile(
        TestingProfile::kDefaultProfileUserName, /*prefs=*/nullptr,
        base::UTF8ToUTF16(TestingProfile::kDefaultProfileUserName),
        /*avatar_id=*/0,
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories());
    testing_profile_manager_->profile_manager()
        ->GetProfileAttributesStorage()
        .GetProfileAttributesWithPath(profile_->GetPath())
        ->SetAvatarIconIndex(profiles::GetModernAvatarIconStartIndex());
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_);
    enabling_ = GlicEnabling::CreateForTesting(
        profile_, &testing_profile_manager_->profile_manager()
                       ->GetProfileAttributesStorage());
    metrics_ = std::make_unique<GlicInstanceMetrics>(&profile_metrics_service_,
                                                     profile_);
    controller_ = std::make_unique<GlicNativeFreController>(
        *profile_, *enabling_, *metrics_, delegate_);

    // Start in kSignInRequired while keeping the profile otherwise eligible.
    SignInEligibleAdult();
    identity_adaptor_->identity_test_env()
        ->SetInvalidRefreshTokenForPrimaryAccount();
    ASSERT_EQ(GlicEnabling::GetProfileReadyState(profile_),
              mojom::ProfileReadyState::kSignInRequired);
  }

  void TearDown() override {
    GlicEnabling::SetSystemRequirementMetForTesting(std::nullopt);
    if (IsSkipped()) {
      return;
    }
    controller_.reset();
    metrics_.reset();
    enabling_.reset();
    identity_adaptor_.reset();
    profile_ = nullptr;
    testing_profile_manager_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
    management_override_.reset();
  }

  void SignInEligibleAdult() {
    auto* identity_env = identity_adaptor_->identity_test_env();
    AccountInfo info = identity_env->MakePrimaryAccountAvailable(
        "corp@google.com", signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&info);
    mutator.set_can_use_gemini_in_chrome(true);
    mutator.set_can_use_model_execution_features(true);
    signin::UpdateAccountInfoForAccount(identity_env->identity_manager(), info);
  }

  void SignInIneligibleMinor() {
    auto* identity_env = identity_adaptor_->identity_test_env();
    AccountInfo info = identity_env->MakePrimaryAccountAvailable(
        "minor@google.com", signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&info);
    mutator.set_can_use_gemini_in_chrome(true);
    mutator.set_can_use_model_execution_features(false);
    signin::UpdateAccountInfoForAccount(identity_env->identity_manager(), info);
  }

  void TransitionProfileToReady() {
    identity_adaptor_->identity_test_env()->SetRefreshTokenForPrimaryAccount();
    ASSERT_EQ(GlicEnabling::GetProfileReadyState(profile_),
              mojom::ProfileReadyState::kReady);
  }

  ShowOptions MakeShowOptions(
      mojom::InvocationSource source = mojom::InvocationSource::kOsButton,
      bool defer_native_fre_until_ready = true,
      std::optional<std::string> prompt_suggestion = std::nullopt) {
    ShowOptions options = ShowOptions::ForSidePanel(mock_tab_);
    options.invocation_source = source;
    options.defer_native_fre_until_ready = defer_native_fre_until_ready;
    options.prompt_suggestion = std::move(prompt_suggestion);
    return options;
  }

  void ArmWaiting(
      mojom::InvocationSource source = mojom::InvocationSource::kOsButton,
      std::optional<std::string> prompt_suggestion = std::nullopt) {
    ShowOptions options =
        MakeShowOptions(source, /*defer_native_fre_until_ready=*/true,
                        std::move(prompt_suggestion));
    const bool arm_waiting = controller_->ResolveForShow(options);
    ASSERT_TRUE(arm_waiting);
    controller_->OnShowingActive(options, arm_waiting);
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedCommandLine scoped_command_line_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      management_override_;
  raw_ptr<TestingProfileManager> testing_profile_manager_ = nullptr;
  raw_ptr<TestingProfile> profile_ = nullptr;
  metrics::ProfileMetricsService profile_metrics_service_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
  std::unique_ptr<GlicEnabling> enabling_;
  std::unique_ptr<GlicInstanceMetrics> metrics_;
  FakeDelegate delegate_;
  std::unique_ptr<GlicNativeFreController> controller_;
  tabs::MockTabInterface mock_tab_;
};

TEST_F(GlicNativeFreControllerTest,
       PromotesActiveEmbedderWhenProfileTransitionsToReady) {
  base::UserActionTester user_action_tester;
  delegate_.has_active_embedder_ = true;
  ArmWaiting(mojom::InvocationSource::kOsButton, "resume prompt");

  ShowOptions waiting_reshow =
      MakeShowOptions(mojom::InvocationSource::kReshowInactive,
                      /*defer_native_fre_until_ready=*/false);
  ASSERT_FALSE(controller_->ResolveForShow(waiting_reshow));
  controller_->OnShowingActive(waiting_reshow, /*arm_waiting=*/false);

  TransitionProfileToReady();

  ASSERT_EQ(delegate_.promote_active_calls_.size(), 1u);
  EXPECT_EQ(delegate_.promote_active_calls_[0].invocation_source,
            mojom::InvocationSource::kOsButton);
  EXPECT_EQ(delegate_.promote_active_calls_[0].prompt_suggestion,
            "resume prompt");
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.NativeFreTriggered"),
            1);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);
}

TEST_F(GlicNativeFreControllerTest,
       PromoteActiveDoesNotRecordWhenEmbedderDeactivatesDuringPromotion) {
  base::UserActionTester user_action_tester;
  delegate_.has_active_embedder_ = true;
  delegate_.on_promote_active_ = base::BindLambdaForTesting(
      [&]() { delegate_.has_active_embedder_ = false; });
  ArmWaiting();

  TransitionProfileToReady();

  EXPECT_EQ(delegate_.promote_active_calls_.size(), 1u);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.NativeFreTriggered"),
            0);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);

  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  delegate_.has_active_embedder_ = true;
  delegate_.on_promote_active_ =
      base::BindLambdaForTesting([&]() { controller_->OnNativeFreAccepted(); });
  ArmWaiting();
  TransitionProfileToReady();

  EXPECT_EQ(delegate_.promote_active_calls_.size(), 2u);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.NativeFreTriggered"),
            0);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);
}

TEST_F(GlicNativeFreControllerTest, PromotesInactiveWhenReadyAndReshowsActive) {
  base::UserActionTester user_action_tester;
  ArmWaiting(mojom::InvocationSource::kOsButton, "initial prompt");

  TransitionProfileToReady();

  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 1u);
  EXPECT_EQ(delegate_.update_inactive_calls_[0].invocation_source,
            mojom::InvocationSource::kOsButton);
  EXPECT_EQ(delegate_.update_inactive_calls_[0].prompt_suggestion,
            "initial prompt");
  EXPECT_EQ(delegate_.update_inactive_calls_[0].fre_override,
            mojom::FreOverride::kNativeFre);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.NativeFreTriggered"),
            0);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);

  ShowOptions reshow = MakeShowOptions(mojom::InvocationSource::kUnsupported,
                                       /*defer_native_fre_until_ready=*/false);
  reshow.is_reshow_from_inactive = true;
  EXPECT_FALSE(controller_->ResolveForShow(reshow));
  EXPECT_EQ(reshow.fre_override, mojom::FreOverride::kNativeFre);
  controller_->OnShowingActive(reshow, /*arm_waiting=*/false);
  controller_->OnReshownActive();

  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.NativeFreTriggered"),
            1);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);

  ShowOptions second_reshow =
      MakeShowOptions(mojom::InvocationSource::kReshowInactive,
                      /*defer_native_fre_until_ready=*/false);
  EXPECT_FALSE(controller_->ResolveForShow(second_reshow));
  EXPECT_EQ(second_reshow.fre_override, mojom::FreOverride::kNativeFre);
}

TEST_F(
    GlicNativeFreControllerTest,
    InactiveReshowWhilePromotedPreservesQueuedOverrideWithoutRenotifyingHost) {
  ArmWaiting(mojom::InvocationSource::kOsButton, "saved prompt");
  TransitionProfileToReady();
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 1u);

  ShowOptions peek_reshow =
      MakeShowOptions(mojom::InvocationSource::kReshowInactive,
                      /*defer_native_fre_until_ready=*/false);
  controller_->OnShowInactiveSidePanel(peek_reshow);

  EXPECT_EQ(delegate_.update_inactive_calls_.size(), 1u);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);

  ShowOptions active_reshow =
      MakeShowOptions(mojom::InvocationSource::kReshowInactive,
                      /*defer_native_fre_until_ready=*/false);
  EXPECT_FALSE(controller_->ResolveForShow(active_reshow));
  EXPECT_EQ(active_reshow.fre_override, mojom::FreOverride::kNativeFre);
}

TEST_F(GlicNativeFreControllerTest,
       InactiveReshowWhilePromotedDisarmsWhenConsentedOrIneligible) {
  ArmWaiting();
  TransitionProfileToReady();
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 1u);

  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  ShowOptions peek_reshow =
      MakeShowOptions(mojom::InvocationSource::kReshowInactive,
                      /*defer_native_fre_until_ready=*/false);
  controller_->OnShowInactiveSidePanel(peek_reshow);

  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 2u);
  EXPECT_EQ(delegate_.update_inactive_calls_.back().fre_override,
            mojom::FreOverride::kUnspecified);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);

  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      static_cast<int>(prefs::FreStatus::kNotStarted));
  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  ArmWaiting();
  TransitionProfileToReady();
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 3u);

  identity_adaptor_->identity_test_env()->ClearPrimaryAccount();
  SignInIneligibleMinor();
  ShowOptions minor_reshow =
      MakeShowOptions(mojom::InvocationSource::kReshowInactive,
                      /*defer_native_fre_until_ready=*/false);
  controller_->OnShowInactiveSidePanel(minor_reshow);

  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 4u);
  EXPECT_EQ(delegate_.update_inactive_calls_.back().fre_override,
            mojom::FreOverride::kUnspecified);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);
}

TEST_F(GlicNativeFreControllerTest,
       ActiveNonNativeFreShowDisarmsPromotedWithoutUpdatingInactiveHost) {
  ArmWaiting();
  TransitionProfileToReady();
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 1u);

  ShowOptions non_deferring =
      MakeShowOptions(mojom::InvocationSource::kUniversalCart,
                      /*defer_native_fre_until_ready=*/false);
  const bool arm_waiting = controller_->ResolveForShow(non_deferring);
  EXPECT_FALSE(arm_waiting);
  EXPECT_EQ(non_deferring.fre_override, mojom::FreOverride::kUnspecified);
  controller_->OnShowingActive(non_deferring, arm_waiting);

  EXPECT_EQ(delegate_.update_inactive_calls_.size(), 1u);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);

  ShowOptions reshow = MakeShowOptions(mojom::InvocationSource::kUnsupported,
                                       /*defer_native_fre_until_ready=*/false);
  reshow.is_reshow_from_inactive = true;
  EXPECT_FALSE(controller_->ResolveForShow(reshow));
  EXPECT_EQ(reshow.fre_override, mojom::FreOverride::kUnspecified);
}

TEST_F(GlicNativeFreControllerTest,
       InactiveNonDeferringAndDeferredShowsDisarmWaitingAndPromoted) {
  ArmWaiting();
  ShowOptions non_deferring_inactive =
      MakeShowOptions(mojom::InvocationSource::kUniversalCart,
                      /*defer_native_fre_until_ready=*/false);
  controller_->OnShowInactiveSidePanel(non_deferring_inactive);
  TransitionProfileToReady();

  EXPECT_TRUE(delegate_.promote_active_calls_.empty());
  EXPECT_TRUE(delegate_.update_inactive_calls_.empty());
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);

  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  ArmWaiting();
  TransitionProfileToReady();
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 1u);

  controller_->OnShowInactiveSidePanel(non_deferring_inactive);
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 2u);
  EXPECT_EQ(delegate_.update_inactive_calls_.back().invocation_source,
            mojom::InvocationSource::kUniversalCart);
  EXPECT_EQ(delegate_.update_inactive_calls_.back().fre_override,
            mojom::FreOverride::kUnspecified);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);

  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  ArmWaiting();
  TransitionProfileToReady();
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 3u);

  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  ShowOptions deferred_inactive =
      MakeShowOptions(mojom::InvocationSource::kOsButton,
                      /*defer_native_fre_until_ready=*/true, "rearmed prompt");
  controller_->OnShowInactiveSidePanel(deferred_inactive);

  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 4u);
  EXPECT_EQ(delegate_.update_inactive_calls_.back().fre_override,
            mojom::FreOverride::kUnspecified);

  TransitionProfileToReady();
  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 5u);
  EXPECT_EQ(delegate_.update_inactive_calls_.back().prompt_suggestion,
            "rearmed prompt");
  EXPECT_EQ(delegate_.update_inactive_calls_.back().fre_override,
            mojom::FreOverride::kNativeFre);
}

TEST_F(GlicNativeFreControllerTest,
       InactiveReadyShowPromotesNativeFreAndPreservesHiddenClientOverride) {
  TransitionProfileToReady();
  ShowOptions ready_inactive =
      MakeShowOptions(mojom::InvocationSource::kOsButton,
                      /*defer_native_fre_until_ready=*/false, "ready prompt");
  ready_inactive.fre_override = mojom::FreOverride::kNativeFre;

  controller_->OnShowInactiveSidePanel(ready_inactive);

  ASSERT_EQ(delegate_.update_inactive_calls_.size(), 1u);
  EXPECT_EQ(delegate_.update_inactive_calls_[0].invocation_source,
            mojom::InvocationSource::kOsButton);
  EXPECT_EQ(delegate_.update_inactive_calls_[0].prompt_suggestion,
            "ready prompt");
  EXPECT_EQ(delegate_.update_inactive_calls_[0].fre_override,
            mojom::FreOverride::kNativeFre);
  EXPECT_EQ(
      controller_->ResolveFreOverride(mojom::FreOverride::kTrustFirstInline),
      mojom::FreOverride::kTrustFirstInline);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);
}

TEST_F(GlicNativeFreControllerTest,
       OnEmbedderClosedAndResetDisarmPendingNativeFre) {
  delegate_.has_active_embedder_ = true;
  ArmWaiting();
  controller_->OnEmbedderClosed(/*is_active_embedder=*/false);
  TransitionProfileToReady();
  EXPECT_EQ(delegate_.promote_active_calls_.size(), 1u);

  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  delegate_.has_active_embedder_ = false;
  ArmWaiting();
  controller_->OnEmbedderClosed(/*is_active_embedder=*/false);
  TransitionProfileToReady();
  EXPECT_TRUE(delegate_.update_inactive_calls_.empty());

  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  delegate_.has_active_embedder_ = true;
  ArmWaiting();
  controller_->OnEmbedderClosed(/*is_active_embedder=*/true);
  TransitionProfileToReady();
  EXPECT_EQ(delegate_.promote_active_calls_.size(), 1u);

  identity_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  ArmWaiting();
  controller_->Reset();
  TransitionProfileToReady();
  EXPECT_EQ(delegate_.promote_active_calls_.size(), 1u);
}

TEST_F(GlicNativeFreControllerTest, OnNativeFreAcceptedClearsActiveOverride) {
  TransitionProfileToReady();
  ShowOptions active_native_fre =
      MakeShowOptions(mojom::InvocationSource::kOsButton,
                      /*defer_native_fre_until_ready=*/true);
  ASSERT_FALSE(controller_->ResolveForShow(active_native_fre));
  ASSERT_EQ(active_native_fre.fre_override, mojom::FreOverride::kNativeFre);
  controller_->OnShowingActive(active_native_fre, /*arm_waiting=*/false);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);

  controller_->OnNativeFreAccepted();

  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);

  ShowOptions second_native_fre =
      MakeShowOptions(mojom::InvocationSource::kOsButton,
                      /*defer_native_fre_until_ready=*/true);
  ASSERT_FALSE(controller_->ResolveForShow(second_native_fre));
  controller_->OnShowingActive(second_native_fre, /*arm_waiting=*/false);
  ASSERT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);

  ShowOptions non_native_fre_show =
      MakeShowOptions(mojom::InvocationSource::kUniversalCart,
                      /*defer_native_fre_until_ready=*/false);
  ASSERT_FALSE(controller_->ResolveForShow(non_native_fre_show));
  controller_->OnShowingActive(non_native_fre_show, /*arm_waiting=*/false);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);
}

TEST_F(GlicNativeFreControllerTest,
       ReadyWithConnectedWebClientSkipsPromotionWithoutActivatingTrial) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicNativeFreAndroid, {}}}, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kGlicNativeFreAndroid);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  delegate_.has_active_embedder_ = true;
  ArmWaiting();
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  delegate_.has_primary_web_client_ = true;
  TransitionProfileToReady();

  EXPECT_TRUE(delegate_.promote_active_calls_.empty());
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(GlicNativeFreControllerTest,
       DeferredShowWithConnectedWebClientDoesNotActivateTrial) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicNativeFreAndroid, {}}}, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kGlicNativeFreAndroid);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  delegate_.has_primary_web_client_ = true;
  TransitionProfileToReady();

  ShowOptions deferred_options = MakeShowOptions();
  const bool arm_waiting = controller_->ResolveForShow(deferred_options);
  EXPECT_FALSE(arm_waiting);
  EXPECT_EQ(deferred_options.fre_override, mojom::FreOverride::kUnspecified);
  controller_->OnShowingActive(deferred_options, arm_waiting);

  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(GlicNativeFreControllerTest,
       ShowOnAlreadyActiveEmbedderPromotesToNativeFre) {
  base::UserActionTester user_action_tester;
  delegate_.has_active_embedder_ = true;
  TransitionProfileToReady();

  ShowOptions options = MakeShowOptions();
  EXPECT_TRUE(controller_->OnShowAlreadyActive(options));
  ASSERT_EQ(delegate_.promote_active_calls_.size(), 1u);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.NativeFreTriggered"),
            1);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);

  // Repeat when already active must not re-promote.
  ShowOptions repeat_options = MakeShowOptions();
  EXPECT_FALSE(controller_->OnShowAlreadyActive(repeat_options));
  EXPECT_EQ(delegate_.promote_active_calls_.size(), 1u);

  // Connected web client skips promotion.
  controller_->Reset();
  delegate_.has_primary_web_client_ = true;
  ShowOptions connected_options =
      MakeShowOptions(mojom::InvocationSource::kOsButton,
                      /*defer_native_fre_until_ready=*/false);
  connected_options.fre_override = mojom::FreOverride::kNativeFre;
  EXPECT_FALSE(controller_->OnShowAlreadyActive(connected_options));
  EXPECT_EQ(delegate_.promote_active_calls_.size(), 1u);
}

TEST_F(GlicNativeFreControllerTest,
       ConsentedBeforeReadySkipsDeferredNativeFrePromotion) {
  base::UserActionTester user_action_tester;
  delegate_.has_active_embedder_ = true;
  ArmWaiting();

  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  TransitionProfileToReady();

  EXPECT_TRUE(delegate_.promote_active_calls_.empty());
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.NativeFreTriggered"),
            0);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kUnspecified);
}

TEST_F(GlicNativeFreControllerTest,
       BackgroundTabInactiveShowPreservesActiveTabsWaitingNativeFre) {
  delegate_.has_active_embedder_ = true;
  ArmWaiting(mojom::InvocationSource::kOsButton, "active prompt");

  ShowOptions deferred_bg_show =
      MakeShowOptions(mojom::InvocationSource::kUnsupported,
                      /*defer_native_fre_until_ready=*/true);
  controller_->OnShowInactiveSidePanel(deferred_bg_show);
  ShowOptions non_deferring_bg_show =
      MakeShowOptions(mojom::InvocationSource::kUnsupported,
                      /*defer_native_fre_until_ready=*/false);
  controller_->OnShowInactiveSidePanel(non_deferring_bg_show);

  TransitionProfileToReady();

  ASSERT_EQ(delegate_.promote_active_calls_.size(), 1u);
  EXPECT_EQ(delegate_.promote_active_calls_[0].invocation_source,
            mojom::InvocationSource::kOsButton);
  EXPECT_EQ(delegate_.promote_active_calls_[0].prompt_suggestion,
            "active prompt");
  EXPECT_TRUE(delegate_.update_inactive_calls_.empty());
}

TEST_F(GlicNativeFreControllerTest, PromotesSignedOutProfileWhenSignedIn) {
  identity_adaptor_->identity_test_env()->ClearPrimaryAccount();
  ASSERT_EQ(GlicEnabling::GetNativeFreProfileEligibility(profile_),
            GlicEnabling::NativeFreProfileEligibility::kSignedOut);

  delegate_.has_active_embedder_ = true;
  ArmWaiting();
  SignInEligibleAdult();

  EXPECT_EQ(delegate_.promote_active_calls_.size(), 1u);
  EXPECT_EQ(controller_->ResolveFreOverride(mojom::FreOverride::kUnspecified),
            mojom::FreOverride::kNativeFre);
}

}  // namespace
}  // namespace glic
