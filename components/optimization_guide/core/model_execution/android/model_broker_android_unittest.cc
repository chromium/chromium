// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/android/model_broker_android.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/optimization_guide/core/model_execution/android/android_manifest.h"
#include "components/optimization_guide/core/model_execution/android/android_manifest_monitor.h"
#include "components/optimization_guide/core/model_execution/configs/summarize_solution_config.h"
#include "components/optimization_guide/core/model_execution/manifest_provider.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/on_device_model_download_progress_manager.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/model_execution/test/fake_android_manifest_asset.h"
#include "components/optimization_guide/core/model_execution/test/fake_model_broker_android.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/mock_download_progress_observer.h"
#include "components/optimization_guide/core/model_execution/test/request_builder.h"
#include "components/optimization_guide/core/model_execution/test/response_holder.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/android_solution_config.pb.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "components/optimization_guide/proto/model_quality_metadata.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "services/on_device_model/android/model_downloader_android.h"
#include "services/on_device_model/on_device_model_mojom_impl.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {

namespace {

using ModelStatus = on_device_model::ModelDownloaderAndroid::ModelStatus;

class FakeManifestProvider : public ManifestProvider {
 public:
  base::CallbackListSubscription ListenForManifestReady(
      ReadyCallback callback) override {
    return callbacks_.Add(std::move(callback));
  }
  void Notify(std::optional<base::FilePath> directory) {
    callbacks_.Notify(std::move(directory));
  }
  bool HasSubscribers() const { return !callbacks_.empty(); }

 private:
  base::RepeatingCallbackList<void(std::optional<base::FilePath>)> callbacks_;
};

proto::OnDeviceModelExecutionFeatureConfig UnsafeFeatureConfig(
    mojom::OnDeviceFeature feature) {
  proto::OnDeviceModelExecutionFeatureConfig cfg = SimpleTestFeatureConfig();
  cfg.set_feature(ToModelExecutionFeatureProto(feature));
  return cfg;
}

std::unique_ptr<FakeAndroidManifestAsset> MakeFeatureManifestAsset(
    mojom::OnDeviceFeature feature) {
  proto::AndroidSolutionConfig config;
  *config.mutable_solution_config()->mutable_feature() =
      UnsafeFeatureConfig(feature);
  auto asset = std::make_unique<FakeAndroidManifestAsset>();
  asset->AddAndroidSolutionConfig(ToUseCaseName(feature), std::move(config));
  return asset;
}

std::unique_ptr<FakeAndroidManifestAsset> MakeSummarizerManifestAsset(
    uint32_t max_tokens) {
  proto::AndroidSolutionConfig config;
  *config.mutable_solution_config()->mutable_feature() =
      UnsafeFeatureConfig(mojom::OnDeviceFeature::kSummarize);
  config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_max_execute_tokens(max_tokens);
  auto asset = std::make_unique<FakeAndroidManifestAsset>();
  asset->AddAndroidSolutionConfig(
      ToUseCaseName(mojom::OnDeviceFeature::kSummarize), std::move(config));
  return asset;
}

void SimulateModelDownload(FakeModelBrokerAndroid& broker,
                           mojom::OnDeviceFeature feature,
                           const on_device_model::AICoreModelSpec& spec) {
  // Resetting the request causes the next request to start a new download.
  broker.broker().SetUseCaseRequested(ToUseCaseName(feature), false);
  broker.broker().SetUseCaseRequested(ToUseCaseName(feature), true);
  broker.java_helper().TriggerDownloaderOnAvailable(spec.name, spec.version);
}

class ModelBrokerAndroidFeatureDisabledList {
 public:
  ModelBrokerAndroidFeatureDisabledList() {
    feature_list_.InitWithFeaturesAndParameters(
        {}, {
                {features::kOptimizationGuideModelExecution},
            });
  }
  ~ModelBrokerAndroidFeatureDisabledList() = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ModelBrokerAndroidTest : public testing::Test {
 public:
  ModelBrokerAndroidTest() {
    // Most tests explicitly drive a single feature download. Avoid creating
    // metadata downloaders for every installed AICore model unless a status
    // test opts into that behavior.
    fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
        ModelStatus::kApiNotAvailable);
  }
  ~ModelBrokerAndroidTest() override = default;

  void InstallTestFeatureConfig() {
    fake_broker_.UpdateManifest(
        MakeFeatureManifestAsset(mojom::OnDeviceFeature::kTest));
  }

  // Requests a session for `feature` and completes the pending model download.
  // Returns the session, or null after adding a test failure if any step fails.
  std::unique_ptr<OnDeviceSession> DownloadModelAndCreateSession(
      ModelBrokerClient& client,
      mojom::OnDeviceFeature feature) {
    base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
    client.CreateSession(feature, SessionConfigParams{}, future.GetCallback());
    if (!base::test::RunUntil([&]() {
          return client.GetSubscriber(feature).unavailable_reason() ==
                 mojom::ModelUnavailableReason::kPendingAssets;
        })) {
      ADD_FAILURE() << "Timed out waiting for kPendingAssets for " << feature;
      return nullptr;
    }
    fake_broker_.java_helper().TriggerDownloaderOnAvailable(spec_.name,
                                                            spec_.version);
    if (!future.Wait()) {
      ADD_FAILURE() << "Timed out waiting for the session for " << feature;
      return nullptr;
    }
    std::unique_ptr<OnDeviceSession> session = future.Take();
    if (!session) {
      ADD_FAILURE() << "Failed to create the session for " << feature;
    }
    return session;
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  on_device_model::AICoreModelSpec spec_{.name = "Test", .version = "0.0.1"};
  FakeModelBrokerAndroid fake_broker_{{
      .base_model_spec = spec_,
      .preinstall_base_model = false,
  }};
};

TEST_F(ModelBrokerAndroidTest, RequirePersistentModeForTest) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));

  fake_broker_.java_helper().VerifyDownloaderParams(
      proto::ModelExecutionFeature::MODEL_EXECUTION_FEATURE_TEST,
      /*require_persistent_mode=*/true);
}

// Verify that when requesting a session while assets are still pending, the
// client will wait for the assets before resolving the callback.
TEST_F(ModelBrokerAndroidTest, PendingClient) {
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  // Requesting test feature, but assets not available.
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));
  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(client.HasSubscriber(mojom::OnDeviceFeature::kTest));
}

class ExampleProtoModelBrokerAndroidTest : public ModelBrokerAndroidTest {
 public:
  void SetUp() override {
#if defined(OFFICIAL_BUILD)
    GTEST_SKIP() << "ExampleForTesting proto descriptors are omitted in "
                    "official builds.";
#else
    ModelBrokerAndroidTest::SetUp();
#endif
  }
};

// Verify that CreateSession and ExecuteModel works when the download succeeds.
TEST_F(ExampleProtoModelBrokerAndroidTest, ExecuteModel) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest context_request;
  context_request.set_string_value("some context ");
  session->AddContext(context_request);

  ResponseHolder response;
  proto::ExampleForTestingRequest request;
  request.set_string_value("some input");
  session->ExecuteModel(request, response.GetStreamingCallback());

  ASSERT_TRUE(response.GetFinalStatus());
  EXPECT_FALSE(response.error().has_value());
  // MockAiCoreFactory returns the input string as the response.
  EXPECT_EQ(*response.value(), "some context some input");

  auto* model_execution_info = response.model_execution_info();
  ASSERT_TRUE(model_execution_info);
  auto& on_device_model_service_version =
      model_execution_info->on_device_model_execution_info()
          .model_versions()
          .on_device_model_service_version();
  EXPECT_EQ(on_device_model_service_version.model_adaptation_version(), 0);
  EXPECT_EQ(on_device_model_service_version.on_device_base_model_metadata()
                .base_model_name(),
            spec_.name);
  EXPECT_EQ(on_device_model_service_version.on_device_base_model_metadata()
                .base_model_version(),
            spec_.version);
}

// Verify that ExecuteModel succeeds after the model is disconnected.
TEST_F(ExampleProtoModelBrokerAndroidTest, ExecuteModelAfterModelDisconnected) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(session);

  // Fast forward time to trigger idle timeout.
  task_environment_.FastForwardBy(on_device_model::kDefaultModelIdleTimeout +
                                  base::Seconds(1));
  task_environment_.RunUntilIdle();

  ResponseHolder response;
  proto::ExampleForTestingRequest request;
  request.set_string_value("some input");
  session->ExecuteModel(request, response.GetStreamingCallback());

  // The execution still succeeds even though the model is disconnected after
  // the session is created. This is because OnDeviceExecution will clone a
  // new session from OnDeviceContext, which creates a new session if the old
  // one was disconnected.
  ASSERT_TRUE(response.GetFinalStatus());
  EXPECT_EQ(*response.value(), "some input");
}

// Verify that when download fails, the client is notified.
TEST_F(ModelBrokerAndroidTest, DownloadFailure) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  // Requesting the feature we've provided assets for should fail.
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));
  fake_broker_.java_helper().TriggerDownloaderOnUnavailable(
      on_device_model::ModelDownloaderAndroid::DownloadFailureReason::
          kUnknownError);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kNotSupported;
  }));
  EXPECT_EQ(future.Get(), nullptr);
}

// Verify that model is disabled when the enterprise policy is set to disallow.
TEST_F(ModelBrokerAndroidTest, EnterprisePolicyDisallowsModel) {
  fake_broker_.local_state().SetInteger(
      model_execution::prefs::localstate::
          kGenAILocalFoundationalModelEnterprisePolicySettings,
      static_cast<int>(model_execution::prefs::
                           GenAILocalFoundationalModelEnterprisePolicySettings::
                               kDisallowed));
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> can_create_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           can_create_future.GetCallback());

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  EXPECT_EQ(can_create_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported,
                mojom::ModelNotSupportedDetailedReason::kFeatureNotEnabled));
  EXPECT_EQ(future.Get(), nullptr);
}

// Verify that CheckAvailability evaluates solution and AICore capabilities once
// a solution is ready.
TEST_F(ModelBrokerAndroidTest, CheckAvailabilityCapabilities) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  ASSERT_TRUE(
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kTest));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> image_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest,
                           {on_device_model::CapabilityFlags::kImageInput},
                           image_future.GetCallback());
  EXPECT_FALSE(image_future.Get());

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> audio_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest,
                           {on_device_model::CapabilityFlags::kAudioInput},
                           audio_future.GetCallback());
  EXPECT_EQ(audio_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported,
                mojom::ModelNotSupportedDetailedReason::
                    kModelAdaptationNotAvailable));
}

// Verify that model download is triggered for a feature that has recently
// been used.
TEST_F(ModelBrokerAndroidTest, DownloadSuccessForAlreadyUsedFeature) {
  InstallTestFeatureConfig();
  UsageTracker(&fake_broker_.local_state())
      .RaisePriority(ToUseCaseName(mojom::OnDeviceFeature::kTest),
                     UsageTracker::Priority::kBestEffort);
  task_environment_.FastForwardBy(kRecentUsePeriod.Get() - base::Hours(1));

  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(session);
}

// Verify that download progress updates are forwarded to observers, and that a
// late-joining observer receives an initial zero-progress event.
TEST_F(ModelBrokerAndroidTest, DownloadProgressObserver) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  // Add the first observer and request a session to trigger the download.
  MockDownloadProgressObserver observer1;
  client.AddModelDownloadProgressObserver(
      ToUseCaseName(mojom::OnDeviceFeature::kTest),
      observer1.BindNewPipeAndPassRemote());

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));

  // Trigger download progress — observer1 should receive the normalized update.
  fake_broker_.java_helper().TriggerDownloaderOnDownloadProgress(500, 1000);
  observer1.ExpectReceivedNormalizedUpdate(500, 1000);

  // Add a second observer after download progress has started — it should
  // receive the initial (0, max) event.
  MockDownloadProgressObserver observer2;
  client.AddModelDownloadProgressObserver(
      ToUseCaseName(mojom::OnDeviceFeature::kTest),
      observer2.BindNewPipeAndPassRemote());
  observer2.ExpectReceivedUpdate(0, kNormalizedDownloadProgressMax);
}

// Verify that an observer added after the model download has completed receives
// 0% and 100% progress updates, matching desktop behavior.
TEST_F(ModelBrokerAndroidTest, DownloadProgressObserverAfterDownloadComplete) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(session);

  MockDownloadProgressObserver observer;
  client.AddModelDownloadProgressObserver(
      ToUseCaseName(mojom::OnDeviceFeature::kTest),
      observer.BindNewPipeAndPassRemote());
  observer.ExpectReceivedUpdate(0, kNormalizedDownloadProgressMax);
  observer.ExpectReceivedUpdate(kNormalizedDownloadProgressMax,
                                kNormalizedDownloadProgressMax);
}

TEST_F(ModelBrokerAndroidTest, BuiltinConfigProvidesExpectedTokenLimits) {
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kSummarize);
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().min_context_tokens, 0u);
  EXPECT_EQ(session->GetTokenLimits().max_context_tokens,
            kAndroidMaxExecuteTokens);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens,
            kAndroidMaxExecuteTokens);
  EXPECT_EQ(session->GetTokenLimits().max_output_tokens,
            kAndroidMaxOutputTokens);
}

TEST_F(ModelBrokerAndroidTest, ComponentConfigAppliesBeforeFirstUse) {
  // Storing a config before first use should not start AICore status checks.
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      std::nullopt);
  fake_broker_.UpdateManifest(MakeSummarizerManifestAsset(1234));
  ASSERT_EQ(fake_broker_.java_helper().GetStatusCheckerCount(), 0);

  // The first session should use the stored component config when the solution
  // factory is initialized.
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kDownloadable);
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kSummarize)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));
  fake_broker_.java_helper().TriggerDownloaderOnAvailable(spec_.name,
                                                          spec_.version);
  auto session = future.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens, 1234u);
}

TEST_F(ExampleProtoModelBrokerAndroidTest,
       ComponentConfigReplacesBuiltinForNewSessions) {
  constexpr uint32_t kComponentMaxExecuteTokens = 1234;

  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  auto builtin_session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kSummarize);
  ASSERT_TRUE(builtin_session);
  EXPECT_EQ(builtin_session->GetTokenLimits().max_execute_tokens,
            kAndroidMaxExecuteTokens);
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  base::WeakPtr<ModelClient> old_client = subscriber.client()->GetWeakPtr();
  ASSERT_TRUE(old_client);

  fake_broker_.UpdateManifest(
      MakeSummarizerManifestAsset(kComponentMaxExecuteTokens));

  // Wait for the replacement to reach the subscriber through Mojo. Its token
  // limit distinguishes the component config from the previous built-in config.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !old_client && subscriber.client() &&
           subscriber.client()->token_limits().max_execute_tokens ==
               kComponentMaxExecuteTokens;
  }));

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, future.GetCallback());
  auto component_session = future.Take();
  // The new component session is ready and should reflect the component
  // manifest's token limits.
  ASSERT_TRUE(component_session);
  EXPECT_EQ(component_session->GetTokenLimits().max_execute_tokens,
            kComponentMaxExecuteTokens);

  // The old builtin session should not be able to execute successfully because
  // it is tied to the replaced built-in client.
  proto::ExampleForTestingRequest request;
  request.set_string_value("component input");
  ResponseHolder stale_response;
  builtin_session->ExecuteModel(request, stale_response.GetStreamingCallback());
  EXPECT_FALSE(stale_response.GetFinalStatus());
  EXPECT_EQ(stale_response.error(), OnDeviceError::kGenericFailure);

  // The new component session should execute successfully.
  ResponseHolder response;
  component_session->ExecuteModel(request, response.GetStreamingCallback());
  ASSERT_TRUE(response.GetFinalStatus());
  EXPECT_EQ(response.value(), "component input");
}

TEST_F(ModelBrokerAndroidTest, RecordsConfigCompatibilityHistogram) {
  constexpr char kHistogramPrefix[] =
      "OptimizationGuide.ModelExecution.AndroidConfigCompatibility.";
  constexpr char kSummarizeHistogram[] =
      "OptimizationGuide.ModelExecution.AndroidConfigCompatibility.Summarize";
  base::HistogramTester histograms;

  // Built-in config selection does not record a sample.
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kSummarize);
  ASSERT_TRUE(session);
  EXPECT_TRUE(histograms.GetTotalCountsForPrefix(kHistogramPrefix).empty());

  // Delivering a component manifest records compatibility for the use case.
  auto make_manifest = [](const std::string& model_name,
                          const std::string& model_version) {
    auto asset = std::make_unique<FakeAndroidManifestAsset>();
    proto::AndroidSolutionConfig config;
    *config.mutable_solution_config()->mutable_feature() =
        UnsafeFeatureConfig(mojom::OnDeviceFeature::kSummarize);
    config.mutable_model_requirements()->set_model_name(model_name);
    config.mutable_model_requirements()->set_model_version(model_version);
    asset->AddAndroidSolutionConfig(
        ToUseCaseName(mojom::OnDeviceFeature::kSummarize), std::move(config));
    return asset;
  };
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  ASSERT_TRUE(subscriber.client());
  auto previous_client = subscriber.client()->GetWeakPtr();
  fake_broker_.UpdateManifest(make_manifest(spec_.name, spec_.version));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !previous_client && subscriber.client(); }));
  histograms.ExpectBucketCount(
      kSummarizeHistogram, AndroidManifest::ConfigCompatibility::kCompatible,
      1);
  histograms.ExpectTotalCount(kSummarizeHistogram, 1);

  // A download failure clears the solution without recording a sample.
  previous_client = subscriber.client()->GetWeakPtr();
  const std::string use_case =
      ToUseCaseName(mojom::OnDeviceFeature::kSummarize);
  fake_broker_.broker().SetUseCaseRequested(use_case, false);
  fake_broker_.broker().SetUseCaseRequested(use_case, true);
  fake_broker_.java_helper().TriggerDownloaderOnUnavailable(
      on_device_model::ModelDownloaderAndroid::DownloadFailureReason::
          kUnknownError);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !previous_client && subscriber.unavailable_reason() ==
                                   mojom::ModelUnavailableReason::kNotSupported;
  }));
  histograms.ExpectTotalCount(kSummarizeHistogram, 1);

  // Re-delivering the same spec rebuilds the solution without recording again.
  SimulateModelDownload(fake_broker_, mojom::OnDeviceFeature::kSummarize,
                        spec_);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return subscriber.client() != nullptr; }));
  histograms.ExpectTotalCount(kSummarizeHistogram, 1);

  // A new valid manifest records again even with the same model spec because
  // the manifest ID has changed.
  previous_client = subscriber.client()->GetWeakPtr();
  fake_broker_.UpdateManifest(make_manifest(spec_.name, spec_.version));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !previous_client && subscriber.client(); }));
  histograms.ExpectBucketCount(
      kSummarizeHistogram, AndroidManifest::ConfigCompatibility::kCompatible,
      2);
  histograms.ExpectTotalCount(kSummarizeHistogram, 2);

  // Name mismatch should be recorded.
  previous_client = subscriber.client()->GetWeakPtr();
  SimulateModelDownload(fake_broker_, mojom::OnDeviceFeature::kSummarize,
                        {.name = "other", .version = spec_.version});
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !previous_client && subscriber.client(); }));
  histograms.ExpectBucketCount(
      kSummarizeHistogram,
      AndroidManifest::ConfigCompatibility::kModelNameMismatch, 1);
  histograms.ExpectTotalCount(kSummarizeHistogram, 3);

  // Version mismatch should be recorded.
  previous_client = subscriber.client()->GetWeakPtr();
  SimulateModelDownload(fake_broker_, mojom::OnDeviceFeature::kSummarize,
                        {.name = spec_.name, .version = "0.0.2"});
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !previous_client && subscriber.client(); }));
  histograms.ExpectBucketCount(
      kSummarizeHistogram,
      AndroidManifest::ConfigCompatibility::kModelVersionMismatch, 1);
  histograms.ExpectTotalCount(kSummarizeHistogram, 4);

  // Version unavailable should be recorded.
  previous_client = subscriber.client()->GetWeakPtr();
  SimulateModelDownload(fake_broker_, mojom::OnDeviceFeature::kSummarize,
                        {.name = spec_.name, .version = ""});
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !previous_client && subscriber.client(); }));
  histograms.ExpectBucketCount(
      kSummarizeHistogram,
      AndroidManifest::ConfigCompatibility::kModelVersionUnavailable, 1);
  histograms.ExpectTotalCount(kSummarizeHistogram, 5);
}

// When a new component snapshot omits the Summarizer override, new sessions
// should use the built-in config for the omitted feature.
TEST_F(ModelBrokerAndroidTest,
       OmittedComponentConfigFallsBackToBuiltinForNewSessions) {
  fake_broker_.UpdateManifest(MakeSummarizerManifestAsset(1234));
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  auto component_session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kSummarize);
  ASSERT_TRUE(component_session);
  ASSERT_EQ(component_session->GetTokenLimits().max_execute_tokens, 1234u);
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  auto old_client = subscriber.client()->GetWeakPtr();
  ASSERT_TRUE(old_client);

  // The next component snapshot still has configs, but no Summarizer override.
  auto asset = std::make_unique<FakeAndroidManifestAsset>();
  proto::AndroidSolutionConfig config;
  *config.mutable_solution_config()->mutable_feature() =
      UnsafeFeatureConfig(mojom::OnDeviceFeature::kTest);
  asset->AddAndroidSolutionConfig(ToUseCaseName(mojom::OnDeviceFeature::kTest),
                                  std::move(config));
  fake_broker_.UpdateManifest(std::move(asset));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !old_client && subscriber.client() &&
           subscriber.client()->token_limits().max_execute_tokens ==
               kAndroidMaxExecuteTokens;
  }));
  EXPECT_FALSE(old_client);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, future.GetCallback());
  auto builtin_session = future.Take();
  ASSERT_TRUE(builtin_session);
  EXPECT_EQ(builtin_session->GetTokenLimits().max_execute_tokens,
            kAndroidMaxExecuteTokens);
}

TEST_F(ExampleProtoModelBrokerAndroidTest, ModelSpecChangesRefreshSolution) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(session);
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(subscriber.client());
  auto original_client = subscriber.client()->GetWeakPtr();
  ASSERT_TRUE(original_client);

  // A new name invalidates the old solution even when the version is the same.
  SimulateModelDownload(fake_broker_, mojom::OnDeviceFeature::kTest,
                        {.name = "new-model", .version = spec_.version});
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !original_client && subscriber.client() &&
           subscriber.client()->GetWeakPtr();
  }));
  proto::ExampleForTestingRequest request;
  request.set_string_value("input");
  ResponseHolder stale_response;
  session->ExecuteModel(request, stale_response.GetStreamingCallback());
  EXPECT_FALSE(stale_response.GetFinalStatus());
  EXPECT_EQ(stale_response.error(), OnDeviceError::kGenericFailure);

  auto updated_client = subscriber.client()->GetWeakPtr();
  ASSERT_TRUE(updated_client);
  // A version change for the same name also refreshes the solution.
  SimulateModelDownload(fake_broker_, mojom::OnDeviceFeature::kTest,
                        {.name = "new-model", .version = "2"});
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !updated_client && subscriber.client() &&
           subscriber.client()->GetWeakPtr();
  }));

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> replacement;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       replacement.GetCallback());
  session = replacement.Take();
  ASSERT_TRUE(session);
  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());
  ASSERT_TRUE(response.GetFinalStatus());
  ASSERT_TRUE(response.model_execution_info());
  const auto& metadata = response.model_execution_info()
                             ->on_device_model_execution_info()
                             .model_versions()
                             .on_device_model_service_version()
                             .on_device_base_model_metadata();
  EXPECT_EQ(metadata.base_model_name(), "new-model");
  EXPECT_EQ(metadata.base_model_version(), "2");
}

TEST_F(ModelBrokerAndroidTest, UnchangedModelSpecPreservesSolution) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  auto session =
      DownloadModelAndCreateSession(client, mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(session);
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kTest);
  ASSERT_TRUE(subscriber.client());
  auto original_client = subscriber.client()->GetWeakPtr();
  ASSERT_TRUE(original_client);

  SimulateModelDownload(fake_broker_, mojom::OnDeviceFeature::kTest, spec_);
  // The fake reports the model synchronously. A new session through the
  // original client requires its solution to remain connected, otherwise the
  // new session would fail.
  ASSERT_TRUE(original_client);
  auto new_session =
      original_client->CreateSession(SessionConfigParams{}, nullptr);
  ASSERT_TRUE(new_session);
  base::test::TestFuture<std::optional<uint32_t>> token_count;
  new_session->GetSizeInTokens("input", token_count.GetCallback());
  EXPECT_EQ(token_count.Get(), 5u);
  EXPECT_TRUE(original_client);
}

TEST_F(ModelBrokerAndroidTest, ProvidesSummarizerFeatureRoutingConfig) {
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>>
      summarizer_future;
  client.GetConfig(mojom::OnDeviceFeature::kSummarize,
                   summarizer_future.GetCallback());
  auto summarizer_wrapper = summarizer_future.Take();
  ASSERT_TRUE(summarizer_wrapper);
  auto summarizer_any = summarizer_wrapper->As<proto::Any>();
  ASSERT_TRUE(summarizer_any);
  proto::SummarizerFeatureConfig summarizer_config;
  ASSERT_TRUE(summarizer_config.ParseFromString(summarizer_any->value()));
  EXPECT_EQ(summarizer_config.default_use_case(),
            ToUseCaseName(mojom::OnDeviceFeature::kSummarize));
}

// Test fixture for verifying model status check behavior with specific
// statuses set per test.
class ModelBrokerAndroidStatusCheckTest : public ModelBrokerAndroidTest {
 public:
  ModelBrokerAndroidStatusCheckTest() = default;
  ~ModelBrokerAndroidStatusCheckTest() override = default;
};

// Verify that when model status is unavailable, the subscriber gets
// kNotSupported and the session future resolves to nullptr.
TEST_F(ModelBrokerAndroidStatusCheckTest, ModelStatusUnavailable) {
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kUnavailable);
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kNotSupported;
  }));
  EXPECT_EQ(future.Get(), nullptr);
}

// Verify that when model status is downloading, the subscriber gets
// kPendingAssets.
TEST_F(ModelBrokerAndroidStatusCheckTest, ModelStatusDownloading) {
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kDownloading);
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));
  EXPECT_FALSE(future.IsReady());
}

// Verify that when model status is downloadable, the subscriber gets
// kPendingUsage.
TEST_F(ModelBrokerAndroidStatusCheckTest, ModelStatusDownloadable) {
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kDownloadable);
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingUsage;
  }));
  EXPECT_FALSE(future.IsReady());
}

// Verify that CheckAvailability returns kPendingUsage for a downloadable model
// without creating a persistent subscriber.
TEST_F(ModelBrokerAndroidStatusCheckTest,
       CheckAvailabilityDownloadableDoesNotCreateSubscriber) {
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kDownloadable);
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  EXPECT_FALSE(client.HasSubscriber(mojom::OnDeviceFeature::kTest));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           future.GetCallback());
  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
  EXPECT_FALSE(client.HasSubscriber(mojom::OnDeviceFeature::kTest));
}

// Verify that destroying ModelBrokerAndroid while CheckAvailability is queued
// in BrokerInit closes Mojo receivers before dropping pending callbacks.
TEST(ModelBrokerAndroidTeardownTest,
     BrokerDestructionWithQueuedCheckAvailability) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::optional<FakeModelBrokerAndroid> fake_broker;
  fake_broker.emplace(FakeModelBrokerAndroid::Options{
      .preinstall_base_model = false,
  });
  fake_broker->java_helper().settings().SetDefaultStatusCheckResult(
      std::nullopt);
  fake_broker->UpdateManifest(
      MakeFeatureManifestAsset(mojom::OnDeviceFeature::kTest));

  ModelBrokerClient client(fake_broker->BindAndPassRemote(), nullptr);
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_broker->java_helper().GetStatusCheckerCount() == 2;
  }));
  EXPECT_FALSE(future.IsReady());

  fake_broker.reset();
  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
}

// Verify that when model status is kApiNotAvailable (e.g., Chrome-branded
// builds without MLKit), the flow continues as if the check passed. The
// subscriber should reach kPendingAssets since the base model may still need
// to be downloaded.
TEST_F(ModelBrokerAndroidStatusCheckTest, ModelStatusApiNotAvailable) {
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kApiNotAvailable);
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));
  EXPECT_FALSE(future.IsReady());
}

// Verify that the init callback is not fired until all AICore features' status
// checks complete (BarrierClosure).
TEST_F(ModelBrokerAndroidStatusCheckTest, BarrierWaitsForAllStatusChecks) {
  // Clear auto-respond so status checks wait for explicit triggering.
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      std::nullopt);
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());

  // CheckModelStatus creates one status checker per unique AICore
  // feature. With kAICorePrompt and kAICoreTest enabled in the test feature
  // list, the unique AICore features are: PROMPT (covers kPromptApi,
  // kSummarize) and TEST.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_broker_.java_helper().GetStatusCheckerCount() == 2;
  }));

  // Complete status checks for all AICore features. The barrier fires,
  // solutions are updated, and the subscriber for kTest feature is added.
  fake_broker_.java_helper().TriggerAllDownloadersOnStatusCheckResult(
      ModelStatus::kAvailable);

  // All status checkers should have been destroyed after completion.
  EXPECT_EQ(fake_broker_.java_helper().GetStatusCheckerCount(), 0);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));
  EXPECT_FALSE(future.IsReady());
}

TEST_F(ModelBrokerAndroidStatusCheckTest,
       RecordsConsumerWaitLatencyForStatusCheck) {
  constexpr char kHistogram[] =
      "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency";
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      std::nullopt);
  InstallTestFeatureConfig();
  base::HistogramTester histogram_tester;
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  // Idle time before the first consumer request must not be counted.
  task_environment_.FastForwardBy(base::Seconds(10));
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_broker_.java_helper().GetStatusCheckerCount() == 2;
  }));

  task_environment_.FastForwardBy(base::Seconds(7));
  fake_broker_.java_helper().TriggerAllDownloadersOnStatusCheckResult(
      ModelStatus::kAvailable);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));

  histogram_tester.ExpectUniqueTimeSample(kHistogram, base::Seconds(7), 1);

  // Subsequent consumer requests do not emit another sample.
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> config_future;
  client.GetConfig(mojom::OnDeviceFeature::kTest, config_future.GetCallback());
  ASSERT_TRUE(config_future.Wait());
  histogram_tester.ExpectTotalCount(kHistogram, 1);
}

TEST_F(ModelBrokerAndroidStatusCheckTest,
       AvailableStatusFetchesModelSpecWithoutPriorUsage) {
  fake_broker_.java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kAvailable);
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);
  // Subscribing does not raise usage priority, so only the kAvailable status
  // path can start the metadata request that retrieves the model spec.
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);

  fake_broker_.java_helper().TriggerDownloaderOnAvailable(spec_.name,
                                                          spec_.version);

  // The returned AICoreModelSpec makes the summarize solution available.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !subscriber.unavailable_reason().has_value(); }));
}

class ModelBrokerAndroidFeatureDisabledTest : public ModelBrokerAndroidTest {
 public:
  ModelBrokerAndroidFeatureDisabledTest() = default;
  ~ModelBrokerAndroidFeatureDisabledTest() override = default;

 private:
  ModelBrokerAndroidFeatureDisabledList feature_list_;
};

TEST_F(ModelBrokerAndroidFeatureDisabledTest, FeatureDisabled) {
  InstallTestFeatureConfig();
  ModelBrokerClient client(fake_broker_.BindAndPassRemote(), nullptr);

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return client.GetSubscriber(mojom::OnDeviceFeature::kTest)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kNotSupported;
  }));
  EXPECT_EQ(future.Get(), nullptr);
}

class ModelBrokerAndroidManifestTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(directory_.CreateUniqueTempDir());
    auto provider = std::make_unique<FakeManifestProvider>();
    provider_ = provider.get();
    broker_ = std::make_unique<FakeModelBrokerAndroid>(
        FakeModelBrokerAndroid::Options{}, std::move(provider));
    broker_->java_helper().settings().SetDefaultStatusCheckResult(
        on_device_model::ModelDownloaderAndroid::ModelStatus::kApiNotAvailable);
  }

  void TearDown() override {
    provider_ = nullptr;
    broker_.reset();
  }

  // Creates a valid Summarizer config with the given token limit.
  proto::AndroidSolutionConfig MakeConfig(uint32_t limit) {
    proto::AndroidSolutionConfig config;
    *config.mutable_solution_config() = BuildAndroidSummarizeSolutionConfig();
    config.mutable_solution_config()
        ->mutable_feature()
        ->mutable_input_config()
        ->set_max_execute_tokens(limit);
    return config;
  }

  // Writes a component config and notifies the broker of its directory.
  void DeliverManifest(uint32_t limit) {
    proto::AndroidSolutionConfig config = MakeConfig(limit);
    ASSERT_TRUE(base::WriteFile(
        directory_.GetPath().Append(kAndroidSummarizerConfigFileName),
        config.SerializeAsString()));
    provider_->Notify(directory_.GetPath());
  }

  // Waits for all pending background manifest loads and their main-sequence
  // replies to finish.
  bool WaitForManifestLoads() {
    // Runs all queued ThreadPool tasks (including `load_task_runner_` loads)
    // to completion so their replies are posted to the main sequence.
    base::ThreadPoolInstance::Get()->FlushForTesting();
    // Barriers behind those already-posted main-sequence replies.
    base::test::TestFuture<void> done;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, done.GetCallback());
    return done.Wait();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir directory_;
  raw_ptr<FakeManifestProvider> provider_ = nullptr;
  std::unique_ptr<FakeModelBrokerAndroid> broker_;
};

TEST_F(ModelBrokerAndroidManifestTest, DisabledExecutionDoesNotSubscribe) {
  // Override the fake broker's default enabled feature before constructing the
  // real broker.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kOptimizationGuideModelExecution);

  broker_->broker();

  EXPECT_FALSE(provider_->HasSubscribers());
  EXPECT_EQ(broker_->java_helper().GetStatusCheckerCount(), 0);
}

TEST_F(ModelBrokerAndroidManifestTest, DisabledComponentLoadingUsesBuiltin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAndroidModelConfigComponentLoading);

  broker_->broker();
  // Component loading is disabled, so the broker should have no subscription.
  EXPECT_FALSE(provider_->HasSubscribers());

  // Disabling component loading still allows on-device execution to proceed
  // with the built-in configuration.
  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, future.GetCallback());
  auto session = future.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens,
            kAndroidMaxExecuteTokens);
}

TEST_F(ModelBrokerAndroidManifestTest, ConfigLoadsBeforeFirstUse) {
  broker_->broker();
  EXPECT_TRUE(provider_->HasSubscribers());
  DeliverManifest(1234);
  ASSERT_TRUE(WaitForManifestLoads());
  EXPECT_EQ(broker_->java_helper().GetStatusCheckerCount(), 0);
  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, future.GetCallback());
  auto session = future.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens, 1234u);
}

TEST_F(ModelBrokerAndroidManifestTest, LoadedConfigReplacesActiveSolution) {
  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> initial;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, initial.GetCallback());
  auto session = initial.Take();
  ASSERT_TRUE(session);
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  auto original = subscriber.client()->GetWeakPtr();
  DeliverManifest(1234);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !original && subscriber.client() &&
           subscriber.client()->token_limits().max_execute_tokens == 1234u;
  }));
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> replacement;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, replacement.GetCallback());
  auto new_session = replacement.Take();
  ASSERT_TRUE(new_session);
  EXPECT_EQ(new_session->GetTokenLimits().max_execute_tokens, 1234u);
}

TEST_F(ModelBrokerAndroidManifestTest, InvalidFilesPreserveAcceptedConfig) {
  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> initial;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, initial.GetCallback());
  ASSERT_TRUE(initial.Take());
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  DeliverManifest(1234);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return subscriber.client() &&
           subscriber.client()->token_limits().max_execute_tokens == 1234u;
  }));
  auto accepted_client = subscriber.client()->GetWeakPtr();
  ASSERT_TRUE(accepted_client);

  const base::FilePath path =
      directory_.GetPath().Append(kAndroidSummarizerConfigFileName);
  ASSERT_TRUE(base::WriteFile(path, "invalid protobuf"));
  provider_->Notify(directory_.GetPath());
  ASSERT_TRUE(WaitForManifestLoads());
  EXPECT_TRUE(accepted_client);

  auto config = MakeConfig(2345);
  config.mutable_solution_config()->mutable_feature()->set_feature(
      proto::MODEL_EXECUTION_FEATURE_TEST);
  ASSERT_TRUE(base::WriteFile(path, config.SerializeAsString()));
  provider_->Notify(directory_.GetPath());
  ASSERT_TRUE(WaitForManifestLoads());
  EXPECT_TRUE(accepted_client);
}

TEST_F(ModelBrokerAndroidManifestTest,
       FailedManifestLoadPreservesCurrentSolution) {
  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> initial;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, initial.GetCallback());
  auto session = initial.Take();
  ASSERT_TRUE(session);
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  auto original_client = subscriber.client()->GetWeakPtr();

  ASSERT_TRUE(base::WriteFile(
      directory_.GetPath().Append(kAndroidSummarizerConfigFileName),
      "invalid protobuf"));
  provider_->Notify(directory_.GetPath());
  ASSERT_TRUE(WaitForManifestLoads());

  // Verify the existing session still works.
  base::test::TestFuture<std::optional<uint32_t>> token_count;
  session->GetSizeInTokens("input", token_count.GetCallback());
  ASSERT_EQ(token_count.Get(), 5u);
  ASSERT_TRUE(original_client);
  ASSERT_TRUE(subscriber.client());
  EXPECT_EQ(subscriber.client()->GetWeakPtr().get(), original_client.get());
  EXPECT_EQ(subscriber.client()->token_limits().max_execute_tokens,
            kAndroidMaxExecuteTokens);
}

TEST_F(ModelBrokerAndroidManifestTest, LoadsConfigsInNotificationOrder) {
  base::ScopedTempDir first_directory;
  base::ScopedTempDir second_directory;
  ASSERT_TRUE(first_directory.CreateUniqueTempDir());
  ASSERT_TRUE(second_directory.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(
      first_directory.GetPath().Append(kAndroidSummarizerConfigFileName),
      MakeConfig(1234).SerializeAsString()));
  ASSERT_TRUE(base::WriteFile(
      second_directory.GetPath().Append(kAndroidSummarizerConfigFileName),
      MakeConfig(2345).SerializeAsString()));

  broker_->broker();
  provider_->Notify(first_directory.GetPath());
  provider_->Notify(second_directory.GetPath());
  ASSERT_TRUE(WaitForManifestLoads());

  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, future.GetCallback());
  auto session = future.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens, 2345u);
}

TEST_F(ModelBrokerAndroidManifestTest, ModelSpecCheckedAfterFactoryAssignment) {
  // Mark the feature as recently used before the solution factory is created.
  broker_->broker().SetUseCaseRequested(
      ToUseCaseName(mojom::OnDeviceFeature::kSummarize), true);

  // The fake reports the installed model synchronously. The callback triggers
  // a model-spec check through `solution_factory_` during initialization.
  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, future.GetCallback());
  // The session succeeds because the factory is constructed and assigned before
  // the callback.
  auto session = future.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens,
            kAndroidMaxExecuteTokens);
}

TEST_F(ModelBrokerAndroidManifestTest, ModelChangeSelectsCompatibleConfig) {
  provider_ = nullptr;
  broker_.reset();
  auto provider = std::make_unique<FakeManifestProvider>();
  provider_ = provider.get();
  broker_ = std::make_unique<FakeModelBrokerAndroid>(
      FakeModelBrokerAndroid::Options{.preinstall_base_model = false},
      std::move(provider));
  broker_->java_helper().settings().SetDefaultStatusCheckResult(
      ModelStatus::kApiNotAvailable);
  broker_->broker();

  // Deliver a component config that requires model version 2.
  auto config = MakeConfig(1234);
  config.mutable_model_requirements()->set_model_name("model");
  config.mutable_model_requirements()->set_model_version("2");
  ASSERT_TRUE(base::WriteFile(
      directory_.GetPath().Append(kAndroidSummarizerConfigFileName),
      config.SerializeAsString()));
  provider_->Notify(directory_.GetPath());
  ASSERT_TRUE(WaitForManifestLoads());

  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> initial;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, initial.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return client.GetSubscriber(mojom::OnDeviceFeature::kSummarize)
               .unavailable_reason() ==
           mojom::ModelUnavailableReason::kPendingAssets;
  }));

  // Version 1 is incompatible, so the first session uses the built-in config.
  broker_->java_helper().TriggerDownloaderOnAvailable("model", "1");
  auto session = initial.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens,
            kAndroidMaxExecuteTokens);

  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  auto original = subscriber.client()->GetWeakPtr();

  // Version 2 matches the component config and replaces the old solution.
  SimulateModelDownload(*broker_, mojom::OnDeviceFeature::kSummarize,
                        {.name = "model", .version = "2"});
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !original && subscriber.client() &&
           subscriber.client()->token_limits().max_execute_tokens == 1234u;
  }));
}

TEST_F(ModelBrokerAndroidManifestTest, CompatibleConfigUpdateReplacesSolution) {
  const FakeModelBrokerAndroid::Options options;
  auto config = MakeConfig(1234);
  config.mutable_model_requirements()->set_model_name(
      options.base_model_spec.name);
  config.mutable_model_requirements()->set_model_version(
      options.base_model_spec.version);
  const auto path =
      directory_.GetPath().Append(kAndroidSummarizerConfigFileName);

  // Load a config compatible with the fake's preinstalled model.
  broker_->broker();
  ASSERT_TRUE(base::WriteFile(path, config.SerializeAsString()));
  provider_->Notify(directory_.GetPath());
  ASSERT_TRUE(WaitForManifestLoads());

  ModelBrokerClient client(broker_->BindAndPassRemote(), nullptr);
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> initial;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, initial.GetCallback());
  auto session = initial.Take();
  ASSERT_TRUE(session);
  EXPECT_EQ(session->GetTokenLimits().max_execute_tokens, 1234u);
  auto& subscriber = client.GetSubscriber(mojom::OnDeviceFeature::kSummarize);
  ASSERT_TRUE(subscriber.client());
  auto original = subscriber.client()->GetWeakPtr();
  ASSERT_TRUE(original);

  // Deliver a new config with the same model requirements and a new limit.
  config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_max_execute_tokens(2345);
  ASSERT_TRUE(base::WriteFile(path, config.SerializeAsString()));
  provider_->Notify(directory_.GetPath());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !original && subscriber.client() &&
           subscriber.client()->token_limits().max_execute_tokens == 2345u;
  }));

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> updated;
  client.CreateSession(mojom::OnDeviceFeature::kSummarize,
                       SessionConfigParams{}, updated.GetCallback());
  auto updated_session = updated.Take();
  ASSERT_TRUE(updated_session);
  EXPECT_EQ(updated_session->GetTokenLimits().max_execute_tokens, 2345u);
}

TEST_F(ModelBrokerAndroidManifestTest, RecordsManifestLoadResults) {
  constexpr char kHistogram[] =
      "OptimizationGuide.ModelExecution.AndroidManifestLoadResult";
  base::HistogramTester histograms;
  base::ScopedTempDir missing_file;
  base::ScopedTempDir invalid_proto;
  base::ScopedTempDir missing_feature;
  base::ScopedTempDir wrong_feature;
  ASSERT_TRUE(missing_file.CreateUniqueTempDir());
  ASSERT_TRUE(invalid_proto.CreateUniqueTempDir());
  ASSERT_TRUE(missing_feature.CreateUniqueTempDir());
  ASSERT_TRUE(wrong_feature.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(
      invalid_proto.GetPath().Append(kAndroidSummarizerConfigFileName),
      "invalid protobuf"));
  ASSERT_TRUE(base::WriteFile(
      missing_feature.GetPath().Append(kAndroidSummarizerConfigFileName), ""));
  auto config = MakeConfig(2345);
  config.mutable_solution_config()->mutable_feature()->set_feature(
      proto::MODEL_EXECUTION_FEATURE_TEST);
  ASSERT_TRUE(base::WriteFile(
      wrong_feature.GetPath().Append(kAndroidSummarizerConfigFileName),
      config.SerializeAsString()));

  broker_->broker();
  // A valid config records a successful load.
  DeliverManifest(1234);
  // A missing file records a read failure.
  provider_->Notify(missing_file.GetPath());
  // An invalid proto records a parse failure.
  provider_->Notify(invalid_proto.GetPath());
  // A missing feature records a missing feature failure.
  provider_->Notify(missing_feature.GetPath());
  // A wrong feature records a feature mismatch failure.
  provider_->Notify(wrong_feature.GetPath());
  ASSERT_TRUE(WaitForManifestLoads());
  histograms.ExpectBucketCount(
      kHistogram, static_cast<int>(AndroidManifest::LoadResult::kSuccess), 1);
  histograms.ExpectBucketCount(
      kHistogram, static_cast<int>(AndroidManifest::LoadResult::kReadFailed),
      1);
  histograms.ExpectBucketCount(
      kHistogram, static_cast<int>(AndroidManifest::LoadResult::kParseFailed),
      1);
  histograms.ExpectBucketCount(
      kHistogram,
      static_cast<int>(AndroidManifest::LoadResult::kMissingFeature), 1);
  histograms.ExpectBucketCount(
      kHistogram,
      static_cast<int>(AndroidManifest::LoadResult::kFeatureMismatch), 1);
  histograms.ExpectTotalCount(kHistogram, 5);
}

}  // namespace

}  // namespace optimization_guide
