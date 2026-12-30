// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/model_broker_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/broker_init.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/proto/common_types.pb.h"
#include "components/optimization_guide/proto/model_quality_metadata.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/prefs/testing_pref_service.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

class FakeBrokerSolution final : public ModelBrokerImpl::Solution {
 public:
  FakeBrokerSolution() = default;
  explicit FakeBrokerSolution(Id id) : ModelBrokerImpl::Solution(id) {}
  ~FakeBrokerSolution() override = default;

  base::WeakPtr<FakeBrokerSolution> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void set_valid(bool valid) { is_valid_ = valid; }

  bool IsValid() const override { return is_valid_; }
  mojom::ModelSolutionConfigPtr MakeConfig() const override {
    auto config = mojom::ModelSolutionConfig::New();
    config->feature_config = mojo_base::ProtoWrapper(SimpleTestFeatureConfig());
    config->model_versions =
        mojo_base::ProtoWrapper(proto::OnDeviceModelVersions{});
    return config;
  }
  on_device_model::Capabilities GetCapabilities() const override { return {}; }

  void CreateSession(
      mojo::PendingReceiver<on_device_model::mojom::Session> pending,
      on_device_model::mojom::SessionParamsPtr params) override {}
  void CreateDecisionSession(
      on_device_model::mojom::DecisionQueryPtr query,
      mojo::PendingReceiver<on_device_model::mojom::DecisionSession> pending)
      override {}
  void ReportHealthyCompletion() override {}

 private:
  bool is_valid_ = true;
  base::WeakPtrFactory<FakeBrokerSolution> weak_ptr_factory_{this};
};

class ModelBrokerImplTest : public testing::Test {
 protected:
  ModelBrokerImplTest() {
    mojo::PendingRemote<mojom::ModelSubscriber> pending_subscriber;
    subscriber_ = std::make_unique<ModelSubscriber>(
        pending_subscriber.InitWithNewPipeAndPassReceiver());
    provider_.AddSubscriber(std::move(pending_subscriber),
                            on_device_model::Capabilities());
  }

  base::WeakPtr<FakeBrokerSolution> UpdateDefaultSolution() {
    auto solution = std::make_unique<FakeBrokerSolution>();
    base::WeakPtr<FakeBrokerSolution> weak_solution = solution->GetWeakPtr();
    provider_.Update(std::move(solution));
    return weak_solution;
  }

  base::WeakPtr<FakeBrokerSolution> UpdateSolution(
      ModelBrokerImpl::Solution::Id id) {
    auto solution = std::make_unique<FakeBrokerSolution>(id);
    base::WeakPtr<FakeBrokerSolution> weak_solution = solution->GetWeakPtr();
    provider_.Update(std::move(solution));
    return weak_solution;
  }

  std::unique_ptr<OnDeviceSession> CreateSession() {
    if (!subscriber_->client()) {
      ADD_FAILURE() << "Expected subscriber client to be available";
      return nullptr;
    }
    return subscriber_->client()->CreateSession(SessionConfigParams{},
                                                logger_.GetWeakPtr());
  }

  base::test::TaskEnvironment task_environment_;
  OptimizationGuideLogger logger_;
  ModelBrokerImpl::Solution::Id::Generator id_generator_;
  ModelBrokerImpl::SolutionProvider provider_{"test"};
  std::unique_ptr<ModelSubscriber> subscriber_;
};

}  // namespace

TEST_F(ModelBrokerImplTest, DefaultSolutionIdReplacesOnlyWhenInvalid) {
  base::WeakPtr<FakeBrokerSolution> v1 = UpdateDefaultSolution();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(UpdateDefaultSolution());
  EXPECT_TRUE(v1);

  v1->set_valid(false);
  base::WeakPtr<FakeBrokerSolution> v2 = UpdateDefaultSolution();
  EXPECT_FALSE(v1);
  EXPECT_TRUE(v2);
}

TEST_F(ModelBrokerImplTest, RedundantUpdateWithMatchingIdKeepsCurrentSolution) {
  const ModelBrokerImpl::Solution::Id id = id_generator_.GenerateNextId();
  base::WeakPtr<FakeBrokerSolution> v1 = UpdateSolution(id);
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(UpdateSolution(id));
  EXPECT_TRUE(v1);
}

TEST_F(ModelBrokerImplTest, ReplacedSolutionDrainsAcrossSessionClones) {
  base::WeakPtr<FakeBrokerSolution> v1 =
      UpdateSolution(id_generator_.GenerateNextId());
  task_environment_.RunUntilIdle();

  std::unique_ptr<OnDeviceSession> session = CreateSession();
  ASSERT_TRUE(session);
  std::unique_ptr<OnDeviceSession> cloned_session = session->Clone();
  ASSERT_TRUE(cloned_session);

  // Switching to a new solution keeps the previous one draining while sessions
  // remain open.
  base::WeakPtr<FakeBrokerSolution> v2 =
      UpdateSolution(id_generator_.GenerateNextId());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(v1);

  // Closing one session keeps the draining solution alive for its clone.
  session.reset();
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(v1);

  // Closing the final session drains and destroys the replaced solution.
  cloned_session.reset();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(v1);
  EXPECT_TRUE(v2);
}

TEST_F(ModelBrokerImplTest, InvalidDrainingSolutionIsPrunedOnRedundantUpdate) {
  const ModelBrokerImpl::Solution::Id v2_id = id_generator_.GenerateNextId();
  base::WeakPtr<FakeBrokerSolution> v1 =
      UpdateSolution(id_generator_.GenerateNextId());
  task_environment_.RunUntilIdle();

  std::unique_ptr<OnDeviceSession> session = CreateSession();
  ASSERT_TRUE(session);

  base::WeakPtr<FakeBrokerSolution> v2 = UpdateSolution(v2_id);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(v1);

  v1->set_valid(false);
  EXPECT_FALSE(UpdateSolution(v2_id));
  EXPECT_FALSE(v1);
  EXPECT_TRUE(v2);
}

TEST_F(ModelBrokerImplTest, UnavailableErrorDestroysCurrentAndDraining) {
  base::WeakPtr<FakeBrokerSolution> v1 =
      UpdateSolution(id_generator_.GenerateNextId());
  task_environment_.RunUntilIdle();

  std::unique_ptr<OnDeviceSession> session = CreateSession();
  ASSERT_TRUE(session);

  base::WeakPtr<FakeBrokerSolution> v2 =
      UpdateSolution(id_generator_.GenerateNextId());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(v1);

  provider_.Update(base::unexpected(
      OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled));
  EXPECT_FALSE(v1);
  EXPECT_FALSE(v2);
}

struct RecordedEligibility {
  std::string use_case;
  ModelBrokerImpl::EligibilityRequestType request_type;
  OnDeviceModelEligibilityReason reason;

  bool operator==(const RecordedEligibility&) const = default;
};

class ModelBrokerImplTelemetryTest : public testing::Test {
 protected:
  ModelBrokerImplTelemetryTest() {
    model_execution::prefs::RegisterLocalStatePrefs(local_state_.registry());
    usage_tracker_ = std::make_unique<UsageTracker>(&local_state_);
  }

  void InitBroker(ModelBrokerImpl::RefreshCallback refresh_callback =
                      ModelBrokerImpl::RefreshCallback()) {
    broker_ = std::make_unique<ModelBrokerImpl>(
        *usage_tracker_,
        base::BindRepeating([](BrokerInit::TaskCallback callback) {
          std::move(callback).Run(on_device_model::Capabilities());
        }),
        base::DoNothing(), std::move(refresh_callback),
        base::BindRepeating(
            [](std::vector<RecordedEligibility>* recorded,
               const std::string& use_case,
               ModelBrokerImpl::EligibilityRequestType request_type,
               OnDeviceModelEligibilityReason reason) {
              recorded->push_back({use_case, request_type, reason});
            },
            &recorded_eligibility_));
    broker_->BindBroker(remote_.BindNewPipeAndPassReceiver());
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<UsageTracker> usage_tracker_;
  std::vector<RecordedEligibility> recorded_eligibility_;
  std::unique_ptr<ModelBrokerImpl> broker_;
  mojo::Remote<mojom::ModelBroker> remote_;
};

TEST_F(ModelBrokerImplTelemetryTest,
       LogsGetConfigUnavailableReasonOncePerFeature) {
  InitBroker();
  broker_->SetFeatureConfigs(base::unexpected(
      ModelBrokerImpl::ConfigUnavailableReason::kManifestUnavailable));

  base::HistogramTester histogram_tester;
  for (int i = 0; i < 2; ++i) {
    base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> future;
    remote_->GetConfig(mojom::OnDeviceFeature::kPromptApi,
                       future.GetCallback());
    EXPECT_FALSE(future.Get().has_value());
  }

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.ModelBrokerGetConfigResult.PromptApi",
      ModelBrokerImpl::GetConfigResult::kManifestUnavailable, 1);
}

TEST_F(ModelBrokerImplTelemetryTest,
       LogsGetConfigAvailableAndMissingOncePerFeature) {
  InitBroker();
  broker_->SetFeatureConfigs(ModelBrokerImpl::FeatureConfigMap{
      {mojom::OnDeviceFeature::kPromptApi, proto::Any()}});

  base::HistogramTester histogram_tester;
  for (int i = 0; i < 2; ++i) {
    base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>> avail_future;
    remote_->GetConfig(mojom::OnDeviceFeature::kPromptApi,
                       avail_future.GetCallback());
    EXPECT_TRUE(avail_future.Get().has_value());

    base::test::TestFuture<std::optional<mojo_base::ProtoWrapper>>
        missing_future;
    remote_->GetConfig(mojom::OnDeviceFeature::kSummarize,
                       missing_future.GetCallback());
    EXPECT_FALSE(missing_future.Get().has_value());
  }

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.ModelBrokerGetConfigResult.PromptApi",
      ModelBrokerImpl::GetConfigResult::kAvailable, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.ModelBrokerGetConfigResult.Summarize",
      ModelBrokerImpl::GetConfigResult::kMissingInManifest, 1);
}

TEST_F(ModelBrokerImplTelemetryTest,
       CheckAvailabilityForwardsNoOnDeviceFeatureUsed) {
  InitBroker();
  broker_->GetSolutionProvider(mojom::OnDeviceFeature::kTest)
      .Update(base::unexpected(
          OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed));

  base::test::TestFuture<mojom::ModelUnavailableInfoPtr> future;
  remote_->CheckAvailability("test", on_device_model::Capabilities(),
                             future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(
      recorded_eligibility_,
      (std::vector<RecordedEligibility>{
          {"test", ModelBrokerImpl::EligibilityRequestType::kCheckAvailability,
           OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed}}));
}

TEST_F(ModelBrokerImplTelemetryTest,
       RequestAssetsForRemapsNoOnDeviceFeatureUsedToModelToBeInstalled) {
  InitBroker();
  broker_->GetSolutionProvider(mojom::OnDeviceFeature::kTest)
      .Update(base::unexpected(
          OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed));

  remote_->RequestAssetsFor("test", mojom::AssetRequestPriority::kUserBlocking);
  remote_.FlushForTesting();

  EXPECT_EQ(
      recorded_eligibility_,
      (std::vector<RecordedEligibility>{
          {"test", ModelBrokerImpl::EligibilityRequestType::kRequestAssets,
           OnDeviceModelEligibilityReason::kModelToBeInstalled}}));
}

TEST_F(ModelBrokerImplTelemetryTest,
       RequestAssetsForPreservesOtherEligibilityReasons) {
  InitBroker();
  broker_->GetSolutionProvider(mojom::OnDeviceFeature::kTest)
      .Update(base::unexpected(
          OnDeviceModelEligibilityReason::kInsufficientDiskSpace));

  remote_->RequestAssetsFor("test", mojom::AssetRequestPriority::kUserBlocking);
  remote_.FlushForTesting();

  EXPECT_EQ(
      recorded_eligibility_,
      (std::vector<RecordedEligibility>{
          {"test", ModelBrokerImpl::EligibilityRequestType::kRequestAssets,
           OnDeviceModelEligibilityReason::kInsufficientDiskSpace}}));
}

TEST_F(ModelBrokerImplTelemetryTest,
       RequestAssetsForWaitsForRefreshEvenWithValidSolution) {
  base::OnceClosure pending_refresh;
  InitBroker(base::BindRepeating(
      [](base::OnceClosure* slot, base::OnceClosure done) {
        *slot = std::move(done);
      },
      &pending_refresh));
  broker_->GetSolutionProvider(mojom::OnDeviceFeature::kTest)
      .Update(std::make_unique<FakeBrokerSolution>());

  remote_->RequestAssetsFor("test", mojom::AssetRequestPriority::kUserBlocking);
  remote_.FlushForTesting();
  ASSERT_TRUE(pending_refresh);
  EXPECT_TRUE(recorded_eligibility_.empty());

  // Simulate refresh invalidating the solution (e.g. disk space dropped below
  // cache build threshold) before completing.
  broker_->GetSolutionProvider(mojom::OnDeviceFeature::kTest)
      .Update(base::unexpected(
          OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches));
  std::move(pending_refresh).Run();

  EXPECT_EQ(
      recorded_eligibility_,
      (std::vector<RecordedEligibility>{
          {"test", ModelBrokerImpl::EligibilityRequestType::kRequestAssets,
           OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches}}));
}

}  // namespace optimization_guide
