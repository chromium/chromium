// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/page_category_classifier_bridge_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/delivery/model_info.h"
#include "components/optimization_guide/core/delivery/model_provider_registry.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/category_classifier_metadata.pb.h"
#include "components/optimization_guide/proto/models.pb.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/page_context.h"
#include "components/page_content_annotations/content/producer.h"
#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"
#include "components/page_content_annotations/core/on_device_category_classifier.h"
#include "components/page_content_annotations/core/page_content_annotation_type.h"
#include "components/page_content_annotations/core/page_embeddings_common.h"
#include "components/passage_embeddings/core/passage_embeddings_test_util.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace page_content_annotations {

namespace {

using ::testing::IsEmpty;

constexpr size_t kHalfModelInputDims = 384;

template <typename T>
class FakeProducer : public Producer<T> {
 public:
  base::CallbackListSubscription Subscribe(
      std::string_view stage_name,
      ConsumerCallback<T> callback) override {
    return callbacks_.Add(base::BindRepeating(
        [](std::string stage, ConsumerCallback<T> cb,
           LogicalPageHandle& logical_page, const T& payload) {
          ScopedStageExecutionTracker tracker =
              ScopedStageExecutionTracker::CreateForRootStage(stage,
                                                              logical_page);
          cb.Run(logical_page, std::move(tracker), payload);
        },
        std::string(stage_name), std::move(callback)));
  }

  bool HasSubscribers() const { return !callbacks_.empty(); }

  void Notify(LogicalPageHandle& logical_page, const T& payload) {
    callbacks_.Notify(logical_page, payload);
  }

 private:
  void OnSubscribersChanged() override {}

  base::RepeatingCallbackList<void(LogicalPageHandle&, const T&)> callbacks_;
};

passage_embeddings::Embedding MakeUnitEmbedding(size_t one_hot_index) {
  std::vector<float> data(kHalfModelInputDims, 0.0f);
  data[one_hot_index] = 1.0f;
  return passage_embeddings::Embedding(std::move(data));
}

std::vector<PassageEmbedding> CreateTestEmbeddings() {
  return {
      {{"title and url", EmbeddingPassageType::kTitleAndUrl},
       MakeUnitEmbedding(0)},
      {{"body passage", EmbeddingPassageType::kPageContent},
       MakeUnitEmbedding(1)},
  };
}

class PageCategoryClassifierBridgeImplTest
    : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();

    classifier_ = std::make_unique<OnDeviceCategoryClassifier>(
        &model_provider_, &embedder_metadata_provider_);
    bridge_ = std::make_unique<PageCategoryClassifierBridgeImpl>(
        embeddings_producer_, *classifier_);
  }

  void TearDown() override {
    bridge_.reset();
    classifier_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  void PushEduModelWithConcatenation() {
    base::FilePath test_data_dir;
    ASSERT_TRUE(
        base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
    optimization_guide::proto::CategoryClassifierMetadata metadata;
    metadata.set_required_embedder_version(
        passage_embeddings::kEmbeddingsModelVersion);
    auto* concat_strategy =
        metadata.mutable_passage_embedding_concatenation_strategy();
    concat_strategy->set_max_passages(1);
    concat_strategy->set_pooling_strategy(
        optimization_guide::proto::
            CategoryClassifierPassageEmbeddingConcatenationStrategy::
                POOLING_STRATEGY_MAX);
    model_provider_.UpdateModelImmediatelyForTesting(
        optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
        optimization_guide::ModelInfo{
            .model_file_path =
                test_data_dir
                    .AppendASCII(
                        "components/test/data/page_content_annotations")
                    .AppendASCII("edu_classifier.tflite"),
            .model_metadata = optimization_guide::AnyWrapProto(metadata),
        });
  }

  void PushEduModelWithFileAndVersion(const base::FilePath& model_file_path,
                                      int64_t required_embedder_version) {
    optimization_guide::proto::CategoryClassifierMetadata metadata;
    metadata.set_required_embedder_version(required_embedder_version);
    model_provider_.UpdateModelImmediatelyForTesting(
        optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
        optimization_guide::ModelInfo{
            .model_file_path = model_file_path,
            .model_metadata = optimization_guide::AnyWrapProto(metadata),
        });
  }

 protected:
  FakeProducer<std::vector<PassageEmbedding>> embeddings_producer_;
  passage_embeddings::TestEmbedderMetadataProvider embedder_metadata_provider_;
  OptimizationGuideLogger optimization_guide_logger_;
  optimization_guide::ModelProviderRegistry model_provider_{
      &optimization_guide_logger_};
  std::unique_ptr<OnDeviceCategoryClassifier> classifier_;
  std::unique_ptr<PageCategoryClassifierBridgeImpl> bridge_;
};

TEST_F(PageCategoryClassifierBridgeImplTest, EndToEndSubscriptionAndDelivery) {
  PushEduModelWithConcatenation();

  EXPECT_FALSE(embeddings_producer_.HasSubscribers());

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());
  EXPECT_TRUE(embeddings_producer_.HasSubscribers());

  const GURL kUrl("https://example.com/shop");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);

  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());

  auto [url, source_id, categories] = future.Take();
  EXPECT_EQ(kUrl, url);
  EXPECT_EQ(
      web_contents()->GetPrimaryPage().GetMainDocument().GetPageUkmSourceId(),
      source_id);
  ASSERT_EQ(1u, categories.size());
  EXPECT_EQ(CategoryType::kEducation, categories[0].category_type);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       PartitionsTitleUrlAndPassageEmbeddings) {
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  const GURL kUrl("https://example.com/edu");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);

  // Without a kTitleAndUrl embedding, non-kTitleAndUrl passages do not satisfy
  // the title-URL requirement and classification produces no categories.
  embeddings_producer_.Notify(
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage()),
      {
          {{"title only", EmbeddingPassageType::kTitle}, MakeUnitEmbedding(0)},
          {{"body passage", EmbeddingPassageType::kPageContent},
           MakeUnitEmbedding(1)},
      });
  auto [missing_title_url, missing_title_source_id, missing_title_categories] =
      future.Take();
  EXPECT_THAT(missing_title_categories, IsEmpty());

  // With kTitleAndUrl (and an ignored kTitle passage), classification executes
  // with zero-padded passage embeddings.
  embeddings_producer_.Notify(
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage()),
      {
          {{"title and url", EmbeddingPassageType::kTitleAndUrl},
           MakeUnitEmbedding(0)},
          {{"ignored title", EmbeddingPassageType::kTitle},
           MakeUnitEmbedding(2)},
      });
  auto [title_only_url, title_only_source_id, title_only_categories] =
      future.Take();
  ASSERT_EQ(1u, title_only_categories.size());

  // Adding a kPageContent passage forwards it into `passage_embeddings`,
  // changing the concatenated classifier input and resulting score.
  embeddings_producer_.Notify(
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage()),
      {
          {{"title and url", EmbeddingPassageType::kTitleAndUrl},
           MakeUnitEmbedding(0)},
          {{"body passage", EmbeddingPassageType::kPageContent},
           MakeUnitEmbedding(2)},
      });
  auto [full_url, full_source_id, full_categories] = future.Take();
  ASSERT_EQ(1u, full_categories.size());
  EXPECT_NE(title_only_categories[0].score, full_categories[0].score);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       NoClassifierModelAvailableRecordsSkipped) {
  base::HistogramTester histogram_tester;

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  const GURL kUrl("https://example.com/nomodel");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);

  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());

  EXPECT_TRUE(future.Get<2>().empty());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Status",
      ScopedStageExecutionTracker::Status::kSkipped, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Latency",
      0);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       IncompatibleModelVersionRecordsSkipped) {
  base::HistogramTester histogram_tester;
  PushEduModelWithFileAndVersion(
      base::FilePath(FILE_PATH_LITERAL("model.tflite")),
      passage_embeddings::kEmbeddingsModelVersion + 1);

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  const GURL kUrl("https://example.com/mismatch");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);

  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());

  EXPECT_TRUE(future.Get<2>().empty());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Status",
      ScopedStageExecutionTracker::Status::kSkipped, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Latency",
      0);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       ClassifierExecutionFailureRecordsFailed) {
  base::HistogramTester histogram_tester;
  PushEduModelWithFileAndVersion(
      base::FilePath(FILE_PATH_LITERAL("nonexistent_model.tflite")),
      passage_embeddings::kEmbeddingsModelVersion);

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  const GURL kUrl("https://example.com/exec-failure");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);

  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());

  EXPECT_TRUE(future.Get<2>().empty());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Status",
      ScopedStageExecutionTracker::Status::kFailed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Latency",
      0);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       MissingTitleUrlEmbeddingRecordsSkipped) {
  base::HistogramTester histogram_tester;
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  const GURL kUrl("https://example.com/notitle");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);

  std::vector<PassageEmbedding> embeddings_without_title_url = {
      {{"passage 1", EmbeddingPassageType::kPageContent}, MakeUnitEmbedding(1)},
  };
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              embeddings_without_title_url);

  EXPECT_THAT(future.Get<2>(), IsEmpty());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Status",
      ScopedStageExecutionTracker::Status::kSkipped, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Latency",
      0);
}

TEST_F(PageCategoryClassifierBridgeImplTest, SubscriptionTogglesPipeline) {
  int notification_count = 0;
  auto make_callback = [&notification_count]() {
    return base::BindRepeating(
        [](int* out_count, const GURL&, ukm::SourceId,
           const std::vector<Category>&) { (*out_count)++; },
        &notification_count);
  };

  std::optional<base::CallbackListSubscription> sub1 =
      bridge_->Subscribe(make_callback());
  std::optional<base::CallbackListSubscription> sub2 =
      bridge_->Subscribe(make_callback());
  EXPECT_TRUE(embeddings_producer_.HasSubscribers());

  sub1.reset();
  EXPECT_TRUE(embeddings_producer_.HasSubscribers());

  sub2.reset();
  EXPECT_FALSE(embeddings_producer_.HasSubscribers());

  const GURL kUrl("https://example.com/inactive");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);

  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());
  EXPECT_EQ(0, notification_count);

  // Re-subscribing resumes pipeline delivery.
  sub1 = bridge_->Subscribe(make_callback());
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());
  EXPECT_EQ(1, notification_count);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       ResubscribeOnSamePageReceivesInFlightClassification) {
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      first_future;
  std::optional<base::CallbackListSubscription> first_sub =
      bridge_->Subscribe(first_future.GetRepeatingCallback());

  const GURL kUrl("https://example.com/same-page");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kUrl);
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());

  // Dropping the last subscriber and re-subscribing on the same valid page
  // delivers the freshly completed classification to the active subscriber
  // without notifying the detached one.
  first_sub.reset();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      second_future;
  base::CallbackListSubscription second_sub =
      bridge_->Subscribe(second_future.GetRepeatingCallback());

  auto [url, source_id, categories] = second_future.Take();
  EXPECT_EQ(kUrl, url);
  ASSERT_EQ(1u, categories.size());
  EXPECT_EQ(CategoryType::kEducation, categories[0].category_type);
  EXPECT_FALSE(first_future.IsReady());
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       CapturesUrlAndSourceIdBeforeSameDocumentNavigation) {
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  const GURL kInitialUrl("https://example.com/page1");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kInitialUrl);
  const ukm::SourceId initial_source_id =
      web_contents()->GetPrimaryPage().GetMainDocument().GetPageUkmSourceId();

  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());

  // Commit a same-document navigation while background TFLite inference is in
  // flight.
  const GURL kSameDocUrl("https://example.com/page2");
  content::NavigationSimulator::CreateRendererInitiated(kSameDocUrl, main_rfh())
      ->CommitSameDocument();
  ASSERT_EQ(
      kSameDocUrl,
      web_contents()->GetPrimaryPage().GetMainDocument().GetLastCommittedURL());

  auto [url, source_id, categories] = future.Take();
  EXPECT_EQ(kInitialUrl, url);
  EXPECT_EQ(initial_source_id, source_id);
  ASSERT_EQ(1u, categories.size());
  EXPECT_EQ(CategoryType::kEducation, categories[0].category_type);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       PostInferenceLogicalPageInvalidationSuppressesCallback) {
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      classified_future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(classified_future.GetRepeatingCallback());

  const GURL kStaleUrl("https://example.com/stale-in-flight");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kStaleUrl);

  // Start async classifier inference on the background sequence, then
  // immediately invalidate the logical page handle before
  // OnCategoriesClassified runs on the main thread.
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());
  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());

  // Queue a second classification on the same FIFO background sequence for a
  // fresh navigation; when its callback arrives, the first in-flight inference
  // has already completed and been suppressed.
  const GURL kFreshUrl("https://example.com/fresh-after-in-flight");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kFreshUrl);
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());

  EXPECT_EQ(kFreshUrl, classified_future.Get<0>());
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       SuccessfulClassificationRecordsSucceededAndLatency) {
  base::HistogramTester histogram_tester;
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/classified"));
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());
  ASSERT_TRUE(future.Wait());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Status",
      ScopedStageExecutionTracker::Status::kSucceeded, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Latency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier."
      "TotalLatency",
      1);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       UnsubscribeWhileInFlightRecordsCancelled) {
  base::HistogramTester histogram_tester;
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      first_future;
  std::optional<base::CallbackListSubscription> first_sub =
      bridge_->Subscribe(first_future.GetRepeatingCallback());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/first"));
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());
  first_sub.reset();

  // Flush the FIFO classifier sequence directly via `classifier_` so `bridge_`
  // remains unsubscribed and `web_contents()`'s handle remains valid when the
  // in-flight classification reply runs.
  base::test::TestFuture<base::expected<
      std::vector<Category>, OnDeviceCategoryClassifier::ClassificationError>>
      flush_future;
  const passage_embeddings::Embedding flush_title_url = MakeUnitEmbedding(0);
  classifier_->ClassifyTextEmbeddings(&flush_title_url, {},
                                      flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Status",
      ScopedStageExecutionTracker::Status::kCancelled, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Latency",
      0);
}

TEST_F(PageCategoryClassifierBridgeImplTest,
       LogicalPageInvalidationWhileInFlightRecordsPageNavigatedOrClosed) {
  base::HistogramTester histogram_tester;
  PushEduModelWithConcatenation();

  base::test::TestFuture<const GURL&, ukm::SourceId,
                         const std::vector<Category>&>
      future;
  base::CallbackListSubscription subscription =
      bridge_->Subscribe(future.GetRepeatingCallback());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/in-flight"));
  embeddings_producer_.Notify(PageContext::GetOrCreateLogicalPageHandle(
                                  web_contents()->GetPrimaryPage()),
                              CreateTestEmbeddings());
  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageCategoryClassifier.Latency",
      0);
}

}  // namespace

}  // namespace page_content_annotations
