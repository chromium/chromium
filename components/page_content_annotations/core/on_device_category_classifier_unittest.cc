// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/on_device_category_classifier.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/path_service.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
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

  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      future;
  classifier_->ClassifyTextEmbeddings(&embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get(),
            base::unexpected(
                OnDeviceCategoryClassifier::ClassificationError::kSkipped));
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

  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      future;
  classifier_->ClassifyTextEmbeddings(&embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get(),
            base::unexpected(
                OnDeviceCategoryClassifier::ClassificationError::kFailed));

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

  optimization_guide::ModelInfo model_info = {
      .model_file_path =
          test_data_dir
              .AppendASCII("components/test/data/page_content_annotations")
              .AppendASCII("edu_classifier.tflite"),
      .model_metadata = wrapped_metadata,
  };

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
      model_info);
  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_SHOPPING_CLASSIFIER,
      model_info);
  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_TRAVEL_CLASSIFIER,
      model_info);

  std::vector<float> data(768, 0.0f);
  data[0] = 1.0f;
  passage_embeddings::Embedding embedding(std::move(data));

  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      future;
  classifier_->ClassifyTextEmbeddings(&embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_THAT(
      *future.Get(),
      testing::UnorderedElementsAre(
          testing::Field(&Category::category_type, CategoryType::kEducation),
          testing::Field(&Category::category_type, CategoryType::kShopping),
          testing::Field(&Category::category_type, CategoryType::kTravel)));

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

  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      future;
  classifier_->ClassifyTextEmbeddings(nullptr, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get(),
            base::unexpected(
                OnDeviceCategoryClassifier::ClassificationError::kSkipped));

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

  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      future;
  classifier_->ClassifyTextEmbeddings(&embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get(),
            base::unexpected(
                OnDeviceCategoryClassifier::ClassificationError::kSkipped));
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

  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      future;
  classifier_->ClassifyTextEmbeddings(&embedding, {}, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get(),
            base::unexpected(
                OnDeviceCategoryClassifier::ClassificationError::kSkipped));
}

TEST_F(OnDeviceCategoryClassifierTest,
       ExecutesMultipleModelsWithPassageEmbeddings) {
  constexpr size_t kHalfModelInputDims = 384;
  auto make_unit_embedding = [](size_t one_hot_index) {
    std::vector<float> data(kHalfModelInputDims, 0.0f);
    data[one_hot_index] = 1.0f;
    return passage_embeddings::Embedding(std::move(data));
  };

  classifier_->EmbedderMetadataUpdated(passage_embeddings::EmbedderMetadata(
      /*model_version=*/1, /*output_size=*/kHalfModelInputDims,
      /*input_window_size=*/512));

  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  const base::FilePath model_path =
      test_data_dir.AppendASCII("components/test/data/page_content_annotations")
          .AppendASCII("edu_classifier.tflite");

  auto make_model_info =
      [&model_path](
          optimization_guide::proto::
              CategoryClassifierPassageEmbeddingConcatenationStrategy::
                  PoolingStrategy pooling_strategy) {
        optimization_guide::proto::CategoryClassifierMetadata metadata;
        metadata.set_required_embedder_version(1);
        auto* concat_strategy =
            metadata.mutable_passage_embedding_concatenation_strategy();
        concat_strategy->set_max_passages(2);
        concat_strategy->set_pooling_strategy(pooling_strategy);
        return optimization_guide::ModelInfo{
            .model_file_path = model_path,
            .model_metadata = optimization_guide::AnyWrapProto(metadata),
        };
      };

  const passage_embeddings::Embedding title_url_embedding =
      make_unit_embedding(0);

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
      make_model_info(
          optimization_guide::proto::
              CategoryClassifierPassageEmbeddingConcatenationStrategy::
                  POOLING_STRATEGY_MAX));

  // Execute the education model once before loading the shopping model so
  // XNNPACK's one-time global initialization finishes on a single thread;
  // concurrent first-time xnn_initialize() calls trigger a known TSan data race
  // on `init_allocator` in third_party/xnnpack.
  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      baseline_future;
  classifier_->ClassifyTextEmbeddings(&title_url_embedding, {},
                                      baseline_future.GetCallback());
  ASSERT_TRUE(baseline_future.Get().has_value());
  const std::vector<Category>& baseline_categories = *baseline_future.Get();
  ASSERT_THAT(baseline_categories,
              testing::ElementsAre(testing::Field(&Category::category_type,
                                                  CategoryType::kEducation)));

  model_provider_->PushModel(
      optimization_guide::proto::OPTIMIZATION_TARGET_SHOPPING_CLASSIFIER,
      make_model_info(
          optimization_guide::proto::
              CategoryClassifierPassageEmbeddingConcatenationStrategy::
                  POOLING_STRATEGY_MEAN));

  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      with_passages_future;
  {
    const passage_embeddings::Embedding scoped_title_url =
        make_unit_embedding(0);
    const passage_embeddings::Embedding passage_1 = make_unit_embedding(1);
    const passage_embeddings::Embedding passage_2 = make_unit_embedding(2);
    const passage_embeddings::Embedding passage_3 = make_unit_embedding(3);
    const std::array<const passage_embeddings::Embedding*, 3>
        passage_embeddings = {&passage_1, &passage_2, &passage_3};

    // Destroy caller-owned embeddings before waiting on asynchronous inference
    // to verify ClassifyTextEmbeddings() reads them synchronously.
    classifier_->ClassifyTextEmbeddings(&scoped_title_url, passage_embeddings,
                                        with_passages_future.GetCallback());
  }
  ASSERT_TRUE(with_passages_future.Get().has_value());
  const std::vector<Category>& categories = *with_passages_future.Get();
  ASSERT_THAT(
      categories,
      testing::UnorderedElementsAre(
          testing::Field(&Category::category_type, CategoryType::kEducation),
          testing::Field(&Category::category_type, CategoryType::kShopping)));

  // Distinct pooling strategies across the same shared passage views produce
  // different scores from the same underlying model weights, and both reflect
  // the supplied passage embeddings.
  const auto edu_it = std::ranges::find(categories, CategoryType::kEducation,
                                        &Category::category_type);
  ASSERT_NE(edu_it, categories.end());
  EXPECT_NE(edu_it->score, baseline_categories[0].score);
  EXPECT_NE(categories[0].score, categories[1].score);
}

}  // namespace

}  // namespace page_content_annotations
