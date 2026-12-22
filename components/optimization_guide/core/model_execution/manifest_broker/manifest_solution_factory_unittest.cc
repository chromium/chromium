// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/json/values_util.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_broker_state.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/solution_states.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/fake_manifest_broker.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/test_manifest_asset_manager_component_state.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/model_execution/test/fake_model_assets.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/request_builder.h"
#include "components/optimization_guide/core/model_execution/test/response_holder.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/features/compose.pb.h"
#include "components/optimization_guide/proto/features/example_for_testing.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/test_support/fake_service.h"
#include "services/preferences/public/cpp/dictionary_value_update.h"
#include "services/preferences/public/cpp/scoped_pref_update.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {

// These tests verify that ManifestBroker follows recipes correctly, e.g. the
// right configs are served, working solutions that load models correctly are
// constructed, etc.
class ManifestSolutionFactoryTest : public testing::Test {
 public:
  ManifestSolutionFactoryTest() = default;

  void SetUp() override {
    if (!features::IsOnDeviceExecutionEnabled()) {
      GTEST_SKIP() << "On-device execution is not enabled on this platform.";
    }
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    // Service should eventually idle out after all sessions are destroyed.
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return !fake_.launcher().is_service_running(); }));
  }

 protected:
  ScopedModelBrokerFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeManifestBroker fake_;
};

// Tests that the feature config is propagated correctly from the manifest to
// the client.
TEST_F(ManifestSolutionFactoryTest, PropagatesFeatureConfig) {
  proto::Any config;
  config.set_type_url("type.googleapis.com/test.Config");
  config.set_value("test_value");

  ScenarioBuilder(fake_.component_state())
      .SetFeatureConfig(DeviceCategory::kGpuHighTier, "summarizer_api", config)
      .Finish();
  fake_.Startup();
  base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> future;
  fake_.client().GetConfig(mojom::OnDeviceFeature::kSummarize,
                           future.GetCallback());

  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->As<proto::Any>()->value(), "test_value");
}

// Tests that the ManifestBrokerState can handle arbitrary use cases that are
// not part of the pre-defined `mojom::OnDeviceFeature` enum.
TEST_F(ManifestSolutionFactoryTest, SupportsArbitraryUseCases) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("custom_use_case", "model_A")
      .Finish();
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession("custom_use_case", SessionConfigParams{},
                               session_future.GetCallback());

  auto session = session_future.Take();
  ASSERT_TRUE(session);
}

// Trying to use a feature that's missing from the manifest should fail,
// not wait for a download to complete.
TEST_F(ManifestSolutionFactoryTest, SessionFailsForMissingFeature) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("custom_use_case", "model_A")
      .Finish();
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  EXPECT_FALSE(session_future.Take());
}

class ExampleProtoManifestSolutionFactoryTest
    : public ManifestSolutionFactoryTest {
 public:
  void SetUp() override {
#if defined(OFFICIAL_BUILD)
    GTEST_SKIP() << "ExampleForTesting proto descriptors are omitted in "
                    "official builds.";
#else
    ManifestSolutionFactoryTest::SetUp();
#endif
  }
};

// Test that a simple feature can be executed successfully.
TEST_F(ExampleProtoManifestSolutionFactoryTest, ExecuteTestFeature) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());

  auto session = session_future.Take();
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");

  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());

  EXPECT_TRUE(response.GetFinalStatus());

  std::string expected_response =
      ("Cache weight: 1015"
       "Encoder cache weight: 1016"
       "Adapter cache weight: 1017"
       "hello max:1024"
       "TopK: 64, Temp: 1");
  EXPECT_EQ(*response.value(), expected_response);
}

// Test that the GPU cache feature can be executed successfully.
TEST_F(ExampleProtoManifestSolutionFactoryTest, ExecuteTestGpuCacheFeature) {
  base::test::ScopedFeatureList feature_list;
  // TODO(crbug.com/461547475): GPU cache flag is experimental for now, remove
  // once it's no longer needed.
  feature_list.InitWithFeatures(
      {on_device_model::features::kOnDeviceModelGpuProgramCache,
       on_device_model::features::kOnDeviceModelGpuWeightCache},
      {});
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "gpu_model_A",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE,
              /* supported_ranks= */ {},
              /* max_tokens= */ 100),
          FakeBaseModelAsset::Content{
              .cache_weight = 1015,
              .encoder_cache_weight = 1016,
              .adapter_cache_weight = 1017,
              .mtp_drafter_cache_weight = 1018,
              .shader_cache_data = "0xcafebabe",
              .mtp_drafter_shader_cache_data = "0xdeadbeef"},
          "1.0.0.1")
      .AddUnsafeSolution("test", "gpu_model_A")
      .Finish();
  fake_.Startup();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());

  auto session = session_future.Take();
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");

  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());

  EXPECT_TRUE(response.GetFinalStatus());

  std::string expected_response =
      ("Fastest inference"
       "Cache weight: 1015"
       "Encoder cache weight: 1016"
       "Adapter cache weight: 1017"
       "Shader cache data: 0xcafebabe"
       "hello max:1024"
       "TopK: 64, Temp: 1");
  EXPECT_EQ(*response.value(), expected_response);
}

// Test that MTP drafter weight and program caches are plumbed when speculative
// decoding is enabled.
TEST_F(ExampleProtoManifestSolutionFactoryTest,
       ExecuteTestGpuMtpDrafterCacheFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {on_device_model::features::kOnDeviceModelGpuProgramCache,
       on_device_model::features::kOnDeviceModelGpuWeightCache,
       on_device_model::features::kOnDeviceModelSpeculativeDecoding},
      {});
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "gpu_model_A",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE,
              /* supported_ranks= */ {},
              /* max_tokens= */ 100),
          FakeBaseModelAsset::Content{
              .cache_weight = 1015,
              .encoder_cache_weight = 1016,
              .adapter_cache_weight = 1017,
              .mtp_drafter_cache_weight = 1018,
              .shader_cache_data = "0xcafebabe",
              .mtp_drafter_shader_cache_data = "0xdeadbeef"},
          "1.0.0.1")
      .AddUnsafeSolution("test", "gpu_model_A")
      .Finish();
  fake_.Startup();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());

  auto session = session_future.Take();
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");

  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());

  EXPECT_TRUE(response.GetFinalStatus());

  std::string expected_response =
      ("Fastest inference"
       "Cache weight: 1015"
       "Encoder cache weight: 1016"
       "Adapter cache weight: 1017"
       "Shader cache data: 0xcafebabe"
       "MTP drafter cache weight: 1018"
       "MTP drafter shader cache data: 0xdeadbeef"
       "hello max:1024"
       "TopK: 64, Temp: 1");
  EXPECT_EQ(*response.value(), expected_response);
}

// Test that weight caches written by the CPU backend are invalidated before
// they are used by the GPU backend, while the program cache is kept.
TEST_F(ExampleProtoManifestSolutionFactoryTest,
       InvalidatesWeightCachesOnBackendChange) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {on_device_model::features::kOnDeviceModelGpuProgramCache,
       on_device_model::features::kOnDeviceModelGpuWeightCache},
      {});
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "gpu_model_A",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE,
              /* supported_ranks= */ {},
              /* max_tokens= */ 100),
          FakeBaseModelAsset::Content{
              .cache_weight = 1015,
              .encoder_cache_weight = 1016,
              .adapter_cache_weight = 1017,
              .shader_cache_data = "0xcafebabe",
              .weight_cache_fingerprint = GetWeightCacheFingerprint(
                  proto::BaseModelRecipe::BACKEND_TYPE_CPU)},
          "1.0.0.1")
      .AddUnsafeSolution("test", "gpu_model_A")
      .Finish();
  fake_.Startup();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());

  auto session = session_future.Take();
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");

  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());

  EXPECT_TRUE(response.GetFinalStatus());

  // The weight caches are truncated, so no cache weights are reported.
  std::string expected_response =
      ("Fastest inference"
       "Shader cache data: 0xcafebabe"
       "hello max:1024"
       "TopK: 64, Temp: 1");
  EXPECT_EQ(*response.value(), expected_response);
}

// Starts the broker with a GPU model that has caches, records the "test" use
// case as last used `time_since_last_use` ago, restarts the broker and returns
// the response from executing the model.
namespace {
std::string ExecuteGpuCacheModelLastUsedAgo(
    FakeManifestBroker& fake,
    base::TimeDelta time_since_last_use) {
  ScenarioBuilder(fake.component_state())
      .AddBaseModel(
          "gpu_model_A",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE,
              /* supported_ranks= */ {},
              /* max_tokens= */ 100),
          FakeBaseModelAsset::Content{
              .cache_weight = 1015,
              .shader_cache_data = "0xcafebabe",
          },
          "1.0.0.1")
      .AddUnsafeSolution("test", "gpu_model_A")
      .Finish();
  // Initialize the broker once so it is ready on the next startup, then
  // backdate the last use and restart.
  fake.Startup();
  if (!fake.CreateSession()) {
    ADD_FAILURE() << "Failed to create warmup session";
    return "";
  }
  fake.SimulateShutdown();
  ::prefs::ScopedDictionaryPrefUpdate(
      &fake.local_state(),
      model_execution::prefs::localstate::kLastUsageByFeature)
      ->Set("test", base::TimeToValue(base::Time::Now() - time_since_last_use));
  fake.Startup();
  base::RunLoop().RunUntilIdle();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake.client().CreateSession(mojom::OnDeviceFeature::kTest,
                              SessionConfigParams{},
                              session_future.GetCallback());
  auto session = session_future.Take();
  if (!session) {
    ADD_FAILURE() << "Failed to create session";
    return "";
  }

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");
  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());
  if (!response.GetFinalStatus()) {
    ADD_FAILURE() << "Model execution failed";
    return "";
  }
  return *response.value();
}
}  // namespace

// Test that caches are deleted when the model was not used within the cache
// eviction period.
TEST_F(ExampleProtoManifestSolutionFactoryTest, EvictsCachesOfUnusedModel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {on_device_model::features::kOnDeviceModelGpuProgramCache,
       on_device_model::features::kOnDeviceModelGpuWeightCache,
       kOnDeviceModelCacheEviction},
      {});
  EXPECT_EQ(ExecuteGpuCacheModelLastUsedAgo(fake_, base::Days(31)),
            "Fastest inference"
            "hello max:1024"
            "TopK: 64, Temp: 1");
}

// Test that caches are kept when the model was used within the cache eviction
// period.
TEST_F(ExampleProtoManifestSolutionFactoryTest,
       KeepsCachesOfRecentlyUsedModel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {on_device_model::features::kOnDeviceModelGpuProgramCache,
       on_device_model::features::kOnDeviceModelGpuWeightCache,
       kOnDeviceModelCacheEviction},
      {});
  EXPECT_EQ(ExecuteGpuCacheModelLastUsedAgo(fake_, base::Days(29)),
            "Fastest inference"
            "Cache weight: 1015"
            "Shader cache data: 0xcafebabe"
            "hello max:1024"
            "TopK: 64, Temp: 1");
}

// Test that a simple feature can be executed successfully.
TEST_F(ExampleProtoManifestSolutionFactoryTest, ExecuteTestFeatureWithHints) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "model_A",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_CPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE,
              /* supported_ranks= */ {4, 5},
              /* max_tokens= */ 100))
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());

  auto session = session_future.Take();
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");

  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());

  EXPECT_TRUE(response.GetFinalStatus());

  std::string expected_response =
      ("CPU backend"
       "Fastest inference"
       "Cache weight: 1015"
       "Encoder cache weight: 1016"
       "Adapter cache weight: 1017"
       "hello max:1024"
       "TopK: 64, Temp: 1");
  EXPECT_EQ(*response.value(), expected_response);
}

TEST_F(ExampleProtoManifestSolutionFactoryTest,
       ExecuteTestFeatureWithAdaptation) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddAdaptation("model_A1", "model_A")
      .AddUnsafeSolution("test", "model_A1")
      .Finish();
  fake_.Startup();
  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());

  auto session = session_future.Take();
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");

  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());

  ASSERT_TRUE(response.GetFinalStatus());

  std::string expected_response =
      ("Adaptation model: 1"
       "Cache weight: 1015"
       "Encoder cache weight: 1016"
       "Adapter cache weight: 1017"
       "hello max:1024"
       "TopK: 64, Temp: 1");
  EXPECT_EQ(*response.value(), expected_response);
}

// Stuff should still work even if we use a bunch of models at the same time,
// as long as the backend supports it.
TEST_F(ManifestSolutionFactoryTest, ModelContention) {
  auto config = []() {
    proto::SolutionConfig solution_config;
    *solution_config.mutable_feature() = SimpleComposeConfig();
    return solution_config;
  }();

  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddBaseModel("model_B")
      .AddAdaptation("model_A1", "model_A")
      .AddAdaptation("model_A2", "model_A")
      .AddUnsafeSolution("case_A", "model_A", config)
      .AddUnsafeSolution("case_A1", "model_A1", config)
      .AddUnsafeSolution("case_A2a", "model_A2", config)
      .AddUnsafeSolution("case_A2b", "model_A2", config)
      .AddUnsafeSolution("case_B", "model_B", config)
      .Finish();
  fake_.Startup();

  std::vector<std::string> use_case_by_session{
      "case_A", "case_A1", "case_A2a", "case_A2b", "case_B",
      "case_A", "case_A1", "case_A2a", "case_A2b", "case_B",
  };

  std::vector<base::test::TestFuture<ModelBrokerClient::CreateSessionResult>>
      session_futures(use_case_by_session.size());
  for (size_t i = 0; i < use_case_by_session.size(); i++) {
    fake_.client().CreateSession(use_case_by_session[i], SessionConfigParams{},
                                 session_futures[i].GetCallback());
  }
  std::vector<ModelBrokerClient::CreateSessionResult> sessions(
      use_case_by_session.size());
  for (size_t i = 0; i < use_case_by_session.size(); i++) {
    sessions[i] = session_futures[i].Take();
  }

  std::vector<ResponseHolder> responses(use_case_by_session.size());
  for (size_t i = 0; i < use_case_by_session.size(); i++) {
    sessions[i]->ExecuteModel(UserInputRequest("hello"),
                              responses[i].GetStreamingCallback());
  }

  for (size_t i = 0; i < use_case_by_session.size(); i++) {
    EXPECT_TRUE(responses[i].GetFinalStatus());
  }
}

TEST_F(ManifestSolutionFactoryTest, PropagatesModelCapabilities) {
  auto solution_config = []() {
    proto::SolutionConfig config;
    config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_IMAGE_INPUT);
    *config.mutable_feature() = SimpleComposeConfig();
    return config;
  }();
  auto thinking_solution_config = []() {
    proto::SolutionConfig config;
    config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_THINKING);
    *config.mutable_feature() = SimpleComposeConfig();
    return config;
  }();
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("case_A", "model_A", solution_config)
      .AddUnsafeSolution("case_B", "model_A", thinking_solution_config)
      .Finish();
  fake_.Startup();

  auto& subscriber = fake_.client().GetSubscriber("case_A");
  fake_.client().RequestAssetsFor("case_A");

  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  subscriber.WaitForClient(client_future.GetCallback());
  ASSERT_TRUE(client_future.Take());

  // Verify that a supported capability succeeds.
  on_device_model::Capabilities required_caps;
  required_caps.Put(on_device_model::CapabilityFlags::kImageInput);
  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  fake_.client().CheckAvailability("case_A", required_caps,
                                   future.GetCallback());

  // No unavailable info because capability is supported.
  EXPECT_FALSE(future.Get());

  // Verify that unsupported capabilities (Audio and Thinking) fail.
  for (on_device_model::CapabilityFlags unsupported_cap :
       {on_device_model::CapabilityFlags::kAudioInput,
        on_device_model::CapabilityFlags::kThinking}) {
    SCOPED_TRACE(static_cast<int>(unsupported_cap));
    base::test::TestFuture<mojom::ModelUnavailableInfoPtr> unsupported_future;
    fake_.client().CheckAvailability("case_A", {unsupported_cap},
                                     unsupported_future.GetCallback());
    EXPECT_EQ(unsupported_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kNotSupported,
                  mojom::ModelNotSupportedDetailedReason::
                      kModelAdaptationNotAvailable));
  }

  // Verify that a solution advertising thinking supports kThinking.
  auto& thinking_subscriber = fake_.client().GetSubscriber("case_B");
  fake_.client().RequestAssetsFor("case_B");
  base::test::TestFuture<base::WeakPtr<ModelClient>> thinking_client_future;
  thinking_subscriber.WaitForClient(thinking_client_future.GetCallback());
  ASSERT_TRUE(thinking_client_future.Take());

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> thinking_future;
  fake_.client().CheckAvailability(
      "case_B", {on_device_model::CapabilityFlags::kThinking},
      thinking_future.GetCallback());
  EXPECT_FALSE(thinking_future.Get());
}

TEST_F(ManifestSolutionFactoryTest, IdleTimeoutOverride) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kOnDeviceModelIdleTimeout, {{"on_device_model_idle_timeout", "10s"}});

  auto config = []() {
    proto::SolutionConfig solution_config;
    *solution_config.mutable_feature() = SimpleComposeConfig();
    return solution_config;
  }();

  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A", config)
      .Finish();
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  auto session = session_future.Take();
  ASSERT_TRUE(session);

  ResponseHolder response;
  session->ExecuteModel(UserInputRequest("hello"),
                        response.GetStreamingCallback());
  ASSERT_TRUE(response.GetFinalStatus());
  EXPECT_TRUE(fake_.launcher().is_service_running());

  // Destroy the active session so the model remotes become idle.
  session.reset();
  task_environment_.FastForwardBy(base::Seconds(9));
  EXPECT_TRUE(fake_.launcher().is_service_running());

  // Once the 10s idle timeout elapses, the base model unloads and the service
  // shuts down (instead of waiting for the default 1m timeout).
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(fake_.launcher().is_service_running());
}

TEST_F(ExampleProtoManifestSolutionFactoryTest, ExecuteModelWithPostprocessor) {
  base::test::ScopedFeatureList feature_list{kOnDeviceWebSpeechPolisherModel};

  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A", FakeBaseModelAsset::Content{.weight = 1})
      .AddBaseModel("polisher", FakeBaseModelAsset::Content{.weight = 2})
      .AddPostprocessedModel("postprocessed_A", "model_A", "polisher")
      .AddUnsafeSolution("test", "postprocessed_A")
      .Finish();
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  auto session = session_future.Take();
  ASSERT_TRUE(session);

  proto::ExampleForTestingRequest request;
  request.set_string_value("hello");

  ResponseHolder response;
  session->ExecuteModel(request, response.GetStreamingCallback());
  ASSERT_TRUE(response.GetFinalStatus());
  EXPECT_EQ(*response.value(),
            "Base model: 1"
            "Postprocessor model: 2"
            "hello max:1024"
            "TopK: 64, Temp: 1");
}

TEST_F(ManifestSolutionFactoryTest, ResolvesBaseModelForBaseModel) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("gemma4_component")
      .AddUnsafeSolution("test", "gemma4_component")
      .Finish();
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  auto session = session_future.Take();
  ASSERT_TRUE(session);
  ASSERT_TRUE(
      fake_.client().GetSubscriber(mojom::OnDeviceFeature::kTest).client());
  EXPECT_EQ(fake_.client()
                .GetSubscriber(mojom::OnDeviceFeature::kTest)
                .client()
                ->base_model(),
            OnDeviceBaseModel::kGemma4);
}

TEST_F(ManifestSolutionFactoryTest, ResolvesBaseModelUnwrapsAdaptation) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("nano_v3_gpu_component")
      .AddAdaptation("test_adaptation", "nano_v3_gpu_component")
      .AddUnsafeSolution("test", "test_adaptation")
      .Finish();
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  auto session = session_future.Take();
  ASSERT_TRUE(session);
  ASSERT_TRUE(
      fake_.client().GetSubscriber(mojom::OnDeviceFeature::kTest).client());
  EXPECT_EQ(fake_.client()
                .GetSubscriber(mojom::OnDeviceFeature::kTest)
                .client()
                ->base_model(),
            OnDeviceBaseModel::kV3NanoGpu);
}

TEST_F(ManifestSolutionFactoryTest,
       ResolvesBaseModelUnwrapsPostprocessedModel) {
  base::test::ScopedFeatureList feature_list{kOnDeviceWebSpeechPolisherModel};

  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("speech_recognition_small_expert_model_component",
                    FakeBaseModelAsset::Content{.weight = 1})
      .AddBaseModel("polisher", FakeBaseModelAsset::Content{.weight = 2})
      .AddPostprocessedModel("postprocessed_speech",
                             "speech_recognition_small_expert_model_component",
                             "polisher")
      .AddUnsafeSolution("test", "postprocessed_speech")
      .Finish();
  fake_.Startup();

  base::test::TestFuture<ModelBrokerClient::CreateSessionResult> session_future;
  fake_.client().CreateSession(mojom::OnDeviceFeature::kTest,
                               SessionConfigParams{},
                               session_future.GetCallback());
  auto session = session_future.Take();
  ASSERT_TRUE(session);
  ASSERT_TRUE(
      fake_.client().GetSubscriber(mojom::OnDeviceFeature::kTest).client());
  EXPECT_EQ(fake_.client()
                .GetSubscriber(mojom::OnDeviceFeature::kTest)
                .client()
                ->base_model(),
            OnDeviceBaseModel::kSpeechRecognitionSmallExpert);
}

TEST_F(ManifestSolutionFactoryTest, CreateDecisionSession) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "laya_en_wint8_component",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {}, 100,
              {proto::BaseModelRecipe::MODEL_INTERFACE_DECISION}))
      .AddUnsafeSolution("laya_en_wint8", "laya_en_wint8_component")
      .Finish();
  fake_.Startup();

  fake_.client().RequestAssetsFor("laya_en_wint8");
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  fake_.client()
      .GetSubscriber("laya_en_wint8")
      .WaitForClient(client_future.GetCallback());
  base::WeakPtr<ModelClient> client = client_future.Take();
  ASSERT_TRUE(client);
  EXPECT_EQ(client->base_model(), OnDeviceBaseModel::kLayaEnWint8);
  EXPECT_TRUE(client->supports_decision_sessions());

  auto query = on_device_model::mojom::DecisionQuery::New();
  auto question = on_device_model::mojom::DecisionQuestion::New();
  question->id = "urgent";
  question->prompt = "Is it urgent?";
  question->type = on_device_model::mojom::DecisionQuestionType::kBoolean;
  question->options.push_back(
      on_device_model::mojom::DecisionOption::New("true", ""));
  question->options.push_back(
      on_device_model::mojom::DecisionOption::New("false", ""));
  query->questions.push_back(std::move(question));

  mojo::Remote<on_device_model::mojom::DecisionSession> decision_session;
  client->solution().CreateDecisionSession(
      std::move(query), decision_session.BindNewPipeAndPassReceiver());

  base::test::TestFuture<std::optional<
      std::vector<on_device_model::mojom::DecisionQuestionResultPtr>>>
      decide_future;
  decision_session->Decide("true", decide_future.GetCallback());
  auto results = decide_future.Take();
  ASSERT_TRUE(results.has_value());
  ASSERT_EQ(results->size(), 1u);
  ASSERT_EQ((*results)[0]->probabilities.size(), 2u);
  EXPECT_FLOAT_EQ((*results)[0]->probabilities[0], 0.8f);
  EXPECT_FLOAT_EQ((*results)[0]->probabilities[1], 0.2f);
}

TEST_F(ManifestSolutionFactoryTest, CreateSessionRejectsDecisionOnlyInterface) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "laya_en_wint8_component",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {}, 100,
              {proto::BaseModelRecipe::MODEL_INTERFACE_DECISION}))
      .AddUnsafeSolution("laya_en_wint8", "laya_en_wint8_component")
      .Finish();
  fake_.Startup();

  fake_.client().RequestAssetsFor("laya_en_wint8");
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  fake_.client()
      .GetSubscriber("laya_en_wint8")
      .WaitForClient(client_future.GetCallback());
  base::WeakPtr<ModelClient> client = client_future.Take();
  ASSERT_TRUE(client);

  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<on_device_model::mojom::Session> session;
  client->solution().CreateSession(
      session.BindNewPipeAndPassReceiver(),
      on_device_model::mojom::SessionParams::New());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Model recipe laya_en_wint8_component_recipe does not support the "
            "language interface");
  session.FlushForTesting();
  EXPECT_FALSE(session.is_connected());
  EXPECT_FALSE(fake_.launcher().is_service_running());
}

TEST_F(ManifestSolutionFactoryTest,
       CreateDecisionSessionRejectsLanguageOnlyInterface) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel(
          "model_A",
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {}, 100,
              {proto::BaseModelRecipe::MODEL_INTERFACE_LANGUAGE}))
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();

  fake_.client().RequestAssetsFor("test");
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  fake_.client().GetSubscriber("test").WaitForClient(
      client_future.GetCallback());
  base::WeakPtr<ModelClient> client = client_future.Take();
  ASSERT_TRUE(client);
  EXPECT_FALSE(client->supports_decision_sessions());

  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<on_device_model::mojom::DecisionSession> decision_session;
  client->solution().CreateDecisionSession(
      on_device_model::mojom::DecisionQuery::New(),
      decision_session.BindNewPipeAndPassReceiver());
  EXPECT_EQ(
      bad_message_observer.WaitForBadMessage(),
      "Model recipe model_A_recipe does not support the decision interface");
  decision_session.FlushForTesting();
  EXPECT_FALSE(decision_session.is_connected());
  EXPECT_FALSE(fake_.launcher().is_service_running());
}

TEST_F(ManifestSolutionFactoryTest,
       CreateDecisionSessionRejectsDefaultEmptyInterfaces) {
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();

  fake_.client().RequestAssetsFor("test");
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  fake_.client().GetSubscriber("test").WaitForClient(
      client_future.GetCallback());
  base::WeakPtr<ModelClient> client = client_future.Take();
  ASSERT_TRUE(client);
  EXPECT_FALSE(client->supports_decision_sessions());

  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<on_device_model::mojom::DecisionSession> decision_session;
  client->solution().CreateDecisionSession(
      on_device_model::mojom::DecisionQuery::New(),
      decision_session.BindNewPipeAndPassReceiver());
  EXPECT_EQ(
      bad_message_observer.WaitForBadMessage(),
      "Model recipe model_A_recipe does not support the decision interface");
  decision_session.FlushForTesting();
  EXPECT_FALSE(decision_session.is_connected());
  EXPECT_FALSE(fake_.launcher().is_service_running());
}

TEST_F(ManifestSolutionFactoryTest, QuarantineBlocksServeAndDownload) {
  base::test::ScopedFeatureList eviction_enabled(kOnDeviceModelEviction);
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A", proto::SolutionConfig{},
                         proto::SolutionRecipe::SERVING_POLICY_QUARANTINED)
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  task_environment_.RunUntilIdle();

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> availability_future;
  fake_.client().CheckAvailability("test", {},
                                   availability_future.GetCallback());
  EXPECT_EQ(
      availability_future.Get(),
      mojom::ModelUnavailableInfo::New(
          mojom::ModelUnavailableReason::kNotSupported,
          mojom::ModelNotSupportedDetailedReason::kFeatureExecutionNotEnabled));
  EXPECT_FALSE(fake_.component_state().IsRegistered("model_A_key"));
}

TEST_F(ManifestSolutionFactoryTest,
       QuarantineRetainsInstalledWeightsWithoutServing) {
  base::test::ScopedFeatureList eviction_enabled(kOnDeviceModelEviction);
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));
  {
    base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
    fake_.client().GetSubscriber("test").WaitForClient(
        client_future.GetCallback());
    EXPECT_TRUE(client_future.Get());
  }

  fake_.SimulateShutdown();
  {
    base::test::ScopedFeatureList quarantine_feature;
    quarantine_feature.InitAndEnableFeatureWithParameters(
        kOnDeviceModelQuarantine, {{"solution_recipe_ids", "test_solution"}});
    fake_.Startup();
    task_environment_.RunUntilIdle();
    task_environment_.FastForwardBy(base::Seconds(2));

    base::test::TestFuture<mojom::ModelUnavailableInfoPtr> availability_future;
    fake_.client().CheckAvailability("test", {},
                                     availability_future.GetCallback());
    EXPECT_EQ(availability_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kNotSupported,
                  mojom::ModelNotSupportedDetailedReason::
                      kFeatureExecutionNotEnabled));
    EXPECT_FALSE(fake_.component_state().WasUninstallRequested("model_A_key"));
    EXPECT_TRUE(fake_.component_state().IsInstalled(
        {"model_A_key", base::Version("1.0.0.0")}));
  }

  fake_.SimulateShutdown();
  fake_.Startup();
  base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
  fake_.client().GetSubscriber("test").WaitForClient(
      client_future.GetCallback());
  EXPECT_TRUE(client_future.Get());
}

TEST_F(ManifestSolutionFactoryTest,
       QuarantineRetainsInstalledWeightsMidSession) {
  base::test::ScopedFeatureList eviction_enabled(kOnDeviceModelEviction);
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));
  {
    base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
    fake_.client().GetSubscriber("test").WaitForClient(
        client_future.GetCallback());
    EXPECT_TRUE(client_future.Get());
  }
  EXPECT_EQ(fake_.component_state().GetRegistrationCount("model_A_key"), 1);

  // A mid-session manifest update marking the solution quarantined must stop
  // serving immediately while keeping installed weights past the uninstall
  // delay.
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A", proto::SolutionConfig{},
                         proto::SolutionRecipe::SERVING_POLICY_QUARANTINED)
      .Finish();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return fake_.client().GetSubscriber("test").unavailable_reason() ==
           mojom::ModelUnavailableReason::kNotSupported;
  }));
  task_environment_.FastForwardBy(base::Seconds(2));

  {
    base::test::TestFuture<mojom::ModelUnavailableInfoPtr> availability_future;
    fake_.client().CheckAvailability("test", {},
                                     availability_future.GetCallback());
    EXPECT_EQ(availability_future.Get(),
              mojom::ModelUnavailableInfo::New(
                  mojom::ModelUnavailableReason::kNotSupported,
                  mojom::ModelNotSupportedDetailedReason::
                      kFeatureExecutionNotEnabled));
  }
  EXPECT_FALSE(fake_.component_state().WasUninstallRequested("model_A_key"));
  EXPECT_TRUE(fake_.component_state().IsInstalled(
      {"model_A_key", base::Version("1.0.0.0")}));

  // Clearing quarantine in a subsequent manifest update resumes serving without
  // re-downloading.
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return static_cast<bool>(fake_.client().GetSubscriber("test").client());
  }));
  {
    base::test::TestFuture<base::WeakPtr<ModelClient>> client_future;
    fake_.client().GetSubscriber("test").WaitForClient(
        client_future.GetCallback());
    EXPECT_TRUE(client_future.Get());
  }
  EXPECT_EQ(fake_.component_state().GetRegistrationCount("model_A_key"), 1);
}

TEST_F(ManifestSolutionFactoryTest,
       QuarantineCleansUpIncompleteDownloadOnRestart) {
  base::test::ScopedFeatureList eviction_enabled(kOnDeviceModelEviction);
  fake_.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));
  EXPECT_FALSE(fake_.component_state().IsInstalled(
      {"model_A_key", base::Version("1.0.0.0")}));

  fake_.SimulateShutdown();
  base::test::ScopedFeatureList quarantine_feature;
  quarantine_feature.InitAndEnableFeatureWithParameters(
      kOnDeviceModelQuarantine, {{"solution_recipe_ids", "test_solution"}});
  fake_.Startup();
  task_environment_.RunUntilIdle();
  task_environment_.FastForwardBy(base::Seconds(2));

  EXPECT_TRUE(fake_.component_state().WaitForUninstall("model_A_key"));
  EXPECT_FALSE(fake_.component_state().IsRegistered(
      {"model_A_key", base::Version("1.0.0.0")}));
  EXPECT_EQ(fake_.component_state().GetRegistrationCount("model_A_key"), 0);
  EXPECT_FALSE(fake_.component_state().IsInstalled(
      {"model_A_key", base::Version("1.0.0.0")}));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> availability_future;
  fake_.client().CheckAvailability("test", {},
                                   availability_future.GetCallback());
  EXPECT_EQ(
      availability_future.Get(),
      mojom::ModelUnavailableInfo::New(
          mojom::ModelUnavailableReason::kNotSupported,
          mojom::ModelNotSupportedDetailedReason::kFeatureExecutionNotEnabled));
}

TEST_F(ManifestSolutionFactoryTest,
       QuarantineCleansUpIncompleteDownloadMidSession) {
  base::test::ScopedFeatureList eviction_enabled(kOnDeviceModelEviction);
  fake_.component_state().SetDownloadScenario(
      TestManifestAssetManagerComponentState::DownloadScenario::kOffline);
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
  fake_.Startup();
  fake_.client().RequestAssetsFor("test");
  EXPECT_TRUE(fake_.component_state().WaitForRegistration(
      {"model_A_key", base::Version("1.0.0.0")}));
  EXPECT_FALSE(fake_.component_state().IsInstalled(
      {"model_A_key", base::Version("1.0.0.0")}));

  // Quarantining the solution mid-session must clean up the incomplete
  // registration instead of letting it keep downloading.
  ScenarioBuilder(fake_.component_state())
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A", proto::SolutionConfig{},
                         proto::SolutionRecipe::SERVING_POLICY_QUARANTINED)
      .Finish();
  task_environment_.RunUntilIdle();
  task_environment_.FastForwardBy(base::Seconds(2));

  EXPECT_TRUE(fake_.component_state().WaitForUninstall("model_A_key"));
  EXPECT_FALSE(fake_.component_state().IsRegistered(
      {"model_A_key", base::Version("1.0.0.0")}));
  EXPECT_EQ(fake_.component_state().GetRegistrationCount("model_A_key"), 1);
  EXPECT_FALSE(fake_.component_state().IsInstalled(
      {"model_A_key", base::Version("1.0.0.0")}));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> availability_future;
  fake_.client().CheckAvailability("test", {},
                                   availability_future.GetCallback());
  EXPECT_EQ(
      availability_future.Get(),
      mojom::ModelUnavailableInfo::New(
          mojom::ModelUnavailableReason::kNotSupported,
          mojom::ModelNotSupportedDetailedReason::kFeatureExecutionNotEnabled));
}

TEST_F(ManifestSolutionFactoryTest, MeteredNetworkEligibilityReasonPrecedence) {
  ManifestBuilder builder;
  builder.Add("base_asset", OnDemandComponent("key_base", "1.0.0.0"));
  builder.Add("adapt_asset", OnDemandComponent("key_adapt", "1.0.0.0"));
  builder.Add(
      "base_recipe",
      BaseModelRecipe(
          FileReference("base_asset", "weights.bin"),
          BaseModelRecipeArgs(
              proto::BaseModelRecipe::BACKEND_TYPE_GPU,
              proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {},
              100)));
  builder.Add("adapt_recipe",
              AdaptationRecipe("base_recipe",
                               FileReference("adapt_asset", "weights.bin")));
  builder.Add(
      "test_solution",
      SolutionRecipe("adapt_recipe", FileReference("manifest", "config.pb")));
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, "test"},
              "test_solution");

  base::expected<Manifest, Manifest::ParseError> manifest = Manifest::Create(
      base::FilePath(), builder.Build(), DeviceCategory::kGpuHighTier);
  ASSERT_TRUE(manifest.has_value());
  UsageTracker usage_tracker(&fake_.local_state());
  ModelBrokerImpl broker_impl(usage_tracker, base::DoNothing(),
                              base::DoNothing());
  on_device_model::ServiceClient service_client(fake_.launcher().LaunchFn());
  OnDeviceModelAccessController access_controller(fake_.local_state());
  PerformanceClassifier performance_classifier(&fake_.local_state(),
                                               service_client.GetSafeRef());
  SolutionStates solution_states(manifest->GetRecipes());
  ManifestSolutionFactory factory(*manifest, solution_states, broker_impl,
                                  usage_tracker, service_client,
                                  access_controller, performance_classifier,
                                  base::DoNothing(), base::DoNothing());

  auto get_eligibility = [&]() {
    return broker_impl.GetSolutionProvider(mojom::OnDeviceFeature::kTest)
        .eligibility();
  };

  // `kMeteredNetwork` takes precedence over `kNoOnDeviceFeatureUsed` (lower
  // precedence) when one required asset is `kNotDownloaded` and another is
  // `kMeteredNetwork`.
  factory.UpdateAssetState(
      "base_asset",
      base::unexpected(
          ManifestSolutionFactory::AssetUnavailableReason::kNotDownloaded));
  factory.UpdateAssetState(
      "adapt_asset",
      base::unexpected(
          ManifestSolutionFactory::AssetUnavailableReason::kMeteredNetwork));
  EXPECT_EQ(get_eligibility(), OnDeviceModelEligibilityReason::kMeteredNetwork);

  // `kInsufficientDiskSpace` (higher precedence) takes precedence over
  // `kMeteredNetwork`.
  factory.UpdateAssetState(
      "base_asset",
      base::unexpected(ManifestSolutionFactory::AssetUnavailableReason::
                           kInsufficientDiskSpace));
  EXPECT_EQ(get_eligibility(),
            OnDeviceModelEligibilityReason::kInsufficientDiskSpace);
}

}  // namespace optimization_guide
