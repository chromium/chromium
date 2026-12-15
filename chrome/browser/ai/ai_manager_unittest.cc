// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/ai_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/current_thread.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ai/ai_language_model.h"
#include "chrome/browser/ai/ai_semantic_embedder_service_launcher.h"
#include "chrome/browser/ai/ai_test_utils.h"
#include "chrome/browser/ai/semantic_embedder_spaces.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/model_execution/optimization_guide_global_state.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/optimization_guide/core/delivery/model_info.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_model_download_progress_manager.h"
#include "components/optimization_guide/core/model_execution/test/mock_on_device_capability.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/passage_embeddings_model_metadata.pb.h"
#include "components/optimization_guide/proto/string_value.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "mojo/public/mojom/base/work_in_progress.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/mojom/download_observer.mojom.h"
#include "services/passage_embeddings/public/mojom/passage_embeddings.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_decision_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_rewriter.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_semantic_embedder.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_summarizer.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_writer.mojom.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/component_updater/ai_embeddings_component_installer.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/test/fake_component_update_service.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#endif

using optimization_guide::MockSession;

using testing::_;
using testing::NiceMock;

namespace {

namespace proto = ::optimization_guide::proto;

class AISemanticEmbedderServiceLauncherForTest
    : public AISemanticEmbedderServiceLauncher {
 public:
  void LaunchService(
      mojo::PendingReceiver<passage_embeddings::mojom::PassageEmbeddingsService>
          receiver) override {
    service_receivers_.push_back(std::move(receiver));
  }

 private:
  std::vector<mojo::PendingReceiver<
      passage_embeddings::mojom::PassageEmbeddingsService>>
      service_receivers_;
};

std::vector<blink::mojom::AILanguageCodePtr> MakeLanguageCodeVector(
    const std::vector<std::string>& languages) {
  std::vector<blink::mojom::AILanguageCodePtr> result;
  for (const auto& language : languages) {
    result.push_back(blink::mojom::AILanguageCode::New(language));
  }
  return result;
}

// Options for CanCreateSemanticEmbedder() and CreateSemanticEmbedder() that
// ask for `embedding_space`.
blink::mojom::AISemanticEmbedderCreateOptionsPtr MakeSemanticEmbedderOptions(
    const std::string& embedding_space =
        semantic_embedder::kEmbeddingGemmaV1Space) {
  return blink::mojom::AISemanticEmbedderCreateOptions::New(embedding_space);
}

class TestCreateSemanticEmbedderClient
    : public blink::mojom::AIManagerCreateSemanticEmbedderClient {
 public:
  TestCreateSemanticEmbedderClient() = default;
  ~TestCreateSemanticEmbedderClient() override = default;

  void OnResult(mojo::PendingRemote<blink::mojom::AISemanticEmbedder> embedder,
                blink::mojom::AISemanticEmbedderInfoPtr info) override {
    info_ = std::move(info);
    future_.SetValue(std::move(embedder));
  }

  void OnError(blink::mojom::AIManagerCreateClientError error) override {
    error_future_.SetValue(error);
  }

  mojo::PendingRemote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  base::test::TestFuture<mojo::PendingRemote<blink::mojom::AISemanticEmbedder>>&
  future() {
    return future_;
  }

  base::test::TestFuture<blink::mojom::AIManagerCreateClientError>&
  error_future() {
    return error_future_;
  }

  // The info delivered with `OnResult()`; null until then.
  const blink::mojom::AISemanticEmbedderInfoPtr& info() const { return info_; }

 private:
  mojo::Receiver<blink::mojom::AIManagerCreateSemanticEmbedderClient> receiver_{
      this};
  base::test::TestFuture<mojo::PendingRemote<blink::mojom::AISemanticEmbedder>>
      future_;
  base::test::TestFuture<blink::mojom::AIManagerCreateClientError>
      error_future_;
  blink::mojom::AISemanticEmbedderInfoPtr info_;
};

class MockDownloadObserver : public on_device_model::mojom::DownloadObserver {
 public:
  MockDownloadObserver() = default;
  ~MockDownloadObserver() override = default;

  MOCK_METHOD(void,
              OnDownloadProgressUpdate,
              (uint64_t downloaded_bytes, uint64_t total_bytes),
              (override));

  mojo::PendingRemote<on_device_model::mojom::DownloadObserver>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

 private:
  mojo::Receiver<on_device_model::mojom::DownloadObserver> receiver_{this};
};

#if !BUILDFLAG(IS_ANDROID)
class MockOnDemandUpdater : public component_updater::OnDemandUpdater {
 public:
  MockOnDemandUpdater() = default;
  ~MockOnDemandUpdater() override = default;

  MOCK_METHOD(void,
              OnDemandUpdate,
              (const std::string&,
               component_updater::OnDemandUpdater::Priority,
               component_updater::Callback),
              (override));
};
#endif

class AIManagerTest : public AITestUtils::AITestBase {
 public:
  AIManagerTest() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kAIPromptAPI, blink::features::kAIWriterAPI,
         blink::features::kAISummarizationAPI, blink::features::kAIRewriterAPI,
         blink::features::kAIProofreadingAPI,
         blink::features::kAIEmbeddingsAPI},
        {});
  }

  void SetUp() override {
    AITestUtils::AITestBase::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(base::WriteFile(temp_dir_.GetPath().AppendASCII("embeddings"),
                                "dummy_embeddings"));
    ASSERT_TRUE(
        base::WriteFile(temp_dir_.GetPath().AppendASCII("sp"), "dummy_sp"));
    launcher_ = std::make_unique<AISemanticEmbedderServiceLauncherForTest>();
    AISemanticEmbedderServiceLauncher::SetForTesting(launcher_.get());
  }

  void TearDown() override {
    ai_manager_.reset();
    AISemanticEmbedderServiceLauncher::SetForTesting(nullptr);
    launcher_.reset();
#if !BUILDFLAG(IS_ANDROID)
    fake_component_updater_ptr_ = nullptr;
    TestingBrowserProcess::GetGlobal()->SetComponentUpdater(nullptr);
#endif
    AITestUtils::AITestBase::TearDown();
    // Delete after `TearDown()` joins `ThreadPool` tasks holding model files.
    ASSERT_TRUE(temp_dir_.Delete());
  }

 protected:
  bool RequiresOnDeviceExecution() const override { return false; }

  optimization_guide::ModelInfo GetTestEmbeddingsModelInfo(
      uint32_t input_window_size = 2048) const {
    optimization_guide::proto::PassageEmbeddingsModelMetadata metadata;
    metadata.set_input_window_size(input_window_size);
    metadata.set_output_size(768);
    return optimization_guide::ModelInfo{
        .model_file_path = temp_dir_.GetPath().AppendASCII("embeddings"),
        .additional_files = {temp_dir_.GetPath().AppendASCII("sp")},
        .version = 1,
        .model_metadata = optimization_guide::AnyWrapProto(metadata),
    };
  }
  proto::SolutionConfig CreateSolution() override {
    proto::OnDeviceModelExecutionFeatureConfig config;
    config.set_feature(proto::ModelExecutionFeature::
                           MODEL_EXECUTION_FEATURE_PROMPT_API);

    proto::SolutionConfig solution_config;
    *solution_config.mutable_feature() = config;
    return solution_config;
  }

#if !BUILDFLAG(IS_ANDROID)
  void SetupBroker() override {
    fake_broker_ = std::make_unique<optimization_guide::FakeManifestBroker>();
    proto::PromptApiFeatureConfig prompt_api_cfg;
    prompt_api_cfg.set_default_use_case("prompt_api");

    proto::WritingAssistanceApiFeatureConfig writer_cfg;
    writer_cfg.set_default_use_case("writing_assistance_api");

    proto::SummarizerFeatureConfig summarizer_cfg;
    summarizer_cfg.set_default_use_case("summarizer_api");

    // Explicit BaseModelRecipeArgs and empty FakeBaseModelAsset::Content are
    // needed: ScenarioBuilder::AddBaseModel(name) defaults to 100 max_tokens
    // and non-empty cache weights (1015, 1016, 1017), which causes
    // FakeOnDeviceModel to emit dummy cache weight response chunks.
    constexpr uint32_t kDefaultMaxTokens = 8096;

    optimization_guide::ScenarioBuilder(fake_broker_->component_state())
        .AddBaseModel(
            "base",
            optimization_guide::BaseModelRecipeArgs(
                proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {},
                kDefaultMaxTokens),
            optimization_guide::FakeBaseModelAsset::Content{}, "1.0.0.0")
        .AddUnsafeSolution("prompt_api", "base", CreateSolution())
        .AddUnsafeSolution("writing_assistance_api", "base", CreateSolution())
        .AddUnsafeSolution("summarizer_api", "base", CreateSolution())
        .AddBaseModel(
            "laya_en_wint8",
            optimization_guide::BaseModelRecipeArgs(
                proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {},
                100, {proto::BaseModelRecipe::MODEL_INTERFACE_DECISION}))
        .AddBaseModel(
            "laya_ml_wint8",
            optimization_guide::BaseModelRecipeArgs(
                proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {},
                100, {proto::BaseModelRecipe::MODEL_INTERFACE_DECISION}))
        .AddUnsafeSolution("laya_en_wint8", "laya_en_wint8")
        .AddUnsafeSolution("laya_ml_wint8", "laya_ml_wint8")
        .SetFeatureConfig("prompt_api",
                          optimization_guide::AnyWrapProto(prompt_api_cfg))
        .SetFeatureConfig("writing_assistance_api",
                          optimization_guide::AnyWrapProto(writer_cfg))
        .SetFeatureConfig("summarizer_api",
                          optimization_guide::AnyWrapProto(summarizer_cfg))
        .Finish();

    fake_broker_->settings().performance_class =
        on_device_model::mojom::PerformanceClass::kHigh;
    fake_broker_->Startup();
  }
#endif

 private:
  base::ScopedTempDir temp_dir_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<AISemanticEmbedderServiceLauncherForTest> launcher_;

#if !BUILDFLAG(IS_ANDROID)
 public:
  void SetupFakeComponentUpdater() {
    auto fake_component_updater =
        std::make_unique<optimization_guide::FakeComponentUpdateService>();
    fake_component_updater_ptr_ = fake_component_updater.get();
    EXPECT_CALL(*fake_component_updater_ptr_, GetOnDemandUpdater())
        .WillRepeatedly(testing::ReturnRef(mock_on_demand_updater_));
    TestingBrowserProcess::GetGlobal()->SetComponentUpdater(
        std::move(fake_component_updater));
  }

 protected:
  NiceMock<MockOnDemandUpdater> mock_on_demand_updater_;
  raw_ptr<optimization_guide::FakeComponentUpdateService>
      fake_component_updater_ptr_;
#endif
};

TEST_F(AIManagerTest, CanCreate) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  // Model is not downloaded until first session is created, so `CanCreate`
  // returns `kDownloadable`.
  // Android hasn't implement other APIs beside CanCreateSummarizer, so only
  // test CanCreateSummarizer.
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateSummarizer(/*options=*/{}, future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
#if !BUILDFLAG(IS_ANDROID)
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateLanguageModel(/*options=*/{}, future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateWriter(/*options=*/{}, future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateRewriter(/*options=*/{}, future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AIManagerTest, CanCreateMeteredNetwork) {
  using blink::mojom::ModelAvailabilityCheckResult;

  auto check_can_create = [](auto fn) {
    base::test::TestFuture<ModelAvailabilityCheckResult> future;
    fn(future.GetCallback());
    return future.Get();
  };

  fake_broker_->component_state().SetConnectionMetered(true);

  EXPECT_EQ(check_can_create([&](auto cb) {
              ai_manager_->CanCreateLanguageModel(/*options=*/{},
                                                  std::move(cb));
            }),
            ModelAvailabilityCheckResult::kUnavailableMeteredNetwork);
  EXPECT_EQ(check_can_create([&](auto cb) {
              ai_manager_->CanCreateSummarizer(/*options=*/{}, std::move(cb));
            }),
            ModelAvailabilityCheckResult::kUnavailableMeteredNetwork);
  EXPECT_EQ(check_can_create([&](auto cb) {
              ai_manager_->CanCreateWriter(/*options=*/{}, std::move(cb));
            }),
            ModelAvailabilityCheckResult::kUnavailableMeteredNetwork);
  EXPECT_EQ(check_can_create([&](auto cb) {
              ai_manager_->CanCreateRewriter(/*options=*/{}, std::move(cb));
            }),
            ModelAvailabilityCheckResult::kUnavailableMeteredNetwork);

  fake_broker_->component_state().SetConnectionMetered(false);

  EXPECT_EQ(check_can_create([&](auto cb) {
              ai_manager_->CanCreateLanguageModel(/*options=*/{},
                                                  std::move(cb));
            }),
            ModelAvailabilityCheckResult::kDownloadable);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AIManagerTest, CanCreateSpeculativeDecodingSamplingOptions) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);

  // Default options should return downloadable.
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateLanguageModel(
        blink::mojom::AILanguageModelCreateOptions::New(),
        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  // Explicit greedy options (top_k = 1, temperature = 0.5) should return
  // downloadable.
  {
    auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
    sampling_params->top_k = 1;
    sampling_params->temperature = 0.5f;

    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_params = std::move(sampling_params);

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateLanguageModel(std::move(options),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  // Non-greedy options (top_k = 2, temperature = 0.5) should also return
  // downloadable.
  {
    auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
    sampling_params->top_k = 2;
    sampling_params->temperature = 0.5f;

    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_params = std::move(sampling_params);

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateLanguageModel(std::move(options),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  // Sampling mode (kMostPredictable) should return downloadable.
  {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_mode =
        blink::mojom::AILanguageModelSamplingMode::kMostPredictable;

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateLanguageModel(std::move(options),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  // Sampling mode (kBalanced) should also return downloadable.
  {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_mode =
        blink::mojom::AILanguageModelSamplingMode::kBalanced;

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateLanguageModel(std::move(options),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
}

TEST_F(AIManagerTest, CanCreateSemanticEmbedderCrashLimit) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{blink::features::kAIEmbeddingsAPI},
      /*disabled_features=*/{});

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->RecordSuccessfulUse();
  service_launcher->controller()->MaybeUpdateModelInfo(
      GetTestEmbeddingsModelInfo());

  // Ensure it's ready.
  EXPECT_TRUE(service_launcher->controller()->IsModelAvailable());

  // Check it is available
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                           future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }

  // Crash 3 times.
  service_launcher->OnServiceDisconnected(false);
  service_launcher->OnServiceDisconnected(false);
  service_launcher->OnServiceDisconnected(false);

  // Check it is unavailable.
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                           future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableTooManyRecentCrashes);
  }

  // Cleanup
  service_launcher->RecordSuccessfulUse();
  service_launcher->controller()->MaybeUpdateModelInfo(std::nullopt);
}

TEST_F(AIManagerTest, CanCreateSemanticEmbedderRejectsUnknownSpace) {
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                           future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateSemanticEmbedder(
        MakeSemanticEmbedderOptions("some-other-space"), future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedEmbeddingSpace);
  }
}

TEST_F(AIManagerTest, CreateSemanticEmbedderRejectsUnknownSpace) {
  mojo::test::BadMessageObserver observer;
  TestCreateSemanticEmbedderClient client;
  GetAIManagerRemote()->CreateSemanticEmbedder(
      client.BindNewPipeAndPassRemote(),
      MakeSemanticEmbedderOptions("some-other-space"),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Unsupported embedding space");
}

// The reply to GetSupportedEmbeddingSpaces().
using SupportedSpaces =
    std::vector<blink::mojom::AISemanticEmbedderSpaceInfoPtr>;

TEST_F(AIManagerTest, GetSupportedEmbeddingSpacesListsServedSpaces) {
  // No model is installed: discovery does not depend on download state.
  ASSERT_FALSE(AISemanticEmbedderServiceLauncher::Get()
                   ->controller()
                   ->IsModelAvailable());

  base::test::TestFuture<SupportedSpaces> future;
  ai_manager_->GetSupportedEmbeddingSpaces(future.GetCallback());
  const SupportedSpaces& spaces = future.Get();
  ASSERT_EQ(spaces.size(), 1u);
  EXPECT_EQ(spaces[0]->embedding_space,
            semantic_embedder::kEmbeddingGemmaV1Space);
  EXPECT_FALSE(spaces[0]->shutdown_date.has_value());
}

TEST_F(AIManagerTest, GetSupportedEmbeddingSpacesIgnoresCrashLimit) {
  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  ASSERT_FALSE(service_launcher->AllowedToLaunch());

  base::test::TestFuture<SupportedSpaces> future;
  ai_manager_->GetSupportedEmbeddingSpaces(future.GetCallback());
  EXPECT_EQ(future.Get().size(), 1u);
}

TEST_F(AIManagerTest,
       GetSupportedEmbeddingSpacesEmptyWhenEnterprisePolicyDisabled) {
  SetBuiltInAIAPIsEnterprisePolicy(false);
  {
    base::test::TestFuture<SupportedSpaces> future;
    ai_manager_->GetSupportedEmbeddingSpaces(future.GetCallback());
    EXPECT_TRUE(future.Get().empty());
  }
  SetBuiltInAIAPIsEnterprisePolicy(true);

  SetGenAILocalEnterprisePolicy(false);
  {
    base::test::TestFuture<SupportedSpaces> future;
    ai_manager_->GetSupportedEmbeddingSpaces(future.GetCallback());
    EXPECT_TRUE(future.Get().empty());
  }
  SetGenAILocalEnterprisePolicy(true);
}

TEST_F(AIManagerTest, GetSupportedEmbeddingSpacesEmptyWhenUserSettingDisabled) {
  SetOnDeviceAiUserSetting(false);
  base::test::TestFuture<SupportedSpaces> future;
  ai_manager_->GetSupportedEmbeddingSpaces(future.GetCallback());
  EXPECT_TRUE(future.Get().empty());
  SetOnDeviceAiUserSetting(true);
}

// Blink answers params() itself in a frame the permissions policy blocks, so
// a call that still arrives is a bad message.
TEST_F(AIManagerTest, GetSupportedEmbeddingSpacesPermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kSemanticEmbedder);
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->GetSupportedEmbeddingSpaces(base::DoNothing());
  EXPECT_EQ(observer.WaitForBadMessage(), "Permissions policy disabled");
}

TEST_F(AIManagerTest, GetSupportedEmbeddingSpacesEmptyWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(blink::features::kAIEmbeddingsAPI);
  base::test::TestFuture<SupportedSpaces> future;
  ai_manager_->GetSupportedEmbeddingSpaces(future.GetCallback());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(AIManagerTest,
       GetSupportedEmbeddingSpacesEmptyWithoutOptimizationGuide) {
  SetupNullOptimizationGuideKeyedService();
  base::test::TestFuture<SupportedSpaces> future;
  ai_manager_->GetSupportedEmbeddingSpaces(future.GetCallback());
  EXPECT_TRUE(future.Get().empty());
}

// Sign-in, lock-screen and System profiles have no
// OptimizationGuideKeyedService.
TEST_F(AIManagerTest, CanCreateSemanticEmbedderWithoutOptimizationGuide) {
  SetupNullOptimizationGuideKeyedService();

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                         future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableServiceNotRunning);
}

TEST_F(AIManagerTest, CreateSemanticEmbedderWithoutOptimizationGuide) {
  SetupNullOptimizationGuideKeyedService();
  // The model is browser-global and installed, so only the missing service can
  // make create() fail.
  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  ASSERT_TRUE(service_launcher->controller()->MaybeUpdateModelInfo(
      GetTestEmbeddingsModelInfo()));

  TestCreateSemanticEmbedderClient client;
  ai_manager_->CreateSemanticEmbedder(client.BindNewPipeAndPassRemote(),
                                      MakeSemanticEmbedderOptions(),
                                      /*monitor=*/mojo::NullRemote());

  ASSERT_TRUE(base::test::RunUntil([&] {
    return client.future().IsReady() || client.error_future().IsReady();
  }));
  ASSERT_TRUE(client.error_future().IsReady());
  EXPECT_EQ(client.error_future().Get(),
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

TEST_F(AIManagerTest, CanCreateSemanticEmbedderPermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kSemanticEmbedder);
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                                  base::DoNothing());
  EXPECT_EQ(observer.WaitForBadMessage(), "Permissions policy disabled");
}

TEST_F(AIManagerTest, CreateSemanticEmbedderPermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kSemanticEmbedder);
  mojo::test::BadMessageObserver observer;
  TestCreateSemanticEmbedderClient client;
  GetAIManagerRemote()->CreateSemanticEmbedder(
      client.BindNewPipeAndPassRemote(), MakeSemanticEmbedderOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
}

// The Semantic Embedder has its own policy, so blocking "language-model" does
// not block it.
TEST_F(AIManagerTest, SemanticEmbedderIgnoresLanguageModelPolicy) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kLanguageModel);
  mojo::test::BadMessageObserver observer;
  mojo::Remote<blink::mojom::AIManager> ai_manager = GetAIManagerRemote();
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                        future.GetCallback());
  ai_manager.FlushForTesting();
  EXPECT_FALSE(observer.got_bad_message());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
}

TEST_F(AIManagerTest, CanCreateFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {},
      {blink::features::kAIPromptAPI,
       blink::features::kAIPromptAPIMultimodalInput,
       blink::features::kAIWriterAPI, blink::features::kAISummarizationAPI,
       blink::features::kAIRewriterAPI, blink::features::kAIProofreadingAPI});

  base::MockCallback<
      base::OnceCallback<void(blink::mojom::ModelAvailabilityCheckResult)>>
      callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled))
      .Times(5);

  ai_manager_->CanCreateLanguageModel(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateWriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateSummarizer(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateRewriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateProofreader(/*options=*/{}, callback.Get());
}

#if !BUILDFLAG(IS_ANDROID)
class TestCreateDecisionModelClient
    : public blink::mojom::AIManagerCreateDecisionModelClient {
 public:
  using Result =
      base::expected<mojo::PendingRemote<blink::mojom::AIDecisionModel>,
                     blink::mojom::AIManagerCreateClientError>;

  mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }
  base::test::TestFuture<Result>& result() { return result_; }
  const blink::mojom::QuotaErrorInfoPtr& quota_error_info() const {
    return quota_error_info_;
  }

  // blink::mojom::AIManagerCreateDecisionModelClient:
  void OnSessionCreated(mojo::PendingRemote<blink::mojom::AIDecisionModel>
                            decision_model) override {
    result_.SetValue(std::move(decision_model));
  }
  void OnError(blink::mojom::AIManagerCreateClientError error,
               blink::mojom::QuotaErrorInfoPtr quota_error_info) override {
    quota_error_info_ = std::move(quota_error_info);
    result_.SetValue(base::unexpected(error));
  }

 private:
  base::test::TestFuture<Result> result_;
  blink::mojom::QuotaErrorInfoPtr quota_error_info_;
  mojo::Receiver<blink::mojom::AIManagerCreateDecisionModelClient> receiver_{
      this};
};

blink::mojom::AIDecisionModelCreateOptionsPtr
MakeBooleanDecisionModelOptions() {
  auto options = blink::mojom::AIDecisionModelCreateOptions::New();
  auto question = blink::mojom::AIDecisionModelQuestion::New();
  question->id = "urgent";
  question->prompt = "Is it urgent?";
  question->type = blink::mojom::AIDecisionModelQuestionType::kBoolean;
  options->questions.push_back(std::move(question));
  return options;
}

// Enables the specified Decisions API backend and any required dependencies.
void EnableDecisionModel(base::test::ScopedFeatureList& feature_list,
                         AIManager::DecisionModelBackend backend) {
  switch (backend) {
    case AIManager::DecisionModelBackend::kEmbeddingGemmaV1:
      feature_list.InitWithFeaturesAndParameters(
          {{blink::features::kAIDecisionModelAPI,
            {{"backend", "embedding_gemma_v1"}}}},
          {});
      return;
    case AIManager::DecisionModelBackend::kLanguageModel:
      feature_list.InitWithFeaturesAndParameters(
          {{blink::features::kAIDecisionModelAPI,
            {{"backend", "language_model"}}},
           {on_device_model::features::kOnDeviceModelForceCpuBackend, {}},
           {optimization_guide::kOptimizationGuideManifestBroker, {}}},
          {});
      return;
    case AIManager::DecisionModelBackend::kLayaEnWint8:
      feature_list.InitAndEnableFeatureWithParameters(
          blink::features::kAIDecisionModelAPI,
          {{"backend", "laya_en_wint8"}});
      return;
    case AIManager::DecisionModelBackend::kLayaMlWint8:
      feature_list.InitAndEnableFeatureWithParameters(
          blink::features::kAIDecisionModelAPI,
          {{"backend", "laya_ml_wint8"}});
      return;
  }
}

TEST_F(AIManagerTest, CanCreateDecisionModel) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(blink::features::kAIDecisionModelAPI);
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(
        blink::mojom::AIDecisionModelCreateOptions::New(),
        future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
  }

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->RecordSuccessfulUse();
  service_launcher->controller()->MaybeUpdateModelInfo(std::nullopt);

  for (AIManager::DecisionModelBackend backend :
       {AIManager::DecisionModelBackend::kEmbeddingGemmaV1,
        AIManager::DecisionModelBackend::kLayaEnWint8,
        AIManager::DecisionModelBackend::kLayaMlWint8,
        AIManager::DecisionModelBackend::kLanguageModel}) {
    SCOPED_TRACE(static_cast<int>(backend));
    base::test::ScopedFeatureList feature_list;
    EnableDecisionModel(feature_list, backend);
    {
      auto options = blink::mojom::AIDecisionModelCreateOptions::New();
      options->expected_input_languages = MakeLanguageCodeVector({"tlh"});
      base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
      ai_manager_->CanCreateDecisionModel(std::move(options),
                                          future.GetCallback());
      EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableUnsupportedLanguage);
    }
    {
      // `availability()` without a schema when model is not yet downloaded.
      base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
      ai_manager_->CanCreateDecisionModel(
          blink::mojom::AIDecisionModelCreateOptions::New(),
          future.GetCallback());
      EXPECT_EQ(future.Get(),
                blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
    }
    {
      base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
      ai_manager_->CanCreateDecisionModel(MakeBooleanDecisionModelOptions(),
                                          future.GetCallback());
      EXPECT_EQ(future.Get(),
                blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
    }
    {
      mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
          client;
      std::ignore = client.InitWithNewPipeAndPassReceiver();
      mojo::test::BadMessageObserver bad_message_observer;
      GetAIManagerRemote()->CreateDecisionModel(
          std::move(client), blink::mojom::AIDecisionModelCreateOptions::New(),
          mojo::NullRemote());
      EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
                "At least one question is required.");
    }
    {
      mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
          client;
      std::ignore = client.InitWithNewPipeAndPassReceiver();
      auto options = blink::mojom::AIDecisionModelCreateOptions::New();
      options->expected_input_languages = MakeLanguageCodeVector({"tlh"});
      mojo::test::BadMessageObserver bad_message_observer;
      GetAIManagerRemote()->CreateDecisionModel(
          std::move(client), std::move(options), mojo::NullRemote());
      EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
                "Unsupported language options");
    }
  }
}

TEST_F(AIManagerTest, CanCreateDecisionModelWithEmbeddingGemmaV1Backend) {
  base::test::ScopedFeatureList feature_list;
  EnableDecisionModel(feature_list,
                      AIManager::DecisionModelBackend::kEmbeddingGemmaV1);

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->RecordSuccessfulUse();
  service_launcher->controller()->MaybeUpdateModelInfo(
      GetTestEmbeddingsModelInfo());
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(
        blink::mojom::AIDecisionModelCreateOptions::New(),
        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }

  // Creating when the embedder model is ready invokes
  // `OnDecisionModelEmbedderReady` and registers the session object.
  {
    TestCreateDecisionModelClient client;
    GetAIManagerRemote()->CreateDecisionModel(client.BindNewPipeAndPassRemote(),
                                              MakeBooleanDecisionModelOptions(),
                                              mojo::NullRemote());
    GetAIManagerRemote().FlushForTesting();
    EXPECT_EQ(GetAIManagerContextBoundObjectSetSize(), 1u);
  }

  // Consecutive service crashes disable launching.
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(
        blink::mojom::AIDecisionModelCreateOptions::New(),
        future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableTooManyRecentCrashes);
  }
  {
    TestCreateDecisionModelClient client;
    GetAIManagerRemote()->CreateDecisionModel(client.BindNewPipeAndPassRemote(),
                                              MakeBooleanDecisionModelOptions(),
                                              mojo::NullRemote());
    EXPECT_EQ(
        client.result().Take(),
        base::unexpected(
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession));
  }
  service_launcher->RecordSuccessfulUse();
  service_launcher->controller()->MaybeUpdateModelInfo(std::nullopt);
}

TEST_F(AIManagerTest, CanCreateDecisionModelWithLayaBackend) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  for (const char* variant : {"laya_en_wint8", "laya_ml_wint8"}) {
    base::test::ScopedFeatureList variant_feature_list;
    variant_feature_list.InitAndEnableFeatureWithParameters(
        blink::features::kAIDecisionModelAPI, {{"backend", variant}});

    std::string component_key = std::string(variant) + "_key";
    EXPECT_FALSE(fake_broker_->component_state().IsRegistered(component_key));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult>
        before_future;
    ai_manager_->CanCreateDecisionModel(MakeBooleanDecisionModelOptions(),
                                        before_future.GetCallback());
    EXPECT_EQ(before_future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);

    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client;
    std::ignore = client.InitWithNewPipeAndPassReceiver();
    ai_manager_->CreateDecisionModel(std::move(client),
                                     MakeBooleanDecisionModelOptions(),
                                     mojo::NullRemote());

    EXPECT_TRUE(base::test::RunUntil([&]() {
      base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult>
          after_future;
      ai_manager_->CanCreateDecisionModel(MakeBooleanDecisionModelOptions(),
                                          after_future.GetCallback());
      return after_future.Get() ==
             blink::mojom::ModelAvailabilityCheckResult::kAvailable;
    }));
    EXPECT_TRUE(fake_broker_->component_state().IsRegistered(component_key));

    // A fresh AIManager without an active subscription also reports available.
    ai_manager_.reset();
    ai_manager_ = std::make_unique<AIManager>(main_rfh()->GetBrowserContext(),
                                              main_rfh());
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult>
        fresh_future;
    ai_manager_->CanCreateDecisionModel(MakeBooleanDecisionModelOptions(),
                                        fresh_future.GetCallback());
    EXPECT_EQ(fresh_future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
}

TEST_F(AIManagerTest, CreateDecisionModelWithLayaBackend) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  for (AIManager::DecisionModelBackend backend :
       {AIManager::DecisionModelBackend::kLayaEnWint8,
        AIManager::DecisionModelBackend::kLayaMlWint8}) {
    base::test::ScopedFeatureList feature_list;
    EnableDecisionModel(feature_list, backend);

    TestCreateDecisionModelClient client;
    GetAIManagerRemote()->CreateDecisionModel(client.BindNewPipeAndPassRemote(),
                                              MakeBooleanDecisionModelOptions(),
                                              /*monitor=*/mojo::NullRemote());
    auto created = client.result().Take();
    ASSERT_TRUE(created.has_value());
    mojo::Remote<blink::mojom::AIDecisionModel> decision_model(
        std::move(created).value());

    base::test::TestFuture<
        base::expected<blink::mojom::AIDecisionModelResultPtr,
                       blink::mojom::AIDecisionModelDecideErrorPtr>>
        decided;
    decision_model->Decide("This is true.", decided.GetCallback());
    auto result = decided.Take();
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result.value()->decisions.size(), 1u);
    const auto& decision = result.value()->decisions[0];
    EXPECT_EQ(decision->question_id, "urgent");
    EXPECT_EQ(decision->top_label, "true");
    // FakeDecisionModel gives 0.8 to matching option labels ("true") and 0.2
    // to non-matching options ("false").
    ASSERT_EQ(decision->probabilities.size(), 2u);
    EXPECT_FLOAT_EQ(decision->probabilities[0]->probability, 0.8f);
    EXPECT_FLOAT_EQ(decision->probabilities[1]->probability, 0.2f);
  }
}

TEST_F(AIManagerTest, LayaBackendRejectsMoreThanMaxOptions) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::ScopedFeatureList feature_list;
  EnableDecisionModel(feature_list,
                      AIManager::DecisionModelBackend::kLayaEnWint8);

  auto make_choice_options = [](size_t num_options) {
    auto options = blink::mojom::AIDecisionModelCreateOptions::New();
    auto question = blink::mojom::AIDecisionModelQuestion::New();
    question->id = "choice";
    question->prompt = "Pick one";
    question->type = blink::mojom::AIDecisionModelQuestionType::kChoice;
    for (size_t i = 0; i < num_options; ++i) {
      question->options.push_back(blink::mojom::AIDecisionModelOption::New(
          "opt_" + base::NumberToString(i), std::nullopt));
    }
    options->questions.push_back(std::move(question));
    return options;
  };

  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(make_choice_options(16),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(make_choice_options(17),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kUnavailableUnknown);
  }
  {
    TestCreateDecisionModelClient client;
    GetAIManagerRemote()->CreateDecisionModel(client.BindNewPipeAndPassRemote(),
                                              make_choice_options(17),
                                              /*monitor=*/mojo::NullRemote());
    auto created = client.result().Take();
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error(),
              blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
    ASSERT_TRUE(client.quota_error_info());
    EXPECT_EQ(client.quota_error_info()->requested, 17u);
    EXPECT_EQ(client.quota_error_info()->quota, 16u);
  }
}

// Serves a Laya model recipe that lacks `MODEL_INTERFACE_DECISION`.
class AIManagerLayaWithoutDecisionInterfaceTest : public AIManagerTest {
 protected:
  bool RequiresOnDeviceExecution() const override { return true; }

  void SetupBroker() override {
    fake_broker_ = std::make_unique<optimization_guide::FakeManifestBroker>();
    optimization_guide::ScenarioBuilder(fake_broker_->component_state())
        .AddBaseModel("laya_en_wint8")
        .AddUnsafeSolution("laya_en_wint8", "laya_en_wint8")
        .Finish();
    fake_broker_->settings().performance_class =
        on_device_model::mojom::PerformanceClass::kHigh;
    fake_broker_->Startup();
  }
};

TEST_F(AIManagerLayaWithoutDecisionInterfaceTest,
       CreateFailsAndReportsUnavailable) {
  base::test::ScopedFeatureList feature_list;
  EnableDecisionModel(feature_list,
                      AIManager::DecisionModelBackend::kLayaEnWint8);

  TestCreateDecisionModelClient client;
  GetAIManagerRemote()->CreateDecisionModel(client.BindNewPipeAndPassRemote(),
                                            MakeBooleanDecisionModelOptions(),
                                            /*monitor=*/mojo::NullRemote());
  auto created = client.result().Take();
  ASSERT_FALSE(created.has_value());
  EXPECT_EQ(created.error(),
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
  EXPECT_EQ(GetAIManagerContextBoundObjectSetSize(), 0u);

  // The downloaded model is reported as unavailable, not as available.
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateDecisionModel(MakeBooleanDecisionModelOptions(),
                                      future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kUnavailableUnknown);

  // A fresh AIManager without an active subscription also reports unavailable.
  ai_manager_.reset();
  ai_manager_ =
      std::make_unique<AIManager>(main_rfh()->GetBrowserContext(), main_rfh());
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult>
      fresh_future;
  ai_manager_->CanCreateDecisionModel(MakeBooleanDecisionModelOptions(),
                                      fresh_future.GetCallback());
  EXPECT_EQ(fresh_future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kUnavailableUnknown);
}

TEST_F(AIManagerTest, CanCreateDecisionModelWithLanguageModelBackend) {
  // Without `kOnDeviceModelForceCpuBackend` and
  // `kOptimizationGuideManifestBroker`, the language model backend is
  // unavailable.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{blink::features::kAIDecisionModelAPI, {{"backend", "language_model"}}}},
      {});
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(
        blink::mojom::AIDecisionModelCreateOptions::New(),
        future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
  }
  {
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client;
    std::ignore = client.InitWithNewPipeAndPassReceiver();
    mojo::test::BadMessageObserver bad_message_observer;
    GetAIManagerRemote()->CreateDecisionModel(std::move(client),
                                              MakeBooleanDecisionModelOptions(),
                                              mojo::NullRemote());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Decisions API backend unavailable");
  }
}

TEST_F(AIManagerTest, CreateDecisionModelWithLanguageModelBackend) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::ScopedFeatureList feature_list;
  EnableDecisionModel(feature_list,
                      AIManager::DecisionModelBackend::kLanguageModel);

  TestCreateDecisionModelClient client;
  GetAIManagerRemote()->CreateDecisionModel(client.BindNewPipeAndPassRemote(),
                                            MakeBooleanDecisionModelOptions(),
                                            /*monitor=*/mojo::NullRemote());
  auto created = client.result().Take();
  ASSERT_TRUE(created.has_value());
  mojo::Remote<blink::mojom::AIDecisionModel> decision_model(
      std::move(created).value());

  base::test::TestFuture<
      base::expected<blink::mojom::AIDecisionModelResultPtr,
                     blink::mojom::AIDecisionModelDecideErrorPtr>>
      decided;
  decision_model->Decide("The checkout page crashes.", decided.GetCallback());
  auto result = decided.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result.value()->decisions.size(), 1u);
  const auto& decision = result.value()->decisions[0];
  EXPECT_EQ(decision->question_id, "urgent");
  // The fake service scores every option 0.5.
  ASSERT_EQ(decision->probabilities.size(), 2u);
  EXPECT_FLOAT_EQ(decision->probabilities[0]->probability, 0.5f);
  EXPECT_FLOAT_EQ(decision->probabilities[1]->probability, 0.5f);
}

TEST_F(AIManagerTest, CreateDecisionModelForwardsQuotaErrorInfo) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::ScopedFeatureList feature_list;
  EnableDecisionModel(feature_list,
                      AIManager::DecisionModelBackend::kLanguageModel);
  // Every prompt is too large for the model.
  constexpr uint32_t kPromptSize = 100000;
  SetSizeInTokens(kPromptSize);

  TestCreateDecisionModelClient client;
  GetAIManagerRemote()->CreateDecisionModel(client.BindNewPipeAndPassRemote(),
                                            MakeBooleanDecisionModelOptions(),
                                            /*monitor=*/mojo::NullRemote());
  auto created = client.result().Take();
  ASSERT_FALSE(created.has_value());
  EXPECT_EQ(created.error(),
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  ASSERT_TRUE(client.quota_error_info());
  // The prompt plus at least one token of input.
  EXPECT_EQ(client.quota_error_info()->requested, kPromptSize + 1);
  EXPECT_LT(client.quota_error_info()->quota, kPromptSize);
}

TEST_F(AIManagerTest, CreateDecisionModelWithExplicitBackendOption) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  base::test::ScopedFeatureList feature_list;
  // Enable Decisions API and requirements for both backends.
  feature_list.InitWithFeaturesAndParameters(
      {{blink::features::kAIDecisionModelAPI, {}},
       {on_device_model::features::kOnDeviceModelForceCpuBackend, {}},
       {optimization_guide::kOptimizationGuideManifestBroker, {}}},
      {});

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->RecordSuccessfulUse();
  service_launcher->controller()->MaybeUpdateModelInfo(
      GetTestEmbeddingsModelInfo());

  // Verify availability defaults to the first enabled backend and can be
  // checked per backend.
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(
        blink::mojom::AIDecisionModelCreateOptions::New(),
        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
  {
    base::test::ScopedFeatureList reversed_list;
    reversed_list.InitWithFeaturesAndParameters(
        {{blink::features::kAIDecisionModelAPI,
          {{"backend", "language_model,embedding_gemma_v1"}}},
         {on_device_model::features::kOnDeviceModelForceCpuBackend, {}},
         {optimization_guide::kOptimizationGuideManifestBroker, {}}},
        {});
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(
        blink::mojom::AIDecisionModelCreateOptions::New(),
        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
  {
    auto options = blink::mojom::AIDecisionModelCreateOptions::New();
    options->backend = AIManager::DecisionModelBackend::kLanguageModel;
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(std::move(options),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }
  {
    auto options = blink::mojom::AIDecisionModelCreateOptions::New();
    options->backend = AIManager::DecisionModelBackend::kEmbeddingGemmaV1;
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateDecisionModel(std::move(options),
                                        future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }

  // Create both backends side by side on a single AIManager instance.
  TestCreateDecisionModelClient lm_client;
  auto lm_options = MakeBooleanDecisionModelOptions();
  lm_options->backend = AIManager::DecisionModelBackend::kLanguageModel;
  GetAIManagerRemote()->CreateDecisionModel(
      lm_client.BindNewPipeAndPassRemote(), std::move(lm_options),
      mojo::NullRemote());
  auto lm_created = lm_client.result().Take();
  ASSERT_TRUE(lm_created.has_value());
  mojo::Remote<blink::mojom::AIDecisionModel> lm_decision_model(
      std::move(lm_created.value()));

  TestCreateDecisionModelClient eg_client;
  auto eg_options = MakeBooleanDecisionModelOptions();
  eg_options->backend = AIManager::DecisionModelBackend::kEmbeddingGemmaV1;
  GetAIManagerRemote()->CreateDecisionModel(
      eg_client.BindNewPipeAndPassRemote(), std::move(eg_options),
      mojo::NullRemote());
  GetAIManagerRemote().FlushForTesting();

  EXPECT_EQ(GetAIManagerContextBoundObjectSetSize(), 2u);
}

TEST_F(AIManagerTest, DecisionModelRejectsDisabledBackendOption) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  for (bool enable_embedding_gemma_v1 : {true, false}) {
    SCOPED_TRACE(enable_embedding_gemma_v1);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{blink::features::kAIDecisionModelAPI,
          {{"backend", enable_embedding_gemma_v1 ? "embedding_gemma_v1"
                                                 : "language_model"}}},
         {on_device_model::features::kOnDeviceModelForceCpuBackend, {}},
         {optimization_guide::kOptimizationGuideManifestBroker, {}}},
        {});
    const auto enabled =
        enable_embedding_gemma_v1
            ? AIManager::DecisionModelBackend::kEmbeddingGemmaV1
            : AIManager::DecisionModelBackend::kLanguageModel;
    const auto disabled =
        enable_embedding_gemma_v1
            ? AIManager::DecisionModelBackend::kLanguageModel
            : AIManager::DecisionModelBackend::kEmbeddingGemmaV1;

    for (auto backend : {enabled, disabled}) {
      auto options = blink::mojom::AIDecisionModelCreateOptions::New();
      options->backend = backend;
      base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
      ai_manager_->CanCreateDecisionModel(std::move(options),
                                          future.GetCallback());
      EXPECT_EQ(future.Get(),
                backend == enabled
                    ? blink::mojom::ModelAvailabilityCheckResult::kDownloadable
                    : blink::mojom::ModelAvailabilityCheckResult::
                          kUnavailableFeatureNotEnabled);
    }

    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client;
    std::ignore = client.InitWithNewPipeAndPassReceiver();
    auto options = MakeBooleanDecisionModelOptions();
    options->backend = disabled;
    mojo::test::BadMessageObserver bad_message_observer;
    GetAIManagerRemote()->CreateDecisionModel(
        std::move(client), std::move(options), mojo::NullRemote());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Decisions API backend unavailable");
  }
}
#else
TEST_F(AIManagerTest, CanCreateDecisionModelUnavailableOnAndroid) {
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateDecisionModel(
      blink::mojom::AIDecisionModelCreateOptions::New(), future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableFeatureNotEnabled);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AIManagerTest, CanCreateEnterprisePolicyDisabled) {
  SetBuiltInAIAPIsEnterprisePolicy(false);
  base::MockCallback<
      base::OnceCallback<void(blink::mojom::ModelAvailabilityCheckResult)>>
      callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableEnterprisePolicyDisabled))
      .Times(6);

  ai_manager_->CanCreateLanguageModel(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateWriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateSummarizer(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateRewriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateProofreader(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                         callback.Get());
  SetBuiltInAIAPIsEnterprisePolicy(true);
}

TEST_F(AIManagerTest, CanCreateLocalStateEnterprisePolicyDisabled) {
  SetGenAILocalEnterprisePolicy(false);
  base::MockCallback<
      base::OnceCallback<void(blink::mojom::ModelAvailabilityCheckResult)>>
      callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableEnterprisePolicyDisabled))
      .Times(6);

  ai_manager_->CanCreateLanguageModel(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateWriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateSummarizer(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateRewriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateProofreader(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                         callback.Get());
  SetGenAILocalEnterprisePolicy(true);
}

TEST_F(AIManagerTest, CanCreateLocalStateUserSettingsDisabled) {
  SetOnDeviceAiUserSetting(false);
  auto* tester = content::RenderFrameHostTester::For(main_rfh());
  const size_t baseline_count = tester->GetConsoleMessages().size();

  base::MockCallback<
      base::OnceCallback<void(blink::mojom::ModelAvailabilityCheckResult)>>
      callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled))
      .Times(6);

  ai_manager_->CanCreateLanguageModel(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateWriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateSummarizer(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateRewriter(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateProofreader(/*options=*/{}, callback.Get());
  ai_manager_->CanCreateSemanticEmbedder(MakeSemanticEmbedderOptions(),
                                         callback.Get());

  const auto& messages = tester->GetConsoleMessages();
  ASSERT_EQ(messages.size(), baseline_count + 1);
  EXPECT_EQ(messages.back(),
            "On-device AI is disabled in Chrome settings. To use Built-In AI "
            "APIs, enable \"On-device AI\" in chrome://settings/ai.");

  SetOnDeviceAiUserSetting(true);
}

TEST_F(AIManagerTest,
       DoesNotLogSettingsDisabledWarningForOtherUnavailabilityReasons) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  auto* tester = content::RenderFrameHostTester::For(main_rfh());
  const size_t baseline_count = tester->GetConsoleMessages().size();

  // 1. When the user setting is enabled, no warning is logged.
  SetOnDeviceAiUserSetting(true);
  {
    auto options = blink::mojom::AISummarizerCreateOptions::New();
    options->output_language = blink::mojom::AILanguageCode::New("en");
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateSummarizer(std::move(options), future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
    EXPECT_EQ(tester->GetConsoleMessages().size(), baseline_count);
  }

  // 2. When blocked by enterprise policy or feature flag (even if the user
  // setting is also false), the user-setting warning is not logged.
  SetOnDeviceAiUserSetting(false);
  SetBuiltInAIAPIsEnterprisePolicy(false);
  {
    base::MockCallback<
        base::OnceCallback<void(blink::mojom::ModelAvailabilityCheckResult)>>
        callback;
    EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableEnterprisePolicyDisabled))
        .Times(2);
    ai_manager_->CanCreateLanguageModel(/*options=*/{}, callback.Get());
    ai_manager_->CanCreateSummarizer(/*options=*/{}, callback.Get());
    EXPECT_EQ(tester->GetConsoleMessages().size(), baseline_count);
  }
  SetBuiltInAIAPIsEnterprisePolicy(true);

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {}, {blink::features::kAIPromptAPI,
             blink::features::kAIPromptAPIMultimodalInput,
             blink::features::kAISummarizationAPI});
    base::MockCallback<
        base::OnceCallback<void(blink::mojom::ModelAvailabilityCheckResult)>>
        callback;
    EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableFeatureNotEnabled))
        .Times(2);
    ai_manager_->CanCreateLanguageModel(/*options=*/{}, callback.Get());
    ai_manager_->CanCreateSummarizer(/*options=*/{}, callback.Get());
    EXPECT_EQ(tester->GetConsoleMessages().size(), baseline_count);
  }

  SetOnDeviceAiUserSetting(true);
}

// Test CheckAndFixLanguages templates for LanguageModel.
TEST_F(AIManagerTest, CheckAndFixLanguagesLanguageModel) {
  base::flat_set<std::string> enabled = {"en", "es", "ja"};
  auto make_expected = [](const base::flat_set<std::string>& languages) {
    auto expected = blink::mojom::AILanguageModelExpected::New();
    expected->languages.emplace();
    for (const auto& language : languages) {
      expected->languages->push_back(
          blink::mojom::AILanguageCode::New(language));
    }
    return expected;
  };

  auto make_options = [&](const base::flat_set<std::string>& inputs,
                          const base::flat_set<std::string>& outputs) {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(make_expected(inputs));
    options->expected_outputs.emplace();
    options->expected_outputs->push_back(make_expected(outputs));
    return options;
  };

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({"en", "es-MX"}, {});
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({}, {"en-UK", "es-SP", "ja-JP"});
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({"en", "fr"}, {});
  EXPECT_FALSE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({"en"}, {"hi"});
  EXPECT_FALSE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
}

// Test CheckAndFixLanguages templates for Summarizer, Writer, and Rewriter.
TEST_F(AIManagerTest, CheckAndFixLanguagesWritingAssistance) {
  base::flat_set<std::string> enabled = {"en", "es", "ja"};
  auto make_options = [](const std::vector<std::string>& input,
                         const std::vector<std::string>& context,
                         const std::string& output) {
    auto options = blink::mojom::AISummarizerCreateOptions::New();
    options->expected_input_languages = MakeLanguageCodeVector(input);
    options->expected_context_languages = MakeLanguageCodeVector(context);
    options->output_language = blink::mojom::AILanguageCode::New(output);
    return options;
  };

  auto options = blink::mojom::AISummarizerCreateOptions::New();
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({}, {}, "");
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  EXPECT_TRUE(options->output_language->code.empty());
  options = make_options({"en", "es-MX"}, {"ja"}, "en-US");
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({"en-UK", "en-US"}, {"en"}, "");
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  EXPECT_EQ(options->output_language->code, "en-UK");
  options = make_options({"en", "fr"}, {}, "hi");
  EXPECT_FALSE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
}

// Test CheckAndFixLanguages templates for Proofreader.
TEST_F(AIManagerTest, CheckAndFixLanguagesProofreader) {
  base::flat_set<std::string> enabled = {"en", "es", "ja"};
  auto make_options = [](const std::vector<std::string>& input,
                         const std::string& correction_explanation) {
    auto options = blink::mojom::AIProofreaderCreateOptions::New();
    options->expected_input_languages = MakeLanguageCodeVector(input);
    options->correction_explanation_language =
        blink::mojom::AILanguageCode::New(correction_explanation);
    return options;
  };

  auto options = blink::mojom::AIProofreaderCreateOptions::New();
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({}, "");
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  EXPECT_TRUE(options->correction_explanation_language->code.empty());
  options = make_options({"en", "es-MX", "ja"}, "en-US");
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  options = make_options({"en-UK", "en-US", "en"}, "");
  EXPECT_TRUE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
  EXPECT_EQ(options->correction_explanation_language->code, "en-UK");
  options = make_options({"en", "fr"}, "hi");
  EXPECT_FALSE(
      ai_manager_->CheckAndFixLanguages(options, "API", enabled, enabled));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AIManagerTest, CreateSemanticEmbedderWaitsForModel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{blink::features::kAIEmbeddingsAPI},
      /*disabled_features=*/{});

  SetupFakeComponentUpdater();

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->RecordSuccessfulUse();

  // Model is not yet available.
  EXPECT_FALSE(service_launcher->controller()->IsModelAvailable());

  TestCreateSemanticEmbedderClient client;
  MockDownloadObserver monitor;

  ai_manager_->CreateSemanticEmbedder(client.BindNewPipeAndPassRemote(),
                                      MakeSemanticEmbedderOptions(),
                                      monitor.BindNewPipeAndPassRemote());

  // Wait a bit and verify it hasn't resolved.
  task_environment()->RunUntilIdle();  // nocheck
  EXPECT_FALSE(client.future().IsReady());

  // Now provide the model.
  service_launcher->controller()->MaybeUpdateModelInfo(
      GetTestEmbeddingsModelInfo());

  // It should now be resolved, reporting the model's input window.
  EXPECT_TRUE(client.future().Wait());
  ASSERT_TRUE(client.info());
  EXPECT_EQ(client.info()->max_input_tokens, 2048u);
}

TEST_F(AIManagerTest, CreateSemanticEmbedderReportsInputWindow) {
  // The model is already available: the direct creation path.
  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->controller()->MaybeUpdateModelInfo(
      GetTestEmbeddingsModelInfo(512));
  ASSERT_TRUE(service_launcher->controller()->IsModelAvailable());

  TestCreateSemanticEmbedderClient client;
  ai_manager_->CreateSemanticEmbedder(client.BindNewPipeAndPassRemote(),
                                      MakeSemanticEmbedderOptions(),
                                      mojo::NullRemote());

  EXPECT_TRUE(client.future().Wait());
  ASSERT_TRUE(client.info());
  EXPECT_EQ(client.info()->max_input_tokens, 512u);
}

TEST_F(AIManagerTest, CreateSemanticEmbedderDownloadProgress) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      optimization_guide::features::kAIModelUnloadableProgress);

  SetupFakeComponentUpdater();

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  service_launcher->RecordSuccessfulUse();

  TestCreateSemanticEmbedderClient client;
  MockDownloadObserver monitor;

  EXPECT_CALL(monitor,
              OnDownloadProgressUpdate(
                  0, optimization_guide::kNormalizedDownloadProgressMax));
  // 500 out of 1000 bytes corresponds to 50% progress, and 50% of
  // optimization_guide::kNormalizedDownloadProgressMax (65536) equals 32768.
  EXPECT_CALL(monitor,
              OnDownloadProgressUpdate(
                  32768, optimization_guide::kNormalizedDownloadProgressMax));
  EXPECT_CALL(monitor, OnDownloadProgressUpdate(
                           optimization_guide::kNormalizedDownloadProgressMax,
                           optimization_guide::kNormalizedDownloadProgressMax));

  ai_manager_->CreateSemanticEmbedder(client.BindNewPipeAndPassRemote(),
                                      MakeSemanticEmbedderOptions(),
                                      monitor.BindNewPipeAndPassRemote());

  task_environment()->RunUntilIdle();  // nocheck
  EXPECT_FALSE(client.future().IsReady());

  optimization_guide::FakeComponent component(
      component_updater::GetAIEmbeddingsComponentId(), /*total_bytes=*/1000);

  fake_component_updater_ptr_->SendUpdate(component.CreateUpdateItem(
      update_client::ComponentState::kDownloading, 0));
  task_environment()->FastForwardBy(base::Milliseconds(51));

  fake_component_updater_ptr_->SendUpdate(component.CreateUpdateItem(
      update_client::ComponentState::kDownloading, 500));
  task_environment()->FastForwardBy(base::Milliseconds(51));

  fake_component_updater_ptr_->SendUpdate(component.CreateUpdateItem(
      update_client::ComponentState::kDownloading, 1000));
  task_environment()->FastForwardBy(base::Milliseconds(51));

  service_launcher->controller()->MaybeUpdateModelInfo(
      GetTestEmbeddingsModelInfo());

  EXPECT_TRUE(client.future().Wait());
}

TEST_F(AIManagerTest, CreateSemanticEmbedderCrashLimit) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{blink::features::kAIEmbeddingsAPI},
      /*disabled_features=*/{});

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();

  // Simulate consecutive crashes.
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);
  service_launcher->OnServiceDisconnected(/*is_idle=*/false);

  EXPECT_FALSE(service_launcher->AllowedToLaunch());

  TestCreateSemanticEmbedderClient client;
  MockDownloadObserver monitor;

  ai_manager_->CreateSemanticEmbedder(client.BindNewPipeAndPassRemote(),
                                      MakeSemanticEmbedderOptions(),
                                      monitor.BindNewPipeAndPassRemote());

  EXPECT_TRUE(client.error_future().Wait());
  EXPECT_EQ(client.error_future().Get(),
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

TEST_F(AIManagerTest, CreateSemanticEmbedderComponentUpdateFailed) {
  SetupFakeComponentUpdater();

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();

  // Model is not yet available.
  EXPECT_FALSE(service_launcher->controller()->IsModelAvailable());

  TestCreateSemanticEmbedderClient client;
  MockDownloadObserver monitor;

  // Expect OnDemandUpdate and capture the callback.
  component_updater::Callback on_demand_callback;
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(
                  component_updater::GetAIEmbeddingsComponentId(),
                  component_updater::OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce(
          [&on_demand_callback](const std::string&,
                                component_updater::OnDemandUpdater::Priority,
                                component_updater::Callback callback) {
            on_demand_callback = std::move(callback);
          });

  ai_manager_->CreateSemanticEmbedder(client.BindNewPipeAndPassRemote(),
                                      MakeSemanticEmbedderOptions(),
                                      monitor.BindNewPipeAndPassRemote());

  task_environment()->RunUntilIdle();  // nocheck
  EXPECT_FALSE(client.future().IsReady());
  EXPECT_FALSE(client.error_future().IsReady());

  // Now execute the callback with an error.
  ASSERT_FALSE(on_demand_callback.is_null());
  std::move(on_demand_callback).Run(update_client::Error::SERVICE_ERROR);

  // It should now be failed and client should receive OnError.
  EXPECT_TRUE(client.error_future().Wait());
  EXPECT_EQ(client.error_future().Get(),
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
