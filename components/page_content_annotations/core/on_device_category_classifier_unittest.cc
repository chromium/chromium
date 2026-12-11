// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/on_device_category_classifier.h"

#include <memory>
#include <optional>

#include "base/files/file_path.h"
#include "base/path_service.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/optimization_guide/core/delivery/model_info.h"
#include "components/optimization_guide/core/delivery/test_optimization_guide_model_provider.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/category_classifier_metadata.pb.h"
#include "components/page_content_annotations/core/page_content_annotation_type.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace page_content_annotations {

namespace {

using ::testing::_;

class MockEmbedderMetadataProvider
    : public passage_embeddings::EmbedderMetadataProvider {
 public:
  MOCK_METHOD(void,
              AddObserver,
              (passage_embeddings::EmbedderMetadataObserver * observer),
              (override));
  MOCK_METHOD(void,
              RemoveObserver,
              (passage_embeddings::EmbedderMetadataObserver * observer),
              (override));
};

class FakeOptimizationGuideModelProvider
    : public optimization_guide::TestOptimizationGuideModelProvider {
 public:
  void AddObserverForOptimizationTargetModel(
      optimization_guide::proto::OptimizationTarget optimization_target,
      const std::optional<optimization_guide::proto::Any>& model_metadata,
      scoped_refptr<base::SequencedTaskRunner> model_task_runner,
      optimization_guide::OptimizationTargetModelObserver* observer) override {
    observers_[optimization_target] = observer;
  }

  bool HasObserver(
      optimization_guide::proto::OptimizationTarget optimization_target) const {
    return observers_.contains(optimization_target);
  }

  void PushModel(
      optimization_guide::proto::OptimizationTarget optimization_target,
      const optimization_guide::ModelInfo& model_info) {
    if (observers_.count(optimization_target)) {
      observers_[optimization_target]->OnModelUpdated(optimization_target,
                                                      model_info);
    }
  }

 private:
  base::flat_map<optimization_guide::proto::OptimizationTarget,
                 optimization_guide::OptimizationTargetModelObserver*>
      observers_;
};

class OnDeviceCategoryClassifierTest : public testing::Test {
 public:
  explicit OnDeviceCategoryClassifierTest(
      bool enable_travel_classifier = false) {
    if (enable_travel_classifier) {
      scoped_feature_list_.InitAndEnableFeature(
          features::kOnDeviceTravelClassifier);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kOnDeviceTravelClassifier);
    }
  }
  ~OnDeviceCategoryClassifierTest() override = default;

  void SetUp() override {
    model_provider_ = std::make_unique<FakeOptimizationGuideModelProvider>();
    classifier_ = std::make_unique<OnDeviceCategoryClassifier>(
        model_provider_.get(), &embedder_metadata_provider_);
  }

  void TearDown() override {
    classifier_.reset();
    model_provider_.reset();
    task_environment_.RunUntilIdle();
  }

 protected:
  // Initialized before `task_environment_` and destroyed after it.
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<FakeOptimizationGuideModelProvider> model_provider_;
  MockEmbedderMetadataProvider embedder_metadata_provider_;
  std::unique_ptr<OnDeviceCategoryClassifier> classifier_;
};

class OnDeviceCategoryClassifierTravelEnabledTest
    : public OnDeviceCategoryClassifierTest {
 public:
  OnDeviceCategoryClassifierTravelEnabledTest()
      : OnDeviceCategoryClassifierTest(/*enable_travel_classifier=*/true) {}
};

TEST_F(OnDeviceCategoryClassifierTest, SkipsIfEmbedderVersionMissing) {
  // Model version is not set yet.
  std::vector<float> data(768, 0.0f);
  data[0] = 1.0f;
  passage_embeddings::Embedding embedding(std::move(data));

  base::test::TestFuture<std::vector<Category>> future;
  classifier_->ClassifyTextEmbeddings(embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OnDeviceCategoryClassifierTest, ExecutesIfVersionsMatch) {
  base::HistogramTester histogram_tester;
  classifier_->EmbedderMetadataUpdated(passage_embeddings::EmbedderMetadata(
      /*model_version=*/1, /*output_size=*/768, /*input_window_size=*/512));

  // Update model with metadata.
  optimization_guide::proto::CategoryClassifierMetadata metadata;
  metadata.set_required_embedder_version(1);
  optimization_guide::proto::Any any;
  any.set_type_url(
      "type.googleapis.com/"
      "optimization_guide.proto.CategoryClassifierMetadata");
  metadata.SerializeToString(any.mutable_value());

  optimization_guide::ModelInfo model_info = {
      .model_file_path = base::FilePath(FILE_PATH_LITERAL("model.tflite")),
      .model_metadata = any,
  };

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
      model_info);

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_SHOPPING_CLASSIFIER,
      model_info);

  EXPECT_FALSE(model_provider_->HasObserver(
      optimization_guide::proto::OPTIMIZATION_TARGET_TRAVEL_CLASSIFIER));
  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_TRAVEL_CLASSIFIER,
      model_info);

  std::vector<float> data(768, 0.0f);
  data[0] = 1.0f;
  passage_embeddings::Embedding embedding(std::move(data));

  base::test::TestFuture<std::vector<Category>> future;
  classifier_->ClassifyTextEmbeddings(embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.EduClassifier", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.ShoppingClassifier",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.TravelClassifier",
      0);
}

TEST_F(OnDeviceCategoryClassifierTravelEnabledTest,
       ExecutesTravelClassifierWhenFeatureEnabled) {
  EXPECT_TRUE(model_provider_->HasObserver(
      optimization_guide::proto::OPTIMIZATION_TARGET_TRAVEL_CLASSIFIER));

  base::HistogramTester histogram_tester;
  classifier_->EmbedderMetadataUpdated(passage_embeddings::EmbedderMetadata(
      /*model_version=*/1, /*output_size=*/768, /*input_window_size=*/512));

  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  optimization_guide::proto::CategoryClassifierMetadata metadata;
  metadata.set_required_embedder_version(1);
  optimization_guide::proto::Any wrapped_metadata =
      optimization_guide::AnyWrapProto(metadata);

  // Use a real TFLite model only for Travel so XNNPACK initializes on a single
  // worker thread (avoiding upstream xnn_initialize TSan races across sibling
  // sequences) while still verifying Edu and Shopping handlers execute.
  optimization_guide::ModelInfo dummy_model_info = {
      .model_file_path = base::FilePath(FILE_PATH_LITERAL("model.tflite")),
      .model_metadata = wrapped_metadata,
  };
  optimization_guide::ModelInfo travel_model_info = {
      .model_file_path =
          test_data_dir
              .AppendASCII("components/test/data/page_content_annotations")
              .AppendASCII("edu_classifier.tflite"),
      .model_metadata = wrapped_metadata,
  };

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
      dummy_model_info);
  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_SHOPPING_CLASSIFIER,
      dummy_model_info);
  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_TRAVEL_CLASSIFIER,
      travel_model_info);

  std::vector<float> data(768, 0.0f);
  data[0] = 1.0f;
  passage_embeddings::Embedding embedding(std::move(data));

  base::test::TestFuture<std::vector<Category>> future;
  classifier_->ClassifyTextEmbeddings(embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_THAT(future.Get(),
              testing::UnorderedElementsAre(testing::Field(
                  &Category::category_type, CategoryType::kTravel)));

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.EduClassifier", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.ShoppingClassifier",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.TravelClassifier",
      1);
}

TEST_F(OnDeviceCategoryClassifierTest, NoTitleUrlEmbedding) {
  base::HistogramTester histogram_tester;
  classifier_->EmbedderMetadataUpdated(passage_embeddings::EmbedderMetadata(
      /*model_version=*/1, /*output_size=*/768, /*input_window_size=*/512));

  // Update model with metadata.
  optimization_guide::proto::CategoryClassifierMetadata metadata;
  metadata.set_required_embedder_version(1);
  optimization_guide::proto::Any any;
  any.set_type_url(
      "type.googleapis.com/"
      "optimization_guide.proto.CategoryClassifierMetadata");
  metadata.SerializeToString(any.mutable_value());

  optimization_guide::ModelInfo model_info = {
      .model_file_path = base::FilePath(FILE_PATH_LITERAL("model.tflite")),
      .model_metadata = any,
  };

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
      model_info);

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_SHOPPING_CLASSIFIER,
      model_info);

  base::test::TestFuture<std::vector<Category>> future;
  classifier_->ClassifyTextEmbeddings(std::nullopt, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.EduClassifier", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecutor.TaskExecutionLatency.ShoppingClassifier",
      0);
}

TEST_F(OnDeviceCategoryClassifierTest, SkipsIfVersionsMismatch) {
  classifier_->EmbedderMetadataUpdated(passage_embeddings::EmbedderMetadata(
      /*model_version=*/2, /*output_size=*/768, /*input_window_size=*/512));

  // Update model with metadata for version 1.
  optimization_guide::proto::CategoryClassifierMetadata metadata;
  metadata.set_required_embedder_version(1);
  optimization_guide::proto::Any any;
  any.set_type_url(
      "type.googleapis.com/"
      "optimization_guide.proto.CategoryClassifierMetadata");
  metadata.SerializeToString(any.mutable_value());

  optimization_guide::ModelInfo model_info = {
      .model_file_path = base::FilePath(FILE_PATH_LITERAL("model.tflite")),
      .model_metadata = any,
  };

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
      model_info);

  std::vector<float> data(768, 0.0f);
  data[0] = 1.0f;
  passage_embeddings::Embedding embedding(std::move(data));

  base::test::TestFuture<std::vector<Category>> future;
  classifier_->ClassifyTextEmbeddings(embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OnDeviceCategoryClassifierTest, SkipsIfModelMetadataMissing) {
  classifier_->EmbedderMetadataUpdated(passage_embeddings::EmbedderMetadata(
      /*model_version=*/1, /*output_size=*/768, /*input_window_size=*/512));

  // Update model without metadata.
  optimization_guide::ModelInfo model_info = {
      .model_file_path = base::FilePath(FILE_PATH_LITERAL("model.tflite")),
  };

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
      model_info);

  std::vector<float> data(768, 0.0f);
  data[0] = 1.0f;
  passage_embeddings::Embedding embedding(std::move(data));

  base::test::TestFuture<std::vector<Category>> future;
  classifier_->ClassifyTextEmbeddings(embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
}

}  // namespace

}  // namespace page_content_annotations
