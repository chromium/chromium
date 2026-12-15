// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/model_broker_client.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/byte_size.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/fake_manifest_broker.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/test/fake_model_assets.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/response_holder.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/proto/features/example_for_testing.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/model_quality_metadata.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

mojom::ModelSolutionConfigPtr MakeTestSolutionConfig() {
  auto config = mojom::ModelSolutionConfig::New();
  config->feature_config = mojo_base::ProtoWrapper(SimpleTestFeatureConfig());
  config->model_versions =
      mojo_base::ProtoWrapper(proto::OnDeviceModelVersions{});
  return config;
}

}  // namespace

// Verify that a ModelBrokerClient that is not connected fails callbacks.
TEST(ModelBrokerClientTest, DisconnectedClient) {
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;

  mojo::PendingReceiver<mojom::ModelBroker> receiver;
  ModelBrokerClient client(receiver.InitWithNewPipeAndPassRemote(),
                           logger.GetWeakPtr());
  receiver.reset();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());

  // A broker that is never connected should fail all CreateSession requests,
  // not leave the callbacks uncalled.
  ASSERT_FALSE(future.Get());
}

TEST(ModelBrokerClientTest, DisconnectedClientCanCreateSession) {
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;

  mojo::PendingReceiver<mojom::ModelBroker> receiver;
  ModelBrokerClient client(receiver.InitWithNewPipeAndPassRemote(),
                           logger.GetWeakPtr());

  base::test::TestFuture<std::optional<mojom::ModelUnavailableReason>,
                         std::optional<mojom::ModelNotSupportedDetailedReason>>
      future;
  client.GetSubscriber(mojom::OnDeviceFeature::kTest)
      .CanCreateSession({}, future.GetCallback());
  receiver.reset();

  EXPECT_EQ(future.Get<0>(), mojom::ModelUnavailableReason::kNotSupported);
}

TEST(ModelBrokerClientTest, ReentrantDestructionInCanCreateSessionCallback) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  mojo::Remote<mojom::ModelSubscriber> remote;
  auto subscriber =
      std::make_unique<ModelSubscriber>(remote.BindNewPipeAndPassReceiver());

  bool first_called = false;
  bool second_called = false;
  subscriber->CanCreateSession(
      {}, base::BindLambdaForTesting(
              [&](std::optional<mojom::ModelUnavailableReason> reason,
                  std::optional<mojom::ModelNotSupportedDetailedReason>) {
                first_called = true;
                EXPECT_EQ(reason,
                          mojom::ModelUnavailableReason::kPendingAssets);
                subscriber.reset();
              }));
  subscriber->CanCreateSession(
      {}, base::BindLambdaForTesting(
              [&](std::optional<mojom::ModelUnavailableReason> reason,
                  std::optional<mojom::ModelNotSupportedDetailedReason>) {
                second_called = true;
                EXPECT_EQ(reason,
                          mojom::ModelUnavailableReason::kPendingAssets);
              }));

  remote->CapabilitiesUpdated(on_device_model::Capabilities());
  remote->Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kPendingAssets, std::nullopt));
  remote.FlushForTesting();
  EXPECT_TRUE(first_called);
  EXPECT_TRUE(second_called);
}

TEST(ModelBrokerClientTest,
     ReentrantDestructionAcrossWaitForClientAndCanCreateSession) {
  base::test::TaskEnvironment task_environment_;
  mojo::Remote<mojom::ModelSubscriber> remote;
  auto subscriber =
      std::make_unique<ModelSubscriber>(remote.BindNewPipeAndPassReceiver());

  bool wait_called = false;
  bool can_create_called = false;
  subscriber->WaitForClient(
      base::BindLambdaForTesting([&](base::WeakPtr<ModelClient> client) {
        wait_called = true;
        EXPECT_FALSE(client);
        subscriber.reset();
      }));
  subscriber->CanCreateSession(
      {}, base::BindLambdaForTesting(
              [&](std::optional<mojom::ModelUnavailableReason> reason,
                  std::optional<mojom::ModelNotSupportedDetailedReason>) {
                can_create_called = true;
                EXPECT_EQ(reason, mojom::ModelUnavailableReason::kNotSupported);
              }));

  remote->CapabilitiesUpdated(on_device_model::Capabilities());
  remote->Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
  remote.FlushForTesting();
  EXPECT_TRUE(wait_called);
  EXPECT_TRUE(can_create_called);
}

TEST(ModelBrokerClientTest, DisconnectedClientCheckAvailability) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;

  mojo::PendingReceiver<mojom::ModelBroker> receiver;
  ModelBrokerClient client(receiver.InitWithNewPipeAndPassRemote(),
                           logger.GetWeakPtr());

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           future.GetCallback());
  receiver.reset();

  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
}

TEST(ModelBrokerClientTest, CheckAvailabilityAfterDisconnect) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;

  mojo::PendingReceiver<mojom::ModelBroker> receiver;
  ModelBrokerClient client(receiver.InitWithNewPipeAndPassRemote(),
                           logger.GetWeakPtr());

  // Wait for the disconnect handler to fire before issuing a follow-up check.
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> initial_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           initial_future.GetCallback());
  receiver.reset();
  EXPECT_EQ(initial_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported, std::nullopt));

  // Subsequent checks after disconnect resolve immediately without hanging.
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> followup_future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           followup_future.GetCallback());
  EXPECT_TRUE(followup_future.IsReady());
  EXPECT_EQ(followup_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
}

TEST(ModelBrokerClientTest, ClientDestructionDropsPendingCheckAvailability) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;

  mojo::PendingReceiver<mojom::ModelBroker> receiver;
  auto client = std::make_unique<ModelBrokerClient>(
      receiver.InitWithNewPipeAndPassRemote(), logger.GetWeakPtr());

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  client->CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                            future.GetCallback());

  receiver.reset();
  client.reset();
  EXPECT_FALSE(future.IsReady());

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(future.IsReady());
}

TEST(ModelBrokerClientTest,
     ReentrantDestructionInCheckAvailabilityOnDisconnect) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;

  mojo::PendingReceiver<mojom::ModelBroker> receiver;
  auto client = std::make_unique<ModelBrokerClient>(
      receiver.InitWithNewPipeAndPassRemote(), logger.GetWeakPtr());

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> first_future;
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> second_future;
  client->CheckAvailability(
      mojom::OnDeviceFeature::kTest, {},
      base::BindLambdaForTesting([&](mojom::ModelUnavailableInfoPtr info) {
        client.reset();
        first_future.SetValue(std::move(info));
      }));
  client->CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                            second_future.GetCallback());
  receiver.reset();

  EXPECT_EQ(first_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
  EXPECT_EQ(second_future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
  EXPECT_EQ(client, nullptr);
}

TEST(ModelBrokerClientTest, ReentrantDestructionInCheckAvailabilityCallback) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  FakeManifestBroker broker;
  ScenarioBuilder::MinimalTestScenario(broker.component_state());
  broker.Startup();

  auto client = std::make_unique<ModelBrokerClient>(
      broker.state().BindAndPassRemoteBroker(), /*logger=*/nullptr);
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  client->CheckAvailability(
      mojom::OnDeviceFeature::kTest, {},
      base::BindLambdaForTesting([&](mojom::ModelUnavailableInfoPtr info) {
        client.reset();
        future.SetValue(std::move(info));
      }));

  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
  EXPECT_EQ(client, nullptr);
}

TEST(ModelBrokerClientTest, CheckAvailabilityDoesNotCreateSubscriber) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  FakeManifestBroker broker;
  ScenarioBuilder::MinimalTestScenario(broker.component_state());
  broker.Startup();

  ModelBrokerClient& client = broker.client();
  EXPECT_FALSE(client.HasSubscriber(mojom::OnDeviceFeature::kTest));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           future.GetCallback());
  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kPendingUsage, std::nullopt));
  EXPECT_FALSE(client.HasSubscriber(mojom::OnDeviceFeature::kTest));
}

TEST(ModelBrokerClientTest, CheckAvailabilityRejectsUnknownUseCase) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  FakeManifestBroker broker;
  ScenarioBuilder::MinimalTestScenario(broker.component_state());
  broker.Startup();

  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<mojom::ModelBroker> raw_remote(
      broker.state().BindAndPassRemoteBroker());
  raw_remote->CheckAvailability(
      "unknown_use_case", on_device_model::Capabilities(), base::DoNothing());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(), "Unsupported use case");
}

TEST(ModelBrokerClientTest, CheckAvailabilityDisabledFeature) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kOptimizationGuideModelExecution);
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;

  mojo::PendingReceiver<mojom::ModelBroker> receiver;
  ModelBrokerClient client(receiver.InitWithNewPipeAndPassRemote(),
                           logger.GetWeakPtr());

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  client.CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                           future.GetCallback());
  EXPECT_EQ(future.Get(),
            mojom::ModelUnavailableInfo::New(
                mojom::ModelUnavailableReason::kNotSupported,
                mojom::ModelNotSupportedDetailedReason::kFeatureNotEnabled));
}

TEST(ModelBrokerClientTest,
     CheckAvailabilityReportsTransientErrorDetailedReason) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeManifestBroker broker;
  ScenarioBuilder(broker.component_state())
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
  broker.Startup();
  broker.client().RequestAssetsFor("test");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return broker.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));

  // Drop free space below the cache-build threshold and trigger a fresh disk
  // space evaluation.
  broker.component_state().SetFreeDiskSpace(base::GiB(8));
  task_environment_.FastForwardBy(base::Seconds(11));
  broker.client().RequestAssetsFor("compose");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return broker.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches;
  }));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  broker.client().CheckAvailability(mojom::OnDeviceFeature::kTest, {},
                                    future.GetCallback());
  EXPECT_EQ(future.Get(), mojom::ModelUnavailableInfo::New(
                              mojom::ModelUnavailableReason::kTransientError,
                              mojom::ModelNotSupportedDetailedReason::
                                  kInsufficientDiskSpaceForCaches));
}

TEST(ModelBrokerClientTest, CheckAvailabilityToolUseMatchesModelClient) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  FakeManifestBroker broker;
  ScenarioBuilder::MinimalTestScenario(broker.component_state());
  broker.Startup();
  broker.client().RequestAssetsFor("test");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return broker.state().GetOnDeviceModelEligibility(
               mojom::OnDeviceFeature::kTest) ==
           OnDeviceModelEligibilityReason::kSuccess;
  }));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  broker.client().CheckAvailability(
      mojom::OnDeviceFeature::kTest,
      {on_device_model::CapabilityFlags::kToolUse}, future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST(ModelBrokerClientTest, BrokerDestructionWithQueuedCheckAvailability) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  auto broker = std::make_unique<FakeManifestBroker>();
  ScenarioBuilder::MinimalTestScenario(broker->component_state());
  ASSERT_TRUE(broker->WarmupPrefsAndAssets());
  broker->component_state().SetDeferRegistrationCallbacks(true);
  broker->Startup();
  ASSERT_TRUE(broker->component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));

  mojo::Remote<mojom::ModelBroker> raw_remote(
      broker->state().BindAndPassRemoteBroker());
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  raw_remote->CheckAvailability("test", on_device_model::Capabilities(),
                                future.GetCallback());
  raw_remote.FlushForTesting();
  EXPECT_FALSE(future.IsReady());

  broker.reset();
  raw_remote.FlushForTesting();
  EXPECT_FALSE(raw_remote.is_connected());
}

TEST(ModelBrokerClientTest, WaitForClientOnTransientError) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  mojo::Remote<mojom::ModelSubscriber> remote;
  auto subscriber =
      std::make_unique<ModelSubscriber>(remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<base::WeakPtr<ModelClient>> default_wait_future;
  base::test::TestFuture<base::WeakPtr<ModelClient>> persistent_wait_future;
  base::test::TestFuture<std::optional<mojom::ModelUnavailableReason>,
                         std::optional<mojom::ModelNotSupportedDetailedReason>>
      can_create_future;

  subscriber->WaitForClient(default_wait_future.GetCallback());
  subscriber->WaitForClient(persistent_wait_future.GetCallback(),
                            /*fail_on_transient_error=*/false);
  subscriber->CanCreateSession({}, can_create_future.GetCallback());

  remote->CapabilitiesUpdated(on_device_model::Capabilities());
  remote->Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kTransientError,
      mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpaceForCaches));
  remote.FlushForTesting();

  ASSERT_TRUE(subscriber->unavailable_info());
  EXPECT_EQ(subscriber->unavailable_info()->reason,
            mojom::ModelUnavailableReason::kTransientError);
  EXPECT_EQ(
      subscriber->unavailable_info()->detailed_reason,
      mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpaceForCaches);
  EXPECT_TRUE(default_wait_future.IsReady());
  EXPECT_FALSE(default_wait_future.Get());
  EXPECT_FALSE(persistent_wait_future.IsReady());
  EXPECT_EQ(can_create_future.Get<0>(),
            mojom::ModelUnavailableReason::kTransientError);
  EXPECT_EQ(
      can_create_future.Get<1>(),
      mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpaceForCaches);

  remote->Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kNotSupported,
      mojom::ModelNotSupportedDetailedReason::kGpuBlocked));
  remote.FlushForTesting();
  ASSERT_TRUE(subscriber->unavailable_info());
  EXPECT_EQ(subscriber->unavailable_info()->reason,
            mojom::ModelUnavailableReason::kNotSupported);
  EXPECT_EQ(subscriber->unavailable_info()->detailed_reason,
            mojom::ModelNotSupportedDetailedReason::kGpuBlocked);
  EXPECT_TRUE(persistent_wait_future.IsReady());
  EXPECT_FALSE(persistent_wait_future.Get());
}

TEST(ModelBrokerClientTest, GetClientIfAvailableResolvesNullOnPendingAssets) {
  base::test::TaskEnvironment task_environment_;
  mojo::Remote<mojom::ModelSubscriber> remote;
  auto subscriber =
      std::make_unique<ModelSubscriber>(remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<base::WeakPtr<ModelClient>> pending_future;
  subscriber->GetClientIfAvailable(pending_future.GetCallback());
  EXPECT_FALSE(pending_future.IsReady());

  remote->Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kPendingAssets,
      /*detailed_reason=*/std::nullopt));
  remote.FlushForTesting();
  EXPECT_TRUE(pending_future.IsReady());
  EXPECT_FALSE(pending_future.Get());

  // Subsequent calls while unavailable resolve synchronously to nullptr.
  base::test::TestFuture<base::WeakPtr<ModelClient>> immediate_future;
  subscriber->GetClientIfAvailable(immediate_future.GetCallback());
  EXPECT_TRUE(immediate_future.IsReady());
  EXPECT_FALSE(immediate_future.Get());
}

// Verify that when requesting a session while assets are still pending, the
// client will wait for the assets before resolving the callback.
TEST(ModelBrokerClientTest, PendingClient) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;
  FakeManifestBroker broker;
  ScenarioBuilder::MinimalTestScenario(broker.component_state());
  broker.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  broker.Startup();

  auto& client = broker.client();
  EXPECT_FALSE(client.HasSubscriber(mojom::OnDeviceFeature::kTest));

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

  broker.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kHealthy);
  ASSERT_TRUE(future.Take());
}

// Verify that CreateSession works when all the assets are provided.
TEST(ModelBrokerClientTest, ReadyWithSetupClient) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;
  FakeManifestBroker broker;
  ScenarioBuilder::MinimalTestScenario(broker.component_state());
  broker.Startup();
  broker.client().RequestAssetsFor("test");
  task_environment_.RunUntilIdle();

  auto& client = broker.client();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;

  // Requesting the feature we've provided assets for should succeed.
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       future.GetCallback());
  ASSERT_TRUE(future.Take());
}

// Verify that CreateSession works when all the assets are provided using a
// custom use case string.
TEST(ModelBrokerClientTest, ReadyWithUseCaseClient) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  if (!features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger;
  FakeManifestBroker broker;
  ScenarioBuilder::MinimalTestScenario(broker.component_state());
  broker.Startup();
  broker.client().RequestAssetsFor("test");
  task_environment_.RunUntilIdle();

  auto& client = broker.client();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> future;

  // Requesting the feature via its use case name "test" should succeed.
  client.CreateSession("test", SessionConfigParams{}, future.GetCallback());
  ASSERT_TRUE(future.Take());
}

TEST(ModelBrokerClientTest, GetConfigNulloptWhenNotSet) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeManifestBroker broker;
  ScenarioBuilder(broker.component_state()).Finish();
  broker.Startup();

  auto& client = broker.client();
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> future;
  client.GetConfig(mojom::OnDeviceFeature::kTest, future.GetCallback());

  auto result = future.Take();
  EXPECT_FALSE(result.has_value());
}

// Sometimes a feature is not supported for certain base models (e.g. EE model).
// Attempts to create a Session for such features should fully resolve as
// unavailable.
TEST(ModelBrokerClientTest, UnavailableAdaptationRejectsSession) {
  ScopedModelBrokerFeatureList scoped_feature_list;
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeManifestBroker broker;
  // Start up with no test solution in manifest.
  ScenarioBuilder(broker.component_state()).Finish();
  broker.Startup();

  auto& client = broker.client();
  base::test::TestFuture<std::unique_ptr<OnDeviceSession>> session_future;
  client.CreateSession(mojom::OnDeviceFeature::kTest, SessionConfigParams{},
                       session_future.GetCallback());

  task_environment.RunUntilIdle();
  // Session should resolve to unavailable.
  auto session = session_future.Take();
  ASSERT_FALSE(session);
}

TEST(ModelBrokerClientTest, UnavailableDisconnectsOpenSessionsImmediately) {
  base::test::TaskEnvironment task_environment;
  mojo::Remote<mojom::ModelSubscriber> subscriber_remote;
  auto subscriber = std::make_unique<ModelSubscriber>(
      subscriber_remote.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::ModelSolution> solution_remote;
  mojo::PendingReceiver<mojom::ModelSolution> receiver =
      solution_remote.InitWithNewPipeAndPassReceiver();

  subscriber_remote->CapabilitiesUpdated(on_device_model::Capabilities());
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote));
  subscriber_remote.FlushForTesting();

  OptimizationGuideLogger logger;
  ASSERT_TRUE(subscriber->client());
  base::WeakPtr<ModelClient> weak_client = subscriber->client()->GetWeakPtr();
  std::unique_ptr<OnDeviceSession> session =
      subscriber->client()->CreateSession(SessionConfigParams{},
                                          logger.GetWeakPtr());
  ASSERT_TRUE(session);

  // Sending Unavailable must immediately sever existing sessions and invalidate
  // ModelClient weak pointers.
  subscriber_remote->Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
  subscriber_remote.FlushForTesting();
  EXPECT_FALSE(weak_client);
  EXPECT_FALSE(subscriber->client());

  proto::ExampleForTestingRequest req;
  req.set_string_value("after_unavailable");
  ResponseHolder resp;
  session->ExecuteModel(req, resp.GetStreamingCallback());
  EXPECT_FALSE(resp.GetFinalStatus());
}

TEST(ModelBrokerClientTest, AvailableReplacesClientWhileSessionsDrain) {
  base::test::TaskEnvironment task_environment;
  mojo::Remote<mojom::ModelSubscriber> subscriber_remote;
  auto subscriber = std::make_unique<ModelSubscriber>(
      subscriber_remote.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_1;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_1 =
      solution_remote_1.InitWithNewPipeAndPassReceiver();
  subscriber_remote->CapabilitiesUpdated(on_device_model::Capabilities());
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_1));
  subscriber_remote.FlushForTesting();

  OptimizationGuideLogger logger;
  ASSERT_TRUE(subscriber->client());
  base::WeakPtr<ModelClient> weak_client_1 = subscriber->client()->GetWeakPtr();
  std::unique_ptr<OnDeviceSession> session_1 =
      subscriber->client()->CreateSession(SessionConfigParams{},
                                          logger.GetWeakPtr());
  ASSERT_TRUE(session_1);

  // Replacing the subscriber client routes new requests to client 2 while
  // keeping client 1 alive for draining sessions.
  mojo::PendingRemote<mojom::ModelSolution> solution_remote_2;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_2 =
      solution_remote_2.InitWithNewPipeAndPassReceiver();
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_2));
  subscriber_remote.FlushForTesting();

  ASSERT_TRUE(subscriber->client());
  EXPECT_NE(subscriber->client(), weak_client_1.get());
  EXPECT_TRUE(weak_client_1);
  std::unique_ptr<OnDeviceSession> cloned_session_1 = session_1->Clone();
  ASSERT_TRUE(cloned_session_1);

  // Dropping one session leaves client 1 alive for the clone.
  session_1.reset();
  EXPECT_TRUE(weak_client_1);

  // Closing the last draining session drops the final lease on client 1.
  cloned_session_1.reset();
  EXPECT_FALSE(weak_client_1);
}

TEST(ModelBrokerClientTest, DrainingClientDisconnectInvalidatesSessions) {
  base::test::TaskEnvironment task_environment;
  mojo::Remote<mojom::ModelSubscriber> subscriber_remote;
  auto subscriber = std::make_unique<ModelSubscriber>(
      subscriber_remote.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_1;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_1 =
      solution_remote_1.InitWithNewPipeAndPassReceiver();
  subscriber_remote->CapabilitiesUpdated(on_device_model::Capabilities());
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_1));
  subscriber_remote.FlushForTesting();

  OptimizationGuideLogger logger;
  ASSERT_TRUE(subscriber->client());
  base::WeakPtr<ModelClient> weak_client_1 = subscriber->client()->GetWeakPtr();
  std::unique_ptr<OnDeviceSession> session_1 =
      subscriber->client()->CreateSession(SessionConfigParams{},
                                          logger.GetWeakPtr());
  ASSERT_TRUE(session_1);

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_2;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_2 =
      solution_remote_2.InitWithNewPipeAndPassReceiver();
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_2));
  subscriber_remote.FlushForTesting();
  ASSERT_TRUE(subscriber->client());
  ASSERT_TRUE(weak_client_1);

  // Disconnecting the draining solution pipe destroys the draining client even
  // while its session remains open, failing execution immediately.
  receiver_1.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !weak_client_1; }));
  EXPECT_TRUE(subscriber->client());

  proto::ExampleForTestingRequest req;
  req.set_string_value("after_disconnect");
  ResponseHolder resp;
  session_1->ExecuteModel(req, resp.GetStreamingCallback());
  EXPECT_FALSE(resp.GetFinalStatus());
}

TEST(ModelBrokerClientTest, ActiveDisconnectKeepsWaitersPendingUntilAvailable) {
  base::test::TaskEnvironment task_environment;
  mojo::Remote<mojom::ModelSubscriber> subscriber_remote;
  auto subscriber = std::make_unique<ModelSubscriber>(
      subscriber_remote.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_1;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_1 =
      solution_remote_1.InitWithNewPipeAndPassReceiver();
  subscriber_remote->CapabilitiesUpdated(on_device_model::Capabilities());
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_1));
  subscriber_remote.FlushForTesting();

  ASSERT_TRUE(subscriber->client());
  base::WeakPtr<ModelClient> weak_client_1 = subscriber->client()->GetWeakPtr();

  // Disconnecting the active solution resets `client()` without marking the
  // subscriber unavailable, so new callers stay pending until the next
  // `Available()`.
  receiver_1.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !weak_client_1; }));
  EXPECT_FALSE(subscriber->client());

  OptimizationGuideLogger logger;
  base::test::TestFuture<base::WeakPtr<ModelClient>> wait_future;
  base::test::TestFuture<std::unique_ptr<OnDeviceSession>> session_future;
  subscriber->WaitForClient(wait_future.GetCallback());
  subscriber->CreateSession(SessionConfigParams{}, session_future.GetCallback(),
                            logger.GetWeakPtr());
  subscriber_remote.FlushForTesting();
  EXPECT_FALSE(wait_future.IsReady());
  EXPECT_FALSE(session_future.IsReady());

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_2;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_2 =
      solution_remote_2.InitWithNewPipeAndPassReceiver();
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_2));
  subscriber_remote.FlushForTesting();

  ASSERT_TRUE(wait_future.IsReady());
  EXPECT_EQ(wait_future.Take().get(), subscriber->client());
  ASSERT_TRUE(session_future.IsReady());
  EXPECT_TRUE(session_future.Take());
}

TEST(ModelBrokerClientTest,
     UnavailableDestroysDrainingClientsAndDisconnectsSessions) {
  base::test::TaskEnvironment task_environment;
  mojo::Remote<mojom::ModelSubscriber> subscriber_remote;
  auto subscriber = std::make_unique<ModelSubscriber>(
      subscriber_remote.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_1;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_1 =
      solution_remote_1.InitWithNewPipeAndPassReceiver();
  subscriber_remote->CapabilitiesUpdated(on_device_model::Capabilities());
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_1));
  subscriber_remote.FlushForTesting();

  OptimizationGuideLogger logger;
  ASSERT_TRUE(subscriber->client());
  base::WeakPtr<ModelClient> weak_client_1 = subscriber->client()->GetWeakPtr();
  std::unique_ptr<OnDeviceSession> session_1 =
      subscriber->client()->CreateSession(SessionConfigParams{},
                                          logger.GetWeakPtr());
  ASSERT_TRUE(session_1);

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_2;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_2 =
      solution_remote_2.InitWithNewPipeAndPassReceiver();
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_2));
  subscriber_remote.FlushForTesting();
  ASSERT_TRUE(subscriber->client());
  ASSERT_TRUE(weak_client_1);

  // Sending Unavailable must destroy draining clients alongside the active
  // client and immediately fail execution on their open sessions.
  subscriber_remote->Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kNotSupported, std::nullopt));
  subscriber_remote.FlushForTesting();
  EXPECT_FALSE(weak_client_1);
  EXPECT_FALSE(subscriber->client());

  proto::ExampleForTestingRequest req;
  req.set_string_value("after_unavailable");
  ResponseHolder resp;
  session_1->ExecuteModel(req, resp.GetStreamingCallback());
  EXPECT_FALSE(resp.GetFinalStatus());
}

TEST(ModelBrokerClientTest, SubscriberDestructionWhileLeasesHeldIsSafe) {
  base::test::TaskEnvironment task_environment;
  mojo::Remote<mojom::ModelSubscriber> subscriber_remote;
  auto subscriber = std::make_unique<ModelSubscriber>(
      subscriber_remote.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_1;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_1 =
      solution_remote_1.InitWithNewPipeAndPassReceiver();
  subscriber_remote->CapabilitiesUpdated(on_device_model::Capabilities());
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_1));
  subscriber_remote.FlushForTesting();

  OptimizationGuideLogger logger;
  ASSERT_TRUE(subscriber->client());
  base::WeakPtr<ModelClient> weak_client_1 = subscriber->client()->GetWeakPtr();
  std::unique_ptr<OnDeviceSession> session_1 =
      subscriber->client()->CreateSession(SessionConfigParams{},
                                          logger.GetWeakPtr());
  ASSERT_TRUE(session_1);

  mojo::PendingRemote<mojom::ModelSolution> solution_remote_2;
  mojo::PendingReceiver<mojom::ModelSolution> receiver_2 =
      solution_remote_2.InitWithNewPipeAndPassReceiver();
  subscriber_remote->Available(MakeTestSolutionConfig(),
                               std::move(solution_remote_2));
  subscriber_remote.FlushForTesting();

  ASSERT_TRUE(subscriber->client());
  base::WeakPtr<ModelClient> weak_client_2 = subscriber->client()->GetWeakPtr();
  std::unique_ptr<OnDeviceSession> session_2 =
      subscriber->client()->CreateSession(SessionConfigParams{},
                                          logger.GetWeakPtr());
  ASSERT_TRUE(session_2);
  ASSERT_TRUE(weak_client_1);
  ASSERT_TRUE(weak_client_2);

  // Destroying the subscriber while both draining and active sessions hold
  // leases must invalidate client weak pointers and leave subsequent session
  // destruction safe.
  subscriber.reset();
  EXPECT_FALSE(weak_client_1);
  EXPECT_FALSE(weak_client_2);

  std::unique_ptr<OnDeviceSession> cloned_session_1 = session_1->Clone();
  std::unique_ptr<OnDeviceSession> cloned_session_2 = session_2->Clone();
  EXPECT_TRUE(cloned_session_1);
  EXPECT_TRUE(cloned_session_2);

  cloned_session_1.reset();
  cloned_session_2.reset();
  session_1.reset();
  session_2.reset();
}

}  // namespace optimization_guide
