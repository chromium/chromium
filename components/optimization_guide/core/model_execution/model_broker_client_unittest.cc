// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/model_broker_client.h"

#include <memory>
#include <optional>

#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/fake_manifest_broker.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {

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
  remote->Unavailable(mojom::ModelUnavailableReason::kPendingAssets,
                      std::nullopt);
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
  remote->Unavailable(mojom::ModelUnavailableReason::kNotSupported,
                      std::nullopt);
  remote.FlushForTesting();
  EXPECT_TRUE(wait_called);
  EXPECT_TRUE(can_create_called);
}

TEST(ModelBrokerClientTest, WaitForClientOnTransientError) {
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
  remote->Unavailable(
      mojom::ModelUnavailableReason::kTransientError,
      mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpace);
  remote.FlushForTesting();

  EXPECT_TRUE(default_wait_future.IsReady());
  EXPECT_FALSE(default_wait_future.Get());
  EXPECT_FALSE(persistent_wait_future.IsReady());
  EXPECT_EQ(can_create_future.Get<0>(),
            mojom::ModelUnavailableReason::kTransientError);
  EXPECT_EQ(can_create_future.Get<1>(),
            mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpace);

  remote->Unavailable(mojom::ModelUnavailableReason::kNotSupported,
                      std::nullopt);
  remote.FlushForTesting();
  EXPECT_TRUE(persistent_wait_future.IsReady());
  EXPECT_FALSE(persistent_wait_future.Get());
}

// Verify that when requesting a session while assets are still pending, the
// client will wait for the assets before resolving the callback.
TEST(ModelBrokerClientTest, PendingClient) {
  ScopedModelBrokerFeatureList scoped_feature_list;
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

}  // namespace optimization_guide
