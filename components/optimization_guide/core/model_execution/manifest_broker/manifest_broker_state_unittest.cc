// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_broker_state.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/execution_fence.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/trace_event/trace_event.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/fake_manifest_broker.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/manifest_component_directory.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/test_manifest_asset_manager_component_state.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/model_broker_impl.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/on_device_model_feature_adapter.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/model_execution/performance_class.h"
#include "components/optimization_guide/core/model_execution/test/fake_model_assets.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/request_builder.h"
#include "components/optimization_guide/core/model_execution/test/response_holder.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/features/example_for_testing.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/test_support/fake_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {

class ManifestBrokerStateTest : public testing::Test {
 public:
  ManifestBrokerStateTest() {}

  void SetUp() override {
    if (!features::IsOnDeviceExecutionEnabled()) {
      GTEST_SKIP() << "On-device execution is not enabled on this platform.";
    }
  }

 protected:
  ScopedModelBrokerFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeManifestBroker fake_;
};

// When the device is incapable of running models, session creations attempts
// should fail, rather than hang, and the service should shut down after the
// performance class check.
TEST_F(ManifestBrokerStateTest, CreateSessionFailedOnDeviceIncapable) {
  base::HistogramTester histogram_tester;
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());

  // Ensure the device is considered incapable of using on-device models.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      on_device_model::features::kOnDeviceModelCpuBackend);
  fake_.settings().performance_class =
      on_device_model::mojom::PerformanceClass::kVeryLow;
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  // Broker should have a Manifest that supports no features, so session
  // creations should fail (kNotSupported).
  ASSERT_FALSE(session_future.Take());

  // Performance class should have been evaluated.
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelPerformanceClass",
      OnDeviceModelPerformanceClass::kVeryLow, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInstantiated", true, 1);
  EXPECT_TRUE(fake_.launcher().did_launch_service());
  // Service should idle-out again after the performance class check.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !fake_.launcher().is_service_running(); }));
}

// When the device is incapable of downloading models due to low disk space,
// session creations attempts should fail, rather than hang.
TEST_F(ManifestBrokerStateTest, CreateSessionFailedOnNotEnoughDiskSpace) {
  base::HistogramTester histogram_tester;
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());

  // Ensure the device is considered incapable of using on-device models.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      on_device_model::features::kOnDeviceModelCpuBackend);
  fake_.component_state().SetFreeDiskSpace(base::ByteSize(1));
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  // Broker should have a Manifest that supports no features, so session
  // creations should fail (kNotSupported).
  ASSERT_FALSE(session_future.Take());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInstantiated", true, 1);
}

// Tests fallback when `max_tokens` manifest proto field is 0 or unspecified.
TEST_F(ManifestBrokerStateTest, FallbackToDefaultMaxTokens) {
  std::string name = "model_A";
  fake_.component_state().UpdateBaseModel(name + "_key", []() {
    auto base_model_asset = std::make_unique<FakeBaseModelAsset>();
    base_model_asset->set_version("1.0.0.0");
    return base_model_asset;
  }());

  ManifestBuilder builder;
  builder.Add(name + "_asset", OnDemandComponent(name + "_key", "1.0.0.0"));
  builder.Add(name + "_recipe",
              BaseModelRecipe(
                  FileReference(name + "_asset", "weights.bin"),
                  BaseModelRecipeArgs(
                      proto::BaseModelRecipe::BACKEND_TYPE_CPU,
                      proto::BaseModelRecipe::PERFORMANCE_HINT_UNSPECIFIED, {},
                      /*max_tokens=*/0)));
  builder.Add("test_solution",
              SolutionRecipe(name + "_recipe",
                             ManifestFileReference("testconfig.pb")));
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "test"},
              "test_solution");

  auto manifest_directory =
      std::make_unique<ManifestComponentDirectory>(builder.Build());
  proto::SolutionConfig solution_config;
  *solution_config.mutable_feature() = SimpleTestFeatureConfig();
  manifest_directory->Add("testconfig.pb", solution_config);
  fake_.component_state().UpdateManifest(std::move(manifest_directory));
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  auto session = session_future.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_tokens, kOnDeviceModelMaxTokens);
}

class TestDebugObserver : public mojom::ModelBrokerDebugObserver {
 public:
  TestDebugObserver() = default;
  ~TestDebugObserver() override = default;

  mojo::PendingRemote<mojom::ModelBrokerDebugObserver> Bind() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void OnBrokerStateChanged() override {
    call_count_++;
    run_loop_.Quit();
  }

  void WaitForNotification() { run_loop_.Run(); }

  int call_count() const { return call_count_; }

 private:
  mojo::Receiver<mojom::ModelBrokerDebugObserver> receiver_{this};
  int call_count_ = 0;
  base::RunLoop run_loop_;
};

TEST_F(ManifestBrokerStateTest, ModelBrokerDebugObserverNotified) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.Startup();

  TestDebugObserver observer;
  fake_.state().AddObserver(observer.Bind());

  // Force initialization to start performance classification and load manifest.
  base::test::TestFuture<OnDeviceModelEligibilityReason> eligibility_future;
  fake_.state().GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature::kTest, {}, eligibility_future.GetCallback());
  ASSERT_TRUE(eligibility_future.Wait());

  observer.WaitForNotification();
  EXPECT_GE(observer.call_count(), 1);
}

TEST_F(ManifestBrokerStateTest, UninstallModels) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");

  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  EXPECT_TRUE(session_future.Take());

  fake_.state().UninstallModels();

  EXPECT_TRUE(fake_.component_state().WaitForUninstall("model_A_key"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.client().GetSubscriber("test").unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));

  // Requesting assets again should re-install and restore availability.
  fake_.client().RequestAssetsFor("test");
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult>
      session_future2;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future2.GetCallback());
  EXPECT_TRUE(session_future2.Take());
}

TEST_F(ManifestBrokerStateTest, RequestAssetsForBestEffortPriority) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  fake_.Startup();

  fake_.client().RequestAssetsFor(mojom::OnDeviceFeature::kTest,
                                  mojom::AssetRequestPriority::kBestEffort);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_.component_state().IsRegistered("model_A_key"); }));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      fake_.component_state().WasOnDemandUpdateRequested("model_A_key"));

  // A subsequent default (kUserBlocking) request triggers an on-demand fetch.
  fake_.client().RequestAssetsFor(mojom::OnDeviceFeature::kTest);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return fake_.component_state().WasOnDemandUpdateRequested("model_A_key");
  }));
}

TEST_F(ManifestBrokerStateTest, SetUseCaseRequested) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.Startup();
  fake_.state().SetUseCaseRequested("test", true);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  EXPECT_TRUE(session_future.Take());

  fake_.state().SetUseCaseRequested("test", false);

  EXPECT_TRUE(fake_.component_state().WaitForUninstall("model_A_key"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.client().GetSubscriber("test").unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));

  // Requesting the use case again should re-install and restore availability.
  fake_.state().SetUseCaseRequested("test", true);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult>
      session_future2;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future2.GetCallback());
  EXPECT_TRUE(session_future2.Take());
}

TEST_F(ManifestBrokerStateTest, SetUseCaseRequestedFalseBeforeManifestLoaded) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());

  // Call SetUseCaseRequested(false) immediately on startup before the manifest
  // has finished loading and creating ManifestAssetManager.
  fake_.state().SetUseCaseRequested("test", false);

  // Trigger initialization and verify the model is evicted once the asset
  // manager initializes.
  fake_.client().GetSubscriber("test");
  EXPECT_TRUE(fake_.component_state().WaitForUninstall("model_A_key"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.client().GetSubscriber("test").unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));
}

TEST_F(ManifestBrokerStateTest, UninstallCapabilityBeforeManifestLoaded) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("gemma4_component")
      .AddUnsafeSolution("test", "gemma4_component")
      .Finish();
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());

  // Call UninstallCapability immediately on startup before the manifest has
  // finished loading and creating ManifestAssetManager.
  fake_.state().UninstallCapability(OnDeviceBaseModel::kGemma4);

  EXPECT_TRUE(
      fake_.component_state().WaitForUninstall("gemma4_component_key"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.client().GetSubscriber("test").unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));
}

TEST_F(ManifestBrokerStateTest,
       UninstallCapabilityWithAdaptationsAndSharedPostprocessorModel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kOnDeviceModelEviction, kOnDeviceWebSpeechPolisherModel}, {});
  fake_.local_state().SetBoolean(model_execution::prefs::localstate::
                                     kOnDeviceAiAutoRemoveUnusedModelsEnabled,
                                 false);

  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("nano_v3_gpu_component")
      .AddBaseModel("summarizer_small_expert_model_component")
      .AddBaseModel("speech_recognition_small_expert_model_component")
      .AddBaseModel("nano_v3_cpu_component")
      .AddBaseModel("polisher")
      .AddAdaptation("adapt_A", "nano_v3_gpu_component")
      .AddPostprocessedModel("post_asr",
                             "speech_recognition_small_expert_model_component",
                             "polisher")
      .AddUnsafeSolution("test", "adapt_A")
      .AddUnsafeSolution("summarizer_api",
                         "summarizer_small_expert_model_component")
      .AddUnsafeSolution("speech_recognition_small_expert_model", "post_asr")
      .AddUnsafeSolution("prompt_api", "nano_v3_cpu_component")
      .Finish();
  fake_.Startup();

  fake_.client().RequestAssetsFor("test");
  fake_.client().RequestAssetsFor("summarizer_api");
  fake_.client().RequestAssetsFor("speech_recognition_small_expert_model");

  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"nano_v3_gpu_component_key", base::Version("1.0.0.0")}));
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"adapt_A_key", base::Version("12345")}));
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"summarizer_small_expert_model_component_key",
       base::Version("1.0.0.0")}));
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"speech_recognition_small_expert_model_component_key",
       base::Version("1.0.0.0")}));
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"polisher_key", base::Version("1.0.0.0")}));

  {
    base::test::TestFuture<ModelBrokerClient::CreateSessionResult> test_future;
    fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                                 SessionConfigParams{},
                                 test_future.GetCallback());
    EXPECT_TRUE(test_future.Take());

    base::test::TestFuture<ModelBrokerClient::CreateSessionResult>
        summarize_future;
    fake_.client().CreateSession("summarizer_api", SessionConfigParams{},
                                 summarize_future.GetCallback());
    EXPECT_TRUE(summarize_future.Take());

    base::test::TestFuture<ModelBrokerClient::CreateSessionResult> asr_future;
    fake_.client().CreateSession("speech_recognition_small_expert_model",
                                 SessionConfigParams{},
                                 asr_future.GetCallback());
    EXPECT_TRUE(asr_future.Take());
  }

  // Advance past the 45-day retention window so that "test"
  // (nano_v3_gpu_component), "summarizer_api"
  // (summarizer_small_expert_model_component), and
  // "speech_recognition_small_expert_model"
  // (speech_recognition_small_expert_model_component) become kEvictable. With
  // Auto-Removal disabled, uninstalling kV3NanoGpu should still retain the
  // other expired models.
  task_environment_.FastForwardBy(base::Days(46));

  OnDeviceModelControl* model_control = fake_.state().GetModelControl();
  ASSERT_NE(model_control, nullptr);

  // Uninstalling kV3NanoGpu should uninstall nano_v3_gpu_component and its
  // adaptation adapt_A, while keeping summarizer_small_expert_model_component,
  // speech_recognition_small_expert_model_component, and the polisher model.
  model_control->UninstallCapability(OnDeviceBaseModel::kV3NanoGpu);

  EXPECT_TRUE(
      fake_.component_state().WaitForUninstall("nano_v3_gpu_component_key"));
  EXPECT_TRUE(fake_.component_state().WaitForUninstall("adapt_A_key"));
  EXPECT_FALSE(fake_.component_state().WasUninstallRequested(
      "summarizer_small_expert_model_component_key"));
  EXPECT_FALSE(fake_.component_state().WasUninstallRequested(
      "speech_recognition_small_expert_model_component_key"));
  EXPECT_FALSE(fake_.component_state().WasUninstallRequested("polisher_key"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.client().GetSubscriber("test").unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));
  EXPECT_EQ(
      fake_.client().GetSubscriber("summarizer_api").unavailable_reason(),
      std::nullopt);
  EXPECT_EQ(fake_.client()
                .GetSubscriber("speech_recognition_small_expert_model")
                .unavailable_reason(),
            std::nullopt);

  // Uninstalling kSpeechRecognitionSmallExpert should uninstall both
  // speech_recognition_small_expert_model_component and its polisher model,
  // while still retaining summarizer_small_expert_model_component.
  model_control->UninstallCapability(
      OnDeviceBaseModel::kSpeechRecognitionSmallExpert);

  EXPECT_TRUE(fake_.component_state().WaitForUninstall(
      "speech_recognition_small_expert_model_component_key"));
  EXPECT_TRUE(fake_.component_state().WaitForUninstall("polisher_key"));
  EXPECT_FALSE(fake_.component_state().WasUninstallRequested(
      "summarizer_small_expert_model_component_key"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.client()
               .GetSubscriber("speech_recognition_small_expert_model")
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));
}

TEST_F(ManifestBrokerStateTest,
       CreateSessionFailedOnInsufficientDiskSpaceForCaches) {
  // Use a base model without cache files so that has_caches is false,
  // which allows the kInsufficientDiskSpaceForCaches check to trigger.
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "model_A",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {},
              100),
          FakeBaseModelAsset::Content{.shader_cache_data = nullptr}, "1.0.0.0")
      .AddUnsafeSolution("test", "model_A")
      .AddUnsafeSolution("compose", "model_A")
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));

  // Drop free space below 10 GiB required for building caches after install.
  fake_.component_state().SetFreeDiskSpace(base::GiB(8));
  task_environment_.FastForwardBy(base::Seconds(11));
  // Request a different use case to trigger a fresh disk space evaluation.
  fake_.client().RequestAssetsFor("compose");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches;
  }));
}

TEST_F(ManifestBrokerStateTest,
       CreateSessionSucceedsWithLowDiskSpaceWhenCachesExist) {
  // ScenarioBuilder::AddBaseModel creates cache files by default,
  // so has_caches is true.
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .AddUnsafeSolution("compose", "model_A")
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));

  // Drop free space below 10 GiB required for building caches.
  fake_.component_state().SetFreeDiskSpace(base::GiB(8));
  task_environment_.FastForwardBy(base::Seconds(11));
  // Request a different use case to trigger a fresh disk space evaluation.
  fake_.client().RequestAssetsFor("compose");

  // Since caches already exist on disk, availability remains kSuccess and
  // session creation succeeds.
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  EXPECT_TRUE(session_future.Take());
  EXPECT_EQ(
      fake_.state().GetOnDeviceModelEligibility(mojom::OnDeviceFeature::kTest),
      OnDeviceModelEligibilityReason::kSuccess);
}

TEST_F(ManifestBrokerStateTest,
       InsufficientDiskSpaceBetween5And20GiBAndRecoveryViaStartSession) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetFreeDiskSpace(base::GiB(15));
  fake_.Startup();

  base::test::TestFuture<OnDeviceModelEligibilityReason> eligibility_future;
  fake_.state().GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature::kTest, {}, eligibility_future.GetCallback());
  EXPECT_EQ(eligibility_future.Get(),
            OnDeviceModelEligibilityReason::kInsufficientDiskSpace);

  // StartSession fails while disk space is < 20 GiB, but records usage.
  EXPECT_FALSE(
      fake_.state().StartSession(mojom::OnDeviceFeature::kTest, {}, nullptr));
  EXPECT_FALSE(fake_.component_state().IsRegistered(
      {"model_A_key", base::Version("1.0.0.0")}));

  // Once disk space recovers to >= 20 GiB after the freshness TTL, calling
  // StartSession again re-evaluates disk space even though priority was already
  // kUserBlocking, triggering registration and installation.
  fake_.component_state().SetFreeDiskSpace(base::GiB(25));
  task_environment_.FastForwardBy(base::Seconds(11));

  EXPECT_FALSE(
      fake_.state().StartSession(mojom::OnDeviceFeature::kTest, {}, nullptr));

  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return fake_.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));
  EXPECT_TRUE(
      fake_.state().StartSession(mojom::OnDeviceFeature::kTest, {}, nullptr));
}

TEST_F(ManifestBrokerStateTest, CheckAvailabilityRefreshesStaleDiskSpace) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetFreeDiskSpace(base::GiB(15));
  fake_.Startup();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> initial_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   initial_future.GetCallback());
  EXPECT_EQ(
      initial_future.Get(),
      mojom::ModelUnavailableInfo::New(
          mojom::ModelUnavailableReason::kTransientError,
          mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpace));

  fake_.component_state().SetFreeDiskSpace(base::GiB(25));
  task_environment_.FastForwardBy(base::Seconds(11));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> recovered_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   recovered_future.GetCallback());
  EXPECT_EQ(recovered_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
}

TEST_F(ManifestBrokerStateTest,
       BrokerDestructionWithPendingCheckAvailabilityDiskRefresh) {
  auto broker = std::make_unique<FakeManifestBroker>();
  ScenarioBuilder::MinimalTestScenario(broker->component_state());
  broker->component_state().SetFreeDiskSpace(base::GiB(15));
  broker->Startup();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> initial_future;
  broker->client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                     initial_future.GetCallback());
  EXPECT_EQ(
      initial_future.Get(),
      mojom::ModelUnavailableInfo::New(
          mojom::ModelUnavailableReason::kTransientError,
          mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpace));

  task_environment_.FastForwardBy(base::Seconds(11));
  broker->component_state().SetDeferDiskSpaceCallbacks(true);

  ModelBrokerClient client(broker->state().BindAndPassRemoteBroker(),
                           /*logger=*/nullptr);
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> pending_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           pending_future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return broker->component_state().pending_disk_space_checks() == 1;
  }));
  EXPECT_FALSE(pending_future.IsReady());

  broker.reset();
  EXPECT_EQ(pending_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
}

TEST_F(ManifestBrokerStateTest, EnsureInitializationBypassesBestEffortFence) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();

  fake_.component_state().ClearDiskSpacePriorityChanges();
  base::ScopedBestEffortExecutionFence best_effort_fence;
  fake_.Startup();

  // An availability request must promote initialization disk checks and
  // manifest loading so initialization can finish while BEST_EFFORT work is
  // fenced.
  EXPECT_EQ(
      fake_.state().GetOnDeviceModelEligibility(mojom::OnDeviceFeature::kTest),
      OnDeviceModelEligibilityReason::kUnknown);

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> can_create_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   can_create_future.GetCallback());
  EXPECT_FALSE(can_create_future.Get());
  EXPECT_EQ(
      fake_.state().GetOnDeviceModelEligibility(mojom::OnDeviceFeature::kTest),
      OnDeviceModelEligibilityReason::kSuccess);

  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true, false}));
  fake_.component_state().ClearDiskSpacePriorityChanges();
  EXPECT_TRUE(fake_.CreateSession());
  EXPECT_TRUE(fake_.component_state().disk_space_priority_changes().empty());
}

TEST_F(ManifestBrokerStateTest, PromotesDiskChecksForReplacementManifest) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.Startup();
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> initial_config;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest,
                           initial_config.GetCallback());
  ASSERT_TRUE(initial_config.Wait());

  task_environment_.FastForwardBy(base::Seconds(11));
  fake_.component_state().ClearDiskSpacePriorityChanges();
  fake_.component_state().SetDeferDiskSpaceCallbacks(true);
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.component_state().pending_disk_space_checks() == 1;
  }));
  EXPECT_TRUE(fake_.component_state().disk_space_priority_changes().empty());

  // The one-shot broker initialization is complete, but this request must
  // still promote disk checks needed by the replacement manifest.
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest, config.GetCallback());
  ASSERT_TRUE(config.Wait());
  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true}));

  fake_.component_state().RunPendingDiskSpaceCallbacks();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.component_state().disk_space_priority_changes().size() == 2;
  }));
  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true, false}));
}

TEST_F(ManifestBrokerStateTest, LaterAssetRequestPromotesDiskEvaluation) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  fake_.Startup();
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest, config.GetCallback());
  ASSERT_TRUE(config.Wait());

  task_environment_.FastForwardBy(base::Seconds(11));
  fake_.component_state().ClearDiskSpacePriorityChanges();
  fake_.component_state().SetDeferDiskSpaceCallbacks(true);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{}, session.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.component_state().pending_disk_space_checks() == 1;
  }));
  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true}));

  fake_.component_state().RunPendingDiskSpaceCallbacks();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.component_state().WasOnDemandUpdateRequested("model_A_key");
  }));
  // The disk evaluation is no longer foreground work, even though the model
  // download and the session request are still pending.
  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true, false}));
  EXPECT_FALSE(session.IsReady());
  fake_.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kHealthy);
  EXPECT_TRUE(session.Take());
}

TEST_F(ManifestBrokerStateTest, ReadyAssetsDoNotNeedForegroundDiskEvaluation) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest, config.GetCallback());
  ASSERT_TRUE(config.Wait());

  task_environment_.FastForwardBy(base::Seconds(11));
  fake_.component_state().ClearDiskSpacePriorityChanges();
  fake_.component_state().SetDeferDiskSpaceCallbacks(true);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{}, session.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.component_state().pending_disk_space_checks() == 1;
  }));
  // An unrelated disk refresh must neither delay a ready model nor become
  // foreground work just because its use case was requested.
  EXPECT_TRUE(session.Take());
  EXPECT_EQ(fake_.component_state().pending_disk_space_checks(), 1u);
  EXPECT_TRUE(fake_.component_state().disk_space_priority_changes().empty());
  fake_.component_state().RunPendingDiskSpaceCallbacks();
}

TEST_F(ManifestBrokerStateTest,
       ForegroundRequestPromotesPendingCheckWithoutEarlyDemotion) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  fake_.Startup();
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> initial_config;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest,
                           initial_config.GetCallback());
  ASSERT_TRUE(initial_config.Wait());

  task_environment_.FastForwardBy(base::Seconds(11));
  fake_.component_state().ClearDiskSpacePriorityChanges();
  fake_.component_state().SetDeferDiskSpaceCallbacks(true);
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.component_state().pending_disk_space_checks() == 1;
  }));
  EXPECT_TRUE(fake_.component_state().disk_space_priority_changes().empty());

  fake_.client().RequestAssetsFor("test");
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest, config.GetCallback());
  ASSERT_TRUE(config.Wait());
  EXPECT_EQ(fake_.component_state().pending_disk_space_checks(), 1u);
  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true}));

  fake_.component_state().RunPendingDiskSpaceCallbacks();
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));
  // Finishing the disk evaluation must not demote checks while the requested
  // manifest initialization is still waiting for registration callbacks.
  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true}));
  fake_.component_state().RunPendingRegistrations();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.component_state().disk_space_priority_changes().size() == 2;
  }));
  EXPECT_EQ(fake_.component_state().disk_space_priority_changes(),
            (std::vector<bool>{true, false}));
}

TEST_F(ManifestBrokerStateTest,
       CanCreateSessionAfterManifestLoadedWaitsForInitComplete) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  fake_.Startup();

  // Wait until the manifest has loaded and `ManifestAssetManager` has started
  // registering `model_A_key`, while `ManifestSolutionFactory` initialization
  // is still waiting on that registration.
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> can_create_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   can_create_future.GetCallback());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(can_create_future.IsReady());

  fake_.component_state().RunPendingRegistrations();
  EXPECT_FALSE(can_create_future.Get());
}

TEST_F(ManifestBrokerStateTest, ManifestUpdatedBeforeInitCompletes) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  fake_.Startup();

  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> can_create_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   can_create_future.GetCallback());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(can_create_future.IsReady());

  // Replace the manifest with an uninstall manifest before the first
  // `ManifestSolutionFactory` finishes initializing.
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  ASSERT_TRUE(can_create_future.Get());
  EXPECT_EQ(can_create_future.Get()->reason,
            mojom::ModelUnavailableReason::kNotSupported);

  // Letting pending registrations complete and re-enabling the user setting
  // triggers another manifest update after init is already complete; subsequent
  // `BrokerInit::Complete()` calls are no-ops and `CheckAvailability()`
  // reflects the reloaded manifest (`kPendingAssets` since the opt-out
  // uninstalled the model).
  fake_.component_state().SetDeferRegistrationCallbacks(false);
  fake_.component_state().RunPendingRegistrations();
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  task_environment_.RunUntilIdle();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> reenabled_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   reenabled_future.GetCallback());
  EXPECT_EQ(reenabled_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingAssets, std::nullopt));
}

TEST_F(ManifestBrokerStateTest,
       EnabledAfterDisallowedStartupWaitsForInitAndManifestLoad) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .SetFeatureConfig("test", proto::Any())
      .Finish();
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  fake_.Startup();

  // Startup with `kOnDeviceAiUserSettingsEnabled` disabled does not complete
  // `BrokerInit` before `PerformanceClassifier` finishes.
  task_environment_.RunUntilIdle();

  // Enable on-device AI and immediately request the feature config and session
  // availability before `PerformanceClassifier` or manifest loading has run.
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);

  ModelBrokerClient& client = fake_.client();
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  client.GetConfig(mojom::OnDeviceFeature::kTest, config_future.GetCallback());

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> can_create_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest,
                           {on_device_model::CapabilityFlags::kImageInput},
                           can_create_future.GetCallback());

  EXPECT_TRUE(config_future.Get().has_value());
  EXPECT_EQ(can_create_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
}

TEST_F(ManifestBrokerStateTest,
       CapabilitiesAvailableWhenEnabledAfterDisallowedInit) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  fake_.Startup();

  // Allow `PerformanceClassifier` to complete while on-device AI is disabled,
  // which initializes the broker with the uninstall manifest and the device's
  // capabilities.
  fake_.state().performance_classifier().EnsurePerformanceClassAvailable(
      base::DoNothing());
  task_environment_.RunUntilIdle();

  // Enable on-device AI and allow the manifest to load.
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  task_environment_.RunUntilIdle();

  ModelBrokerClient& client = fake_.client();
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> can_create_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest,
                           {on_device_model::CapabilityFlags::kImageInput},
                           can_create_future.GetCallback());
  EXPECT_EQ(can_create_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
}

TEST_F(ManifestBrokerStateTest, GetModelsBeforeManifestLoaded) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("gemma4_component")
      .AddUnsafeSolution("test", "gemma4_component")
      .Finish();
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());

  // Call GetModels immediately on startup before the manifest has finished
  // loading and creating ManifestAssetManager.
  OnDeviceModelControl* model_control = fake_.state().GetModelControl();
  ASSERT_NE(model_control, nullptr);

  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  model_control->GetModels(
      OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
      future.GetCallback());

  std::vector<OnDeviceModelControl::ModelInfo> models = future.Take();
  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
  EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
  EXPECT_GT(models[0].size_bytes, 0u);
}

TEST_F(ManifestBrokerStateTest,
       ModelsChangedCallbackNotifiesOnceAfterPreInitSubscriptionAdded) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("gemma4_component")
      .AddUnsafeSolution("test", "gemma4_component")
      .Finish();
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();

  fake_.component_state().SetDeferRegistrationCallbacks(true);
  fake_.Startup();

  OnDeviceModelControl* model_control = fake_.state().GetModelControl();
  ASSERT_NE(model_control, nullptr);
  int count = 0;
  base::CallbackListSubscription subscription =
      model_control->AddModelsChangedCallback(
          OnDeviceModelControl::ModelSet::kAll,
          base::BindLambdaForTesting([&]() { ++count; }));

  // Trigger initialization and pause while registration is still pending.
  fake_.client().GetSubscriber("test");
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"gemma4_component_key", base::Version("1.0.0.0")}));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(count, 0);

  // Completing registration finishes manifest initialization and flushes once.
  fake_.component_state().SetDeferRegistrationCallbacks(false);
  fake_.component_state().RunPendingRegistrations();
  ASSERT_TRUE(base::test::RunUntil([&]() { return count == 1; }));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(count, 1);
}

TEST_F(ManifestBrokerStateTest, GetModelsInstallAndUninstall) {
  proto::SolutionConfig compose_config;
  *compose_config.mutable_feature() = SimpleComposeConfig();

  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("nano_v3_gpu_component")
      .AddBaseModel("gemma4_component")
      .AddAdaptation("adapt_A", "nano_v3_gpu_component")
      .AddUnsafeSolution("test", "adapt_A")
      .AddUnsafeSolution("compose", "gemma4_component",
                         std::move(compose_config))
      .Finish();
  fake_.Startup();

  fake_.client().RequestAssetsFor("test");
  fake_.client().RequestAssetsFor("compose");

  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"nano_v3_gpu_component_key", base::Version("1.0.0.0")}));
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"adapt_A_key", base::Version("12345")}));
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"gemma4_component_key", base::Version("1.0.0.0")}));

  OnDeviceModelControl* model_control = fake_.state().GetModelControl();
  ASSERT_NE(model_control, nullptr);

  {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    model_control->GetModels(OnDeviceModelControl::ModelSet::kAll,
                             future.GetCallback());
    std::vector<OnDeviceModelControl::ModelInfo> models = future.Take();
    ASSERT_EQ(models.size(), 2u);

    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kV3NanoGpu);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[0].size_bytes, 0u);

    EXPECT_EQ(models[1].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[1].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[1].size_bytes, 0u);
  }

  // Uninstalling nano_v3_gpu_component should immediately transition it to
  // `kDownloadable` under `kAll` and omit it under `kInstalledOrInProgress`.
  model_control->UninstallCapability(OnDeviceBaseModel::kV3NanoGpu);

  {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    model_control->GetModels(OnDeviceModelControl::ModelSet::kAll,
                             future.GetCallback());
    std::vector<OnDeviceModelControl::ModelInfo> models = future.Take();
    ASSERT_EQ(models.size(), 2u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kV3NanoGpu);
    EXPECT_EQ(models[0].status,
              OnDeviceModelControl::ModelStatus::kDownloadable);
    EXPECT_EQ(models[0].size_bytes, 0u);

    EXPECT_EQ(models[1].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[1].status, OnDeviceModelControl::ModelStatus::kReady);
  }
  {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    model_control->GetModels(
        OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
        future.GetCallback());
    std::vector<OnDeviceModelControl::ModelInfo> models = future.Take();
    ASSERT_EQ(models.size(), 1u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kGemma4);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
  }

  // Wait for the delayed uninstall to finish, then re-install via
  // InstallCapability.
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(
      fake_.component_state().WaitForUninstall("nano_v3_gpu_component_key"));
  task_environment_.RunUntilIdle();

  model_control->InstallCapability(OnDeviceBaseModel::kV3NanoGpu);
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"nano_v3_gpu_component_key", base::Version("1.0.0.0")}));
  task_environment_.RunUntilIdle();

  {
    base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
    model_control->GetModels(
        OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
        future.GetCallback());
    std::vector<OnDeviceModelControl::ModelInfo> models = future.Take();
    ASSERT_EQ(models.size(), 2u);
    EXPECT_EQ(models[0].base_model, OnDeviceBaseModel::kV3NanoGpu);
    EXPECT_EQ(models[0].status, OnDeviceModelControl::ModelStatus::kReady);
    EXPECT_GT(models[0].size_bytes, 0u);
  }
}

TEST_F(ManifestBrokerStateTest, GetModelStatusReturnsNulloptBeforeInit) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("gemma4_component")
      .AddUnsafeSolution("test", "gemma4_component")
      .Finish();
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  // ManifestAssetManager exists and is registering while BrokerInit is pending.
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"gemma4_component_key", base::Version("1.0.0.0")}));

  OnDeviceModelControl* model_control = fake_.state().GetModelControl();
  ASSERT_NE(model_control, nullptr);
  EXPECT_EQ(model_control->GetModelStatus(OnDeviceModelControl::ModelSet::kAll,
                                          OnDeviceBaseModel::kGemma4),
            std::nullopt);
  EXPECT_EQ(model_control->GetModelStatus(
                OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
                OnDeviceBaseModel::kGemma4),
            std::nullopt);

  fake_.component_state().RunPendingRegistrations();
  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  model_control->GetModels(OnDeviceModelControl::ModelSet::kAll,
                           future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(model_control->GetModelStatus(OnDeviceModelControl::ModelSet::kAll,
                                          OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelStatus::kReady);
  EXPECT_EQ(model_control->GetModelStatus(
                OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
                OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelStatus::kReady);
  EXPECT_EQ(model_control->GetModelStatus(OnDeviceModelControl::ModelSet::kAll,
                                          OnDeviceBaseModel::kV3NanoGpu),
            std::nullopt);
}

TEST_F(ManifestBrokerStateTest,
       GetModelStatusTransitionsImmediatelyOnUninstallWithStaleDiskSpace) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("gemma4_component")
      .AddUnsafeSolution("test", "gemma4_component")
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"gemma4_component_key", base::Version("1.0.0.0")}));

  OnDeviceModelControl* model_control = fake_.state().GetModelControl();
  ASSERT_NE(model_control, nullptr);
  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  model_control->GetModels(OnDeviceModelControl::ModelSet::kAll,
                           future.GetCallback());
  ASSERT_TRUE(future.Wait());
  ASSERT_EQ(model_control->GetModelStatus(OnDeviceModelControl::ModelSet::kAll,
                                          OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelStatus::kReady);
  ASSERT_EQ(model_control->GetModelStatus(
                OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
                OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelStatus::kReady);

  // Expire the 10-second DiskSpaceStatus freshness TTL so UpdateRegistrations()
  // defers SetUninstalling() behind an async disk-space check.
  task_environment_.FastForwardBy(base::Seconds(15));

  model_control->UninstallCapability(OnDeviceBaseModel::kGemma4);
  EXPECT_EQ(model_control->GetModelStatus(OnDeviceModelControl::ModelSet::kAll,
                                          OnDeviceBaseModel::kGemma4),
            OnDeviceModelControl::ModelStatus::kDownloadable);
  EXPECT_EQ(model_control->GetModelStatus(
                OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
                OnDeviceBaseModel::kGemma4),
            std::nullopt);
}

TEST_F(ManifestBrokerStateTest,
       InitLatencyRecordedForUninstallManifestAndSingleEmissionOnReload) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());

  // Even with cached performance class and disabled user settings,
  // initialization waits for the initial disk-space evaluation before
  // selecting the uninstall manifest.
  UpdatePerformanceClassPref(&fake_.local_state(),
                             OnDeviceModelPerformanceClass::kHigh);
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  fake_.component_state().SetDeferDiskSpaceCallbacks(true);

  base::HistogramTester histogram_tester;
  fake_.Startup();

  EXPECT_EQ(fake_.component_state().pending_disk_space_checks(), 1u);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "UninstallManifest",
      0);

  fake_.component_state().SetDeferDiskSpaceCallbacks(false);
  fake_.component_state().RunPendingDiskSpaceCallbacks();
  EXPECT_EQ(fake_.component_state().free_disk_space_call_count(), 1);

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "UninstallManifest",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "ActiveManifest",
      0);

  // Re-enable user settings with `"test"` requested to reload an active
  // manifest. Wait for `"model_A_key"` registration so the replacement factory
  // is active (`kPendingAssets` rather than the uninstall manifest's terminal
  // `kNotSupported`), then `CreateSession()` waits for download and solution
  // config loading (after which the reloaded factory's
  // `OnSolutionFactoryInit()` has run).
  fake_.state().SetUseCaseRequested("test", true);
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled, true);
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));
  ASSERT_TRUE(fake_.CreateSession());

  // Reloads must not emit a second `ManifestBrokerInitLatency` sample.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "UninstallManifest",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "ActiveManifest",
      0);
}

TEST_F(ManifestBrokerStateTest,
       InitLatencySupportsUnclippedStartupDelayAndActiveManifest) {
  base::test::ScopedFeatureList startup_delay_feature;
  startup_delay_feature.InitAndEnableFeatureWithParameters(
      kLogOnDeviceMetricsOnStartup, {{"on_device_startup_metric_delay", "4m"}});
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());

  base::HistogramTester histogram_tester;
  fake_.Startup();
  fake_.state().performance_classifier().ScheduleEvaluation();

  task_environment_.FastForwardBy(base::Minutes(3));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "ActiveManifest",
      0);

  task_environment_.FastForwardBy(base::Minutes(1));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples(
                    "OptimizationGuide.OnDeviceModel."
                    "ManifestBrokerInitLatency.ActiveManifest")
                .empty();
  }));

  const std::vector<base::Bucket> samples = histogram_tester.GetAllSamples(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "ActiveManifest");
  ASSERT_EQ(samples.size(), 1u);
  EXPECT_EQ(samples[0].count, 1);
  // Verify the 4-minute startup delay lands above `UmaHistogramMediumTimes`'s
  // 3-minute ceiling without clipping into the 1-hour overflow bucket.
  EXPECT_GT(samples[0].min, base::Minutes(3).InMilliseconds());
  EXPECT_LT(samples[0].min, base::Hours(1).InMilliseconds());
  EXPECT_GE(histogram_tester.GetTotalSum(
                "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
                "ActiveManifest"),
            base::Minutes(4).InMilliseconds());
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "UninstallManifest",
      0);
}

TEST_F(ManifestBrokerStateTest,
       ConsumerWaitLatencyRecordedOnceForPreInitRequest) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetInstalled(
      {"model_A_key", base::Version("1.0.0.0")});
  fake_.settings().set_estimated_performance_delay(base::Seconds(35));
  base::HistogramTester histogram_tester;
  fake_.Startup();
  fake_.state().SetUseCaseRequested("test", true);

  task_environment_.FastForwardBy(base::Seconds(5));
  // Administrative `OnDeviceModelControl` calls and synchronous
  // `OnDeviceCapability` methods must not start consumer wait telemetry.
  // `GetModels()` starts performance classification at t=5s, which finishes
  // 35s later at t=40s.
  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>>
      models_future;
  fake_.state().GetModelControl()->GetModels(
      OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
      models_future.GetCallback());
  EXPECT_EQ(
      fake_.state().GetOnDeviceModelEligibility(mojom::OnDeviceFeature::kTest),
      OnDeviceModelEligibilityReason::kUnknown);
  EXPECT_FALSE(fake_.state().StartSession(mojom::OnDeviceFeature::kTest,
                                          SessionConfigParams{}, nullptr));

  // First consumer `BrokerInit` request at t=25s; subsequent request at t=29s
  // must not overwrite the first wait timestamp.
  task_environment_.FastForwardBy(base::Seconds(20));
  base::test::TestFuture<OnDeviceModelEligibilityReason> async_future;
  fake_.state().GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature::kTest, {}, async_future.GetCallback());
  task_environment_.FastForwardBy(base::Seconds(4));
  fake_.client().GetSubscriber("test");

  // Complete initialization at t=40s.
  task_environment_.FastForwardBy(base::Seconds(11));
  ASSERT_TRUE(models_future.Wait());
  EXPECT_EQ(async_future.Get(), OnDeviceModelEligibilityReason::kSuccess);

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "ActiveManifest",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency", 1);
  const int64_t init_ms = histogram_tester.GetTotalSum(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "ActiveManifest");
  const int64_t wait_ms = histogram_tester.GetTotalSum(
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency");
  EXPECT_GE(init_ms, base::Seconds(40).InMilliseconds());
  EXPECT_GE(wait_ms, base::Seconds(15).InMilliseconds());
  // First consumer request arrived at t=25s (neither control/synchronous calls
  // at t=5s nor the repeat consumer call at t=29s shifted its start time).
  EXPECT_NEAR(init_ms - wait_ms, base::Seconds(25).InMilliseconds(), 1);

  // Post-init consumer calls do not emit again.
  task_environment_.FastForwardBy(base::Seconds(5));
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest,
                           config_future.GetCallback());
  ASSERT_TRUE(config_future.Wait());
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency", 1);
}

TEST_F(ManifestBrokerStateTest,
       ConsumerWaitLatencyRecordedZeroForPostInitRequest) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetInstalled(
      {"model_A_key", base::Version("1.0.0.0")});
  base::HistogramTester histogram_tester;
  fake_.Startup();
  fake_.state().SetUseCaseRequested("test", true);

  task_environment_.FastForwardBy(base::Seconds(12));
  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>>
      models_future;
  fake_.state().GetModelControl()->GetModels(
      OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
      models_future.GetCallback());
  ASSERT_TRUE(models_future.Wait());

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
      "ActiveManifest",
      1);
  EXPECT_GE(histogram_tester.GetTotalSum(
                "OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency."
                "ActiveManifest"),
            base::Seconds(12).InMilliseconds());
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency", 0);

  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_EQ(
      fake_.state().GetOnDeviceModelEligibility(mojom::OnDeviceFeature::kTest),
      OnDeviceModelEligibilityReason::kSuccess);
  ASSERT_TRUE(fake_.state().StartSession(mojom::OnDeviceFeature::kTest,
                                         SessionConfigParams{}, nullptr));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency", 0);

  // First post-init consumer request via `mojom::ModelBroker` records `0 ms`;
  // subsequent requests do not emit a second sample.
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult>
      client_session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               client_session_future.GetCallback());
  ASSERT_TRUE(client_session_future.Take());
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency", 1);
  EXPECT_EQ(histogram_tester.GetTotalSum("OptimizationGuide.OnDeviceModel."
                                         "ModelBrokerConsumerWaitLatency"),
            0);

  base::test::TestFuture<OnDeviceModelEligibilityReason> async_future;
  fake_.state().GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature::kTest, {}, async_future.GetCallback());
  EXPECT_EQ(async_future.Get(), OnDeviceModelEligibilityReason::kSuccess);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency", 1);
}

// Queued availability and config requests resolve when the initial manifest
// check yields no manifest, and recover once a valid manifest later arrives.
TEST_F(ManifestBrokerStateTest,
       AvailabilityResolvesWhenManifestMissingAndRecovers) {
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> availability_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   availability_future.GetCallback());
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest,
                           config_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.state().performance_classifier().IsPerformanceClassAvailable();
  }));
  EXPECT_FALSE(availability_future.IsReady());
  EXPECT_FALSE(config_future.IsReady());

  // Pass `nullptr` to report the initial manifest check yielded no manifest.
  fake_.component_state().UpdateManifest(nullptr);
  EXPECT_EQ(
      availability_future.Get(),
      mojom::ModelUnavailableInfo::New(
          mojom::ModelUnavailableReason::kNotSupported,
          mojom::ModelNotSupportedDetailedReason::kFeatureExecutionNotEnabled));
  EXPECT_EQ(config_future.Get(), std::nullopt);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome", 0);

  // Installing a valid manifest later brings features online.
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .SetFeatureConfig("test", proto::Any())
      .Finish();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return fake_.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed;
  }));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> recovered_availability;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   recovered_availability.GetCallback());
  EXPECT_EQ(recovered_availability.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>>
      recovered_config;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest,
                           recovered_config.GetCallback());
  EXPECT_TRUE(recovered_config.Get().has_value());
}

// Starting up without an installed manifest leaves previously downloaded models
// on disk until a policy or user setting explicitly disallows them.
TEST_F(ManifestBrokerStateTest,
       MissingManifestPreservesInstalledModelsUntilDisallowed) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();

  // Pass `nullptr` to clear the manifest so startup reports it missing.
  fake_.component_state().UpdateManifest(nullptr);
  fake_.Startup();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> availability_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   availability_future.GetCallback());
  EXPECT_EQ(
      availability_future.Get(),
      mojom::ModelUnavailableInfo::New(
          mojom::ModelUnavailableReason::kNotSupported,
          mojom::ModelNotSupportedDetailedReason::kFeatureExecutionNotEnabled));
  task_environment_.FastForwardBy(base::Seconds(11));
  EXPECT_FALSE(fake_.component_state().WasUninstallRequested("model_A_key"));

  // Disabling the user setting still uninstalls the preserved model.
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  EXPECT_TRUE(fake_.component_state().WaitForUninstall("model_A_key"));
}

namespace {

constexpr char kAvailabilityEligibilityPrefix[] =
    "OptimizationGuide.ModelExecution."
    "ModelBrokerAvailabilityEligibilityReason.";
constexpr char kAssetRequestEligibilityPrefix[] =
    "OptimizationGuide.ModelExecution."
    "ModelBrokerAssetRequestEligibilityReason.";
constexpr char kGetConfigResultPrefix[] =
    "OptimizationGuide.ModelExecution.ModelBrokerGetConfigResult.";

std::string AvailabilityEligibilityHistogram(std::string_view feature) {
  return base::StrCat({kAvailabilityEligibilityPrefix, feature});
}

std::string AssetRequestEligibilityHistogram(std::string_view feature) {
  return base::StrCat({kAssetRequestEligibilityPrefix, feature});
}

std::string GetConfigResultHistogram(std::string_view feature) {
  return base::StrCat({kGetConfigResultPrefix, feature});
}

void WaitForBrokerInit(FakeManifestBroker& fake) {
  base::test::TestFuture<std::vector<OnDeviceModelControl::ModelInfo>> future;
  fake.state().GetModelControl()->GetModels(
      OnDeviceModelControl::ModelSet::kInstalledOrInProgress,
      future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

}  // namespace

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityExcludesLegacySynchronousCalls) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  base::HistogramTester histogram_tester;
  fake_.Startup();
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));

  // Pre-init legacy synchronous calls must not record post-init telemetry.
  EXPECT_EQ(
      fake_.state().GetOnDeviceModelEligibility(mojom::OnDeviceFeature::kTest),
      OnDeviceModelEligibilityReason::kModelToBeInstalled);
  EXPECT_FALSE(fake_.state().StartSession(mojom::OnDeviceFeature::kTest,
                                          SessionConfigParams{}, nullptr));

  // Complete initialization and verify post-init synchronous calls are also
  // excluded.
  fake_.component_state().RunPendingRegistrations();
  WaitForBrokerInit(fake_);
  EXPECT_EQ(
      fake_.state().GetOnDeviceModelEligibility(mojom::OnDeviceFeature::kTest),
      OnDeviceModelEligibilityReason::kSuccess);
  EXPECT_TRUE(fake_.state().StartSession(mojom::OnDeviceFeature::kTest,
                                         SessionConfigParams{}, nullptr));
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAvailabilityEligibilityPrefix)
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAssetRequestEligibilityPrefix)
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kGetConfigResultPrefix).empty());
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityDefersPreInitRequestsUntilBrokerInitCompletes) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution(ToUseCaseName(mojom::OnDeviceFeature::kTest),
                         "model_A")
      .AddUnsafeSolution(ToUseCaseName(mojom::OnDeviceFeature::kCompose),
                         "model_A")
      .SetFeatureConfig(DeviceCategory::kGpuHighTier,
                        ToUseCaseName(mojom::OnDeviceFeature::kPromptApi),
                        AnyWrapProto(proto::PromptApiFeatureConfig()))
      .Finish();
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  base::HistogramTester histogram_tester;
  fake_.Startup();
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> test_avail_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   test_avail_future.GetCallback());
  base::test::TestFuture<OnDeviceModelEligibilityReason> compose_async_future;
  fake_.state().GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature::kCompose, {}, compose_async_future.GetCallback());
  fake_.client().RequestAssetsFor(mojom::OnDeviceFeature::kTest);
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());

  // No samples should be emitted before `BrokerInit` completes.
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAvailabilityEligibilityPrefix)
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAssetRequestEligibilityPrefix)
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kGetConfigResultPrefix).empty());

  fake_.component_state().RunPendingRegistrations();
  EXPECT_FALSE(test_avail_future.Get());
  EXPECT_EQ(compose_async_future.Get(),
            OnDeviceModelEligibilityReason::kSuccess);
  EXPECT_TRUE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(AvailabilityEligibilityHistogram("Test"),
                                      OnDeviceModelEligibilityReason::kSuccess,
                                      1);
  histogram_tester.ExpectUniqueSample(
      AvailabilityEligibilityHistogram("Compose"),
      OnDeviceModelEligibilityReason::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(AssetRequestEligibilityHistogram("Test"),
                                      OnDeviceModelEligibilityReason::kSuccess,
                                      1);
  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kAvailable, 1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityMapsUnrequestedAssetRequestToModelToBeInstalled) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> avail_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   avail_future.GetCallback());
  EXPECT_EQ(avail_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
  histogram_tester.ExpectUniqueSample(
      AvailabilityEligibilityHistogram("Test"),
      OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed, 1);

  fake_.client().RequestAssetsFor(mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples(AssetRequestEligibilityHistogram("Test"))
                .empty();
  }));
  histogram_tester.ExpectUniqueSample(
      AssetRequestEligibilityHistogram("Test"),
      OnDeviceModelEligibilityReason::kModelToBeInstalled, 1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityResolvesNonCanonicalRoutedUseCase) {
  proto::PromptApiFeatureConfig prompt_config;
  prompt_config.set_default_use_case("prompt_api_routed");
  proto::SolutionConfig prompt_solution_config;
  *prompt_solution_config.mutable_feature() = SimpleTestFeatureConfig();
  prompt_solution_config.mutable_feature()->set_feature(
      proto::MODEL_EXECUTION_FEATURE_PROMPT_API);

  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("prompt_api_routed", "model_A",
                         std::move(prompt_solution_config))
      .SetFeatureConfig(DeviceCategory::kGpuHighTier, "prompt_api",
                        AnyWrapProto(prompt_config))
      .Finish();
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  ASSERT_TRUE(config_future.Get().has_value());
  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kAvailable, 1);

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> avail_future;
  fake_.client().CheckAvailability("prompt_api_routed", {},
                                   avail_future.GetCallback());
  EXPECT_EQ(avail_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
  histogram_tester.ExpectUniqueSample(
      AvailabilityEligibilityHistogram("PromptApi"),
      OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed, 1);

  fake_.client().RequestAssetsFor("prompt_api_routed");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples(AssetRequestEligibilityHistogram("PromptApi"))
                .empty();
  }));
  histogram_tester.ExpectUniqueSample(
      AssetRequestEligibilityHistogram("PromptApi"),
      OnDeviceModelEligibilityReason::kModelToBeInstalled, 1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityRecordsDeviceCapabilityIneligibility) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();
  // Set VRAM below the audio-input threshold (6144 MiB) while keeping GPU high
  // tier capable so `{kAudioInput}` triggers device-capability ineligibility.
  UpdateVramPref(&fake_.local_state(), 5000);
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<OnDeviceModelEligibilityReason> future;
  fake_.state().GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature::kHistorySearch,
      {on_device_model::CapabilityFlags::kAudioInput}, future.GetCallback());
  EXPECT_EQ(future.Get(),
            OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable);
  histogram_tester.ExpectUniqueSample(
      AvailabilityEligibilityHistogram("HistorySearch"),
      OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable, 1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityRecordsModelCapabilityMismatchSeparatelyFromAssets) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> avail_future;
  fake_.client().CheckAvailability(
      mojom::OnDeviceFeature::kTest,
      {on_device_model::CapabilityFlags::kImageInput},
      avail_future.GetCallback());
  EXPECT_EQ(avail_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported,
                mojom::ModelNotSupportedDetailedReason::
                    kModelAdaptationNotAvailable));
  histogram_tester.ExpectUniqueSample(
      AvailabilityEligibilityHistogram("Test"),
      OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable, 1);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  ASSERT_TRUE(session_future.Take());
  histogram_tester.ExpectUniqueSample(AssetRequestEligibilityHistogram("Test"),
                                      OnDeviceModelEligibilityReason::kSuccess,
                                      1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityRecordsAtMostOncePerMetricAndFeature) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();
  base::HistogramTester histogram_tester;
  fake_.Startup();

  mojo::Remote<mojom::ModelBroker> raw_remote(
      fake_.state().BindAndPassRemoteBroker());
  for (int i = 0; i < 2; ++i) {
    base::test::TestFuture<OnDeviceModelEligibilityReason> avail_future;
    fake_.state().GetOnDeviceModelEligibilityAsync(
        mojom::OnDeviceFeature::kTest, {}, avail_future.GetCallback());
    EXPECT_EQ(avail_future.Get(), OnDeviceModelEligibilityReason::kSuccess);

    raw_remote->RequestAssetsFor(ToUseCaseName(mojom::OnDeviceFeature::kTest),
                                 mojom::AssetRequestPriority::kUserBlocking);
    raw_remote.FlushForTesting();

    base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>>
        config_future;
    fake_.client().GetConfig(mojom::OnDeviceFeature::kTest,
                             config_future.GetCallback());
    EXPECT_FALSE(config_future.Get().has_value());
  }

  histogram_tester.ExpectUniqueSample(AvailabilityEligibilityHistogram("Test"),
                                      OnDeviceModelEligibilityReason::kSuccess,
                                      1);
  histogram_tester.ExpectUniqueSample(AssetRequestEligibilityHistogram("Test"),
                                      OnDeviceModelEligibilityReason::kSuccess,
                                      1);
  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("Test"),
      ModelBrokerImpl::GetConfigResult::kMissingInManifest, 1);
}

TEST_F(ManifestBrokerStateTest, GetConfigResultRecordsMissingInValidManifest) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution(ToUseCaseName(mojom::OnDeviceFeature::kTest),
                         "model_A")
      .SetFeatureConfig(DeviceCategory::kGpuHighTier,
                        ToUseCaseName(mojom::OnDeviceFeature::kPromptApi),
                        AnyWrapProto(proto::PromptApiFeatureConfig()))
      .Finish();
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> prompt_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           prompt_future.GetCallback());
  EXPECT_TRUE(prompt_future.Get().has_value());

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> test_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kTest,
                           test_future.GetCallback());
  EXPECT_FALSE(test_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kAvailable, 1);
  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("Test"),
      ModelBrokerImpl::GetConfigResult::kMissingInManifest, 1);
}

TEST_F(ManifestBrokerStateTest,
       GetConfigResultRecordsMissingInEmptyValidManifest) {
  // A valid manifest with no assets for the device category keeps
  // `uninstall_reason() == kObsolete` and must report `kMissingInManifest`.
  ScenarioBuilder(fake_.component_state()).Finish();
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  EXPECT_FALSE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kMissingInManifest, 1);
}

TEST_F(ManifestBrokerStateTest,
       GetConfigResultRecordsManifestUnavailableOnLoadFailure) {
  auto manifest_dir =
      std::make_unique<ManifestComponentDirectory>(proto::Manifest());
  ASSERT_TRUE(base::WriteFile(manifest_dir->path().Append(kManifestFileName),
                              "corrupt"));
  fake_.component_state().UpdateManifest(std::move(manifest_dir));
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  EXPECT_FALSE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kManifestUnavailable, 1);
}

TEST_F(ManifestBrokerStateTest,
       GetConfigResultRecordsManifestUnavailableWhenMissing) {
  fake_.component_state().UpdateManifest(nullptr);
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  EXPECT_FALSE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kManifestUnavailable, 1);
}

TEST_F(ManifestBrokerStateTest, GetConfigResultRecordsDeviceNotCapable) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      on_device_model::features::kOnDeviceModelCpuBackend);
  fake_.settings().performance_class =
      on_device_model::mojom::PerformanceClass::kVeryLow;
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  EXPECT_FALSE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kDeviceNotCapable, 1);
}

TEST_F(ManifestBrokerStateTest, GetConfigResultRecordsInsufficientDisk) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetFreeDiskSpace(base::ByteSize(1));
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  EXPECT_FALSE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kInsufficientDisk, 1);
}

TEST_F(ManifestBrokerStateTest, GetConfigResultRecordsDisallowedByPolicy) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.local_state().SetInteger(
      model_execution::prefs::localstate::
          kGenAILocalFoundationalModelEnterprisePolicySettings,
      std::to_underlying(
          model_execution::prefs::
              GenAILocalFoundationalModelEnterprisePolicySettings::
                  kDisallowed));
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  EXPECT_FALSE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kDisallowedByPolicy, 1);
}

TEST_F(ManifestBrokerStateTest, GetConfigResultRecordsDisallowedByUser) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.local_state().SetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      false);
  base::HistogramTester histogram_tester;
  fake_.Startup();

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kPromptApi,
                           config_future.GetCallback());
  EXPECT_FALSE(config_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      GetConfigResultHistogram("PromptApi"),
      ModelBrokerImpl::GetConfigResult::kDisallowedByUser, 1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilitySkipsTransientReplacementManifestReload) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.Startup();
  WaitForBrokerInit(fake_);

  // Replace the manifest with a new base model while deferring registration
  // callbacks so disk-space evaluation completes while
  // `manifest_initialization_complete_` remains false during registration.
  base::HistogramTester histogram_tester;
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_B")
      .AddUnsafeSolution("test", "model_B")
      .Finish();
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_B_key", base::Version("1.0.0.0")}));

  // Requests arriving mid-reload must not burn the one-shot slot with
  // transient reload states.
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr>
      mid_reload_avail_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   mid_reload_avail_future.GetCallback());
  ASSERT_TRUE(mid_reload_avail_future.Wait());
  base::test::TestFuture<OnDeviceModelEligibilityReason>
      mid_reload_async_future;
  fake_.state().GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature::kTest, {}, mid_reload_async_future.GetCallback());
  ASSERT_TRUE(mid_reload_async_future.Wait());
  histogram_tester.ExpectTotalCount(AvailabilityEligibilityHistogram("Test"),
                                    0);

  // Finish the replacement reload and wait for the new version to become ready.
  fake_.component_state().RunPendingRegistrations();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));

  // Once the reload completes, the next request records `kSuccess`.
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr>
      post_reload_avail_future;
  fake_.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                   post_reload_avail_future.GetCallback());
  EXPECT_FALSE(post_reload_avail_future.Get());
  histogram_tester.ExpectUniqueSample(AvailabilityEligibilityHistogram("Test"),
                                      OnDeviceModelEligibilityReason::kSuccess,
                                      1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityNoSampleWhenShutdownBeforeInit) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  ASSERT_TRUE(fake_.WarmupPrefsAndAssets());
  fake_.SimulateShutdown();
  fake_.component_state().SetDeferRegistrationCallbacks(true);
  base::HistogramTester histogram_tester;
  fake_.Startup();
  ASSERT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));

  mojo::Remote<mojom::ModelBroker> raw_remote(
      fake_.state().BindAndPassRemoteBroker());
  raw_remote->GetConfig(mojom::OnDeviceFeature::kTest, base::DoNothing());
  raw_remote->CheckAvailability("test", on_device_model::Capabilities(),
                                base::DoNothing());
  raw_remote->RequestAssetsFor("test",
                               mojom::AssetRequestPriority::kUserBlocking);
  raw_remote.FlushForTesting();
  fake_.state().GetOnDeviceModelEligibilityAsync(mojom::OnDeviceFeature::kTest,
                                                 {}, base::DoNothing());

  fake_.SimulateShutdown();
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAvailabilityEligibilityPrefix)
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAssetRequestEligibilityPrefix)
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kGetConfigResultPrefix).empty());
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityRejectsInvalidUseCaseWithoutEmitting) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  base::HistogramTester histogram_tester;
  fake_.Startup();

  {
    mojo::Remote<mojom::ModelBroker> raw_remote(
        fake_.state().BindAndPassRemoteBroker());
    mojo::test::BadMessageObserver bad_message_observer;
    raw_remote->CheckAvailability(
        "unknown_use_case", on_device_model::Capabilities(), base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(), "Unsupported use case");
  }
  {
    mojo::Remote<mojom::ModelBroker> raw_remote(
        fake_.state().BindAndPassRemoteBroker());
    mojo::test::BadMessageObserver bad_message_observer;
    raw_remote->RequestAssetsFor("unknown_use_case",
                                 mojom::AssetRequestPriority::kUserBlocking);
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(), "Unsupported use case");
  }

  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAvailabilityEligibilityPrefix)
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kAssetRequestEligibilityPrefix)
          .empty());
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityRequestAssetsForRefreshesStaleDiskSpaceOnRecovery) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetFreeDiskSpace(base::GiB(15));
  base::HistogramTester histogram_tester;
  fake_.Startup();
  WaitForBrokerInit(fake_);

  // Free disk space above the 20 GiB install threshold after the freshness TTL
  // expires; `RequestAssetsFor()` must record the refreshed
  // `kModelToBeInstalled` state rather than stale `kInsufficientDiskSpace`.
  fake_.component_state().SetFreeDiskSpace(base::GiB(25));
  task_environment_.FastForwardBy(base::Seconds(11));
  fake_.client().RequestAssetsFor(mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples(AssetRequestEligibilityHistogram("Test"))
                .empty();
  }));
  histogram_tester.ExpectUniqueSample(
      AssetRequestEligibilityHistogram("Test"),
      OnDeviceModelEligibilityReason::kModelToBeInstalled, 1);
}

TEST_F(ManifestBrokerStateTest,
       PostInitEligibilityRequestAssetsForRefreshesStaleDiskSpaceOnDrop) {
  ScenarioBuilder::MinimalTestScenario(fake_.component_state());
  fake_.component_state().SetFreeDiskSpace(base::GiB(25));
  base::HistogramTester histogram_tester;
  fake_.Startup();
  WaitForBrokerInit(fake_);

  // Drop free disk space below the install threshold after the freshness TTL
  // expires; `RequestAssetsFor()` must record the refreshed
  // `kInsufficientDiskSpace` rather than stale `kModelToBeInstalled`.
  fake_.component_state().SetFreeDiskSpace(base::GiB(15));
  task_environment_.FastForwardBy(base::Seconds(11));
  fake_.client().RequestAssetsFor(mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples(AssetRequestEligibilityHistogram("Test"))
                .empty();
  }));
  histogram_tester.ExpectUniqueSample(
      AssetRequestEligibilityHistogram("Test"),
      OnDeviceModelEligibilityReason::kInsufficientDiskSpace, 1);
}

}  // namespace optimization_guide
