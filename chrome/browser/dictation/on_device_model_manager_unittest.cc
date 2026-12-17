// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/on_device_model_manager.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/after_startup_task_utils.h"
#include "chrome/browser/dictation/fake_model_broker.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/language/core/browser/pref_names.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "media/base/media_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace dictation {

namespace {

using Availability = OnDeviceModelManager::Availability;

void FlushUiThreadTasks() {
  base::RunLoop run_loop;
  content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                               run_loop.QuitClosure());
  run_loop.Run();
}

class OnDeviceModelManagerTest : public testing::Test {
 public:
  OnDeviceModelManagerTest() {
    AfterStartupTaskUtils::SetBrowserStartupIsCompleteForTesting();
    AfterStartupTaskUtils::UnsafeResetForTesting();
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideKeyedServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  testing::NiceMock<MockOptimizationGuideKeyedService>>();
            }));
    profile_ = builder.Build();
    profile_->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                    "en-US,en");
    mock_opt_guide_ = static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(profile_.get()));
    CHECK(mock_opt_guide_);
    manager_ = std::make_unique<OnDeviceModelManager>(
        profile_.get(), /*is_enabled_by_policy=*/true);
  }

  ~OnDeviceModelManagerTest() override {
    if (manager_) {
      manager_->Shutdown();
      manager_.reset();
    }
    mock_opt_guide_ = nullptr;
    profile_.reset();
    // Drain any queued after-startup tasks (including from TestingProfile
    // services) before resetting the startup flag for subsequent tests.
    AfterStartupTaskUtils::SetBrowserStartupIsCompleteForTesting();
    AfterStartupTaskUtils::UnsafeResetForTesting();
  }

 protected:
  void BindFakeBrokerOnNextCreate() {
    EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).WillOnce([this]() {
      return std::make_unique<optimization_guide::ModelBrokerClient>(
          fake_broker_.BindAndPassRemote(), /*logger=*/nullptr);
    });
  }

  void EnableOnDeviceAndSubscribe() {
    BindFakeBrokerOnNextCreate();
    profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
    ASSERT_TRUE(fake_broker_.WaitForSubscriber());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !fake_broker_.asset_requests().empty(); }));
    fake_broker_.ClearAssetRequests();
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<MockOptimizationGuideKeyedService> mock_opt_guide_;
  std::unique_ptr<OnDeviceModelManager> manager_;
  FakeModelBroker fake_broker_;
};

TEST_F(OnDeviceModelManagerTest,
       EnablingPrefSubscribesAndRequestsBestEffortDownload) {
  base::test::ScopedFeatureList feature_list(kDictationOnDeviceSetting);
  BindFakeBrokerOnNextCreate();

  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
  ASSERT_TRUE(fake_broker_.WaitForSubscriber());
  EXPECT_EQ(fake_broker_.subscribed_use_case(),
            optimization_guide::ToUseCaseName(
                optimization_guide::mojom::OnDeviceFeature::
                    kSpeechRecognitionSmallExpertModel));

  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !fake_broker_.asset_requests().empty(); }));
  ASSERT_EQ(fake_broker_.asset_requests().size(), 1u);
  EXPECT_EQ(fake_broker_.asset_requests()[0].use_case,
            optimization_guide::ToUseCaseName(
                optimization_guide::mojom::OnDeviceFeature::
                    kSpeechRecognitionSmallExpertModel));
  EXPECT_EQ(fake_broker_.asset_requests()[0].priority,
            optimization_guide::mojom::AssetRequestPriority::kBestEffort);

  // Turning the pref off releases the broker client without creating another.
  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, false);
  EXPECT_TRUE(fake_broker_.WaitForDisconnect());
}

TEST_F(OnDeviceModelManagerTest, EnablingPrefDoesNotSubscribeWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDictationOnDeviceSetting);
  EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).Times(0);

  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
}

TEST_F(OnDeviceModelManagerTest, PolicyToggleControlsBrokerSubscription) {
  base::test::ScopedFeatureList feature_list(kDictationOnDeviceSetting);
  manager_->Shutdown();
  manager_ = std::make_unique<OnDeviceModelManager>(
      profile_.get(), /*is_enabled_by_policy=*/false);
  EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).Times(0);

  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
  testing::Mock::VerifyAndClearExpectations(mock_opt_guide_);

  // Re-enabling policy while the on-device pref is ON subscribes.
  BindFakeBrokerOnNextCreate();
  manager_->SetEnabledByPolicy(true);
  ASSERT_TRUE(fake_broker_.WaitForSubscriber());

  // Disabling policy resets the broker client.
  manager_->SetEnabledByPolicy(false);
  EXPECT_TRUE(fake_broker_.WaitForDisconnect());
}

TEST_F(OnDeviceModelManagerTest,
       StartupWithPrefAlreadyEnabledSubscribesAfterStartup) {
  base::test::ScopedFeatureList feature_list(kDictationOnDeviceSetting);
  manager_->Shutdown();
  manager_.reset();

  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
  EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).Times(0);
  manager_ = std::make_unique<OnDeviceModelManager>(
      profile_.get(), /*is_enabled_by_policy=*/true);
  FlushUiThreadTasks();
  testing::Mock::VerifyAndClearExpectations(mock_opt_guide_);

  // Once browser startup completes, the deferred task subscribes without
  // issuing an unsolicited download request.
  BindFakeBrokerOnNextCreate();
  AfterStartupTaskUtils::SetBrowserStartupIsCompleteForTesting();
  ASSERT_TRUE(fake_broker_.WaitForSubscriber());
  fake_broker_.FlushForTesting();
  EXPECT_TRUE(fake_broker_.asset_requests().empty());
}

TEST_F(OnDeviceModelManagerTest,
       ShutdownCancelsDeferredSubscriptionAndDisconnectsClient) {
  base::test::ScopedFeatureList feature_list(kDictationOnDeviceSetting);
  manager_->Shutdown();
  manager_.reset();

  // Shutdown before browser startup completes cancels the deferred subscribe.
  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
  manager_ = std::make_unique<OnDeviceModelManager>(
      profile_.get(), /*is_enabled_by_policy=*/true);
  manager_->Shutdown();
  EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).Times(0);
  AfterStartupTaskUtils::SetBrowserStartupIsCompleteForTesting();
  FlushUiThreadTasks();
  testing::Mock::VerifyAndClearExpectations(mock_opt_guide_);

  // Shutdown also releases an active broker client.
  AfterStartupTaskUtils::UnsafeResetForTesting();
  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, false);
  manager_ = std::make_unique<OnDeviceModelManager>(
      profile_.get(), /*is_enabled_by_policy=*/true);
  EnableOnDeviceAndSubscribe();
  manager_->Shutdown();
  EXPECT_TRUE(fake_broker_.WaitForDisconnect());
}

TEST_F(
    OnDeviceModelManagerTest,
    CheckAvailabilityOrRequestDownloadReturnsInitializingBeforeBrokerPushesState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kDictationOnDeviceSetting, media::kOnDeviceWebSpeechSmallExpertModel},
      {});
  EnableOnDeviceAndSubscribe();

  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kInitializing);

  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kUnknown);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kInitializing);

  // If a previously available solution disconnects without a new reason, fail
  // closed as initializing until the broker pushes the next state.
  fake_broker_.SendAvailable();
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kAvailable);
  fake_broker_.DisconnectSolution();
  EXPECT_TRUE(base::test::RunUntil([this]() {
    return manager_->CheckAvailabilityOrRequestDownload() ==
           Availability::kInitializing;
  }));
  fake_broker_.FlushForTesting();
  EXPECT_TRUE(fake_broker_.asset_requests().empty());
}

TEST_F(OnDeviceModelManagerTest,
       CheckAvailabilityOrRequestDownloadReturnsAvailableWithoutExtraRequest) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kDictationOnDeviceSetting, media::kOnDeviceWebSpeechSmallExpertModel},
      {});
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendAvailable();

  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kAvailable);
  fake_broker_.FlushForTesting();
  EXPECT_TRUE(fake_broker_.asset_requests().empty());
}

TEST_F(
    OnDeviceModelManagerTest,
    CheckAvailabilityOrRequestDownloadReturnsNotReadyForPendingAssetsAndUsage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kDictationOnDeviceSetting, media::kOnDeviceWebSpeechSmallExpertModel},
      {});
  EnableOnDeviceAndSubscribe();

  // kPendingAssets returns kNotReady and escalates to a user-blocking request.
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kNotReady);
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !fake_broker_.asset_requests().empty(); }));
  ASSERT_EQ(fake_broker_.asset_requests().size(), 1u);
  EXPECT_EQ(fake_broker_.asset_requests()[0].use_case,
            optimization_guide::ToUseCaseName(
                optimization_guide::mojom::OnDeviceFeature::
                    kSpeechRecognitionSmallExpertModel));
  EXPECT_EQ(fake_broker_.asset_requests()[0].priority,
            optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
  fake_broker_.ClearAssetRequests();

  // kPendingUsage returns kNotReady and requests assets at user-blocking
  // priority.
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingUsage);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kNotReady);
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !fake_broker_.asset_requests().empty(); }));
  ASSERT_EQ(fake_broker_.asset_requests().size(), 1u);
  EXPECT_EQ(fake_broker_.asset_requests()[0].use_case,
            optimization_guide::ToUseCaseName(
                optimization_guide::mojom::OnDeviceFeature::
                    kSpeechRecognitionSmallExpertModel));
  EXPECT_EQ(fake_broker_.asset_requests()[0].priority,
            optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
}

TEST_F(
    OnDeviceModelManagerTest,
    CheckAvailabilityOrRequestDownloadReturnsUnsupportedForNotSupportedAndTransientError) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kDictationOnDeviceSetting, media::kOnDeviceWebSpeechSmallExpertModel},
      {});
  EnableOnDeviceAndSubscribe();

  // kNotSupported returns kUnsupported without requesting assets.
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kNotSupported);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kUnsupported);
  fake_broker_.FlushForTesting();
  EXPECT_TRUE(fake_broker_.asset_requests().empty());

  // kTransientError returns kUnsupported and requests assets at user-blocking
  // priority to re-evaluate transient conditions and download promptly if they
  // have cleared.
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kTransientError);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kUnsupported);
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !fake_broker_.asset_requests().empty(); }));
  ASSERT_EQ(fake_broker_.asset_requests().size(), 1u);
  EXPECT_EQ(fake_broker_.asset_requests()[0].priority,
            optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
}

TEST_F(
    OnDeviceModelManagerTest,
    CheckAvailabilityOrRequestDownloadReturnsUnsupportedWhenFeatureDisabledOrBrokerNull) {
  // Feature flag disabled returns kUnsupported before touching the broker.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({kDictationOnDeviceSetting},
                                  {media::kOnDeviceWebSpeechSmallExpertModel});
    EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).Times(0);
    EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
              Availability::kUnsupported);
    testing::Mock::VerifyAndClearExpectations(mock_opt_guide_);
  }

  // Null ModelBrokerClient returns kUnsupported.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kDictationOnDeviceSetting, media::kOnDeviceWebSpeechSmallExpertModel},
      {});
  EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).WillRepeatedly([]() {
    return nullptr;
  });
  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kUnsupported);
}

TEST_F(OnDeviceModelManagerTest,
       CheckAvailabilityOrRequestDownloadUsesPrimaryAcceptLanguage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kDictationOnDeviceSetting, media::kOnDeviceWebSpeechSmallExpertModel},
      {});
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendAvailable();

  profile_->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                  "sv-SE,en-US");
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kUnsupported);

  profile_->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                  "  en-GB , sv-SE");
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kAvailable);

  // Empty accept-languages falls back to en-US.
  profile_->GetPrefs()->SetString(language::prefs::kAcceptLanguages, "");
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kAvailable);
}

TEST_F(OnDeviceModelManagerTest,
       CheckAvailabilityOrRequestDownloadReflectsLiveBrokerTransitions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kDictationOnDeviceSetting, media::kOnDeviceWebSpeechSmallExpertModel},
      {});
  EnableOnDeviceAndSubscribe();

  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kInitializing);

  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kNotReady);

  fake_broker_.SendAvailable();
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kAvailable);

  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kNotSupported);
  EXPECT_EQ(manager_->CheckAvailabilityOrRequestDownload(),
            Availability::kUnsupported);
}

}  // namespace

}  // namespace dictation
