// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/on_device_category_classifier/on_device_page_classification_service.h"

#import <memory>
#import <vector>

#import "base/functional/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/optimization_guide/core/delivery/test_optimization_guide_model_provider.h"
#import "components/page_content_annotations/core/page_content_annotations_common.h"
#import "components/page_content_annotations/core/page_content_annotations_features.h"
#import "components/passage_embeddings/core/passage_embeddings_types.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "components/ukm/test_ukm_recorder.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/in_process_category_classification_service.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/in_process_category_classification_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "services/metrics/public/cpp/ukm_source_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

std::unique_ptr<KeyedService> BuildTestInProcessClassificationService(
    ProfileIOS& profile) {
  static base::NoDestructor<
      optimization_guide::TestOptimizationGuideModelProvider>
      test_model_provider;
  return std::make_unique<InProcessCategoryClassificationService>(
      test_model_provider.get());
}

class OnDevicePageClassificationServiceTest : public PlatformTest {
 public:
  OnDevicePageClassificationServiceTest() = default;
  ~OnDevicePageClassificationServiceTest() override = default;

  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        InProcessCategoryClassificationServiceFactory::GetInstance(),
        base::BindOnce(&BuildTestInProcessClassificationService));
    profile_ = std::move(builder).Build();

    in_process_service_ =
        InProcessCategoryClassificationServiceFactory::GetForProfile(
            profile_.get());
    service_ = std::make_unique<OnDevicePageClassificationService>(
        in_process_service_);
  }

  void TearDown() override {
    service_.reset();
    in_process_service_ = nullptr;
    profile_.reset();
    PlatformTest::TearDown();
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<InProcessCategoryClassificationService> in_process_service_ = nullptr;
  std::unique_ptr<OnDevicePageClassificationService> service_;
};

// Tests that ClassifyWebState returns early for null WebState.
TEST_F(OnDevicePageClassificationServiceTest, ClassifyWebStateNullWebState) {
  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      future;
  service_->ClassifyWebState(nullptr, future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

// Tests that ClassifyWebState returns early for off-the-record profile.
TEST_F(OnDevicePageClassificationServiceTest, ClassifyWebStateOffTheRecord) {
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  auto otr_web_state = std::make_unique<web::FakeWebState>();
  otr_web_state->SetBrowserState(otr_profile);
  otr_web_state->SetCurrentURL(GURL("https://example.com"));

  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      future;
  service_->ClassifyWebState(otr_web_state.get(), future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

// Tests that ClassifyWebState returns early for non-HTTP/HTTPS URLs.
TEST_F(OnDevicePageClassificationServiceTest, ClassifyWebStateNonHttpUrl) {
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state->SetCurrentURL(GURL("chrome://version"));

  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      future;
  service_->ClassifyWebState(web_state.get(), future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

// Tests that CancelClassification safely handles null and active WebStates.
TEST_F(OnDevicePageClassificationServiceTest, CancelClassification) {
  service_->CancelClassification(nullptr);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state->SetCurrentURL(GURL("https://example.com"));

  service_->CancelClassification(web_state.get());
}

// Tests that ClassifyWebState in Title & URL mode uses title and URL directly.
TEST_F(OnDevicePageClassificationServiceTest,
       ClassifyWebStateTitleAndUrlOnlyMode) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kPageActionMenu, {}},
       {contextual_cueing::kGeminiContextualSuggestionsCues,
        {{contextual_cueing::
              kGeminiContextualSuggestionsCuesTitleAndUrlOnlyParam,
          "true"}}}},
      {});

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetTitle(u"Example Title");

  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      future;
  service_->ClassifyWebState(web_state.get(), future.GetCallback());

  EXPECT_FALSE(future.IsReady());

  in_process_service_->OnPassageEmbedderLoadedForTesting(1, 768, 512,
                                                         /*success=*/true);

  EXPECT_TRUE(future.Get().has_value());
}

// Tests that ClassifyWebState reuses cached embeddings when available.
TEST_F(OnDevicePageClassificationServiceTest,
       ClassifyWebStateWithCachedEmbeddings) {
  const GURL url("https://example.com");
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state->SetCurrentURL(url);

  std::vector<float> title_vec(768, 0.0f);
  title_vec[0] = 1.0f;
  InProcessCategoryClassificationService::CachedEmbeddings cached_embeddings{
      .title_url_embedding =
          passage_embeddings::Embedding(std::move(title_vec)),
  };
  in_process_service_->SetCachedEmbeddingsForTesting(
      url, std::move(cached_embeddings));

  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      future;
  service_->ClassifyWebState(web_state.get(), future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
}

// Fake classifier service that immediately returns configured categories.
class FakeInProcessCategoryClassificationService
    : public InProcessCategoryClassificationService {
 public:
  using InProcessCategoryClassificationService::
      InProcessCategoryClassificationService;

  void set_categories(
      std::vector<page_content_annotations::Category> categories) {
    categories_ = std::move(categories);
  }

  void ClassifyWithCachedEmbeddings(const GURL& url,
                                    ukm::SourceId source_id,
                                    ClassificationCallback callback) override {
    std::move(callback).Run(categories_);
  }

 private:
  std::vector<page_content_annotations::Category> categories_;
};

// Tests that ClassifyWebState records CategoryClassifier.TravelScore UKM.
TEST_F(OnDevicePageClassificationServiceTest,
       ClassifyWebStateRecordsTravelUkm) {
  optimization_guide::TestOptimizationGuideModelProvider model_provider;
  FakeInProcessCategoryClassificationService fake_in_process(&model_provider);
  fake_in_process.set_categories(
      {{page_content_annotations::CategoryType::kTravel, 0.7f}});

  const GURL url("https://example.com/");
  std::vector<float> title_vec(768, 0.0f);
  title_vec[0] = 1.0f;
  fake_in_process.SetCachedEmbeddingsForTesting(
      url, {.title_url_embedding =
                passage_embeddings::Embedding(std::move(title_vec))});

  OnDevicePageClassificationService local_service(&fake_in_process);
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile_.get());
  web_state.SetCurrentURL(url);
  ukm::InitializeSourceUrlRecorderForWebState(&web_state);
  web::FakeNavigationContext navigation_context;
  navigation_context.SetUrl(url);
  navigation_context.SetHasCommitted(true);
  web_state.OnNavigationStarted(&navigation_context);
  web_state.OnNavigationFinished(&navigation_context);
  const ukm::SourceId expected_source_id =
      ukm::GetSourceIdForWebStateDocument(&web_state);

  ukm::TestAutoSetUkmRecorder ukm_recorder;
  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      future;
  local_service.ClassifyWebState(&web_state, future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  using UkmEntry = ukm::builders::PageContentAnnotations2;
  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, expected_source_id);
  EXPECT_FALSE(ukm_recorder.EntryHasMetric(
      entries[0], UkmEntry::kCategoryClassifier_EducationScoreName));
  EXPECT_FALSE(ukm_recorder.EntryHasMetric(
      entries[0], UkmEntry::kCategoryClassifier_ShoppingScoreName));
  const int64_t* travel_score = ukm::TestUkmRecorder::GetEntryMetric(
      entries[0], UkmEntry::kCategoryClassifier_TravelScoreName);
  ASSERT_NE(travel_score, nullptr);
  EXPECT_GE(*travel_score, 0);
  EXPECT_LT(
      *travel_score,
      int64_t{1}
          << page_content_annotations::features::NumBitsForRAPPORMetrics());

  local_service.Shutdown();
  fake_in_process.Shutdown();
}

// Tests that ClassifyWebState records CategoryClassifier.TravelScore UMA
// without emitting sibling score histograms, while still recording UMA and UKM
// for Education and Shopping alongside Travel.
TEST_F(OnDevicePageClassificationServiceTest,
       ClassifyWebStateRecordsTravelScoreHistogram) {
  optimization_guide::TestOptimizationGuideModelProvider model_provider;
  FakeInProcessCategoryClassificationService fake_in_process(&model_provider);
  fake_in_process.set_categories(
      {{page_content_annotations::CategoryType::kTravel, 0.7f}});

  const GURL url("https://example.com/");
  fake_in_process.SetCachedEmbeddingsForTesting(
      url, InProcessCategoryClassificationService::CachedEmbeddings{});

  OnDevicePageClassificationService local_service(&fake_in_process);
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state->SetCurrentURL(url);

  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      future;
  local_service.ClassifyWebState(web_state.get(), future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier.TravelScore",
      70, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "EducationScore",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "ShoppingScore",
      0);

  // Also verify Education and Shopping record both UMA and UKM alongside
  // Travel.
  fake_in_process.set_categories(
      {{page_content_annotations::CategoryType::kEducation, 0.5f},
       {page_content_annotations::CategoryType::kShopping, 0.8f},
       {page_content_annotations::CategoryType::kTravel, 0.7f}});
  base::test::TestFuture<
      const std::optional<std::vector<page_content_annotations::Category>>&>
      mixed_future;
  local_service.ClassifyWebState(web_state.get(), mixed_future.GetCallback());
  EXPECT_TRUE(mixed_future.Get().has_value());

  local_service.Shutdown();
  fake_in_process.Shutdown();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "EducationScore",
      50, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "ShoppingScore",
      80, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier.TravelScore",
      70, 2);
  auto ukm_entries = test_ukm_recorder.GetEntriesByName(
      ukm::builders::PageContentAnnotations2::kEntryName);
  ASSERT_EQ(ukm_entries.size(), 2u);
  EXPECT_TRUE(ukm::TestUkmRecorder::EntryHasMetric(
      ukm_entries[1].get(), ukm::builders::PageContentAnnotations2::
                                kCategoryClassifier_EducationScoreName));
  EXPECT_TRUE(ukm::TestUkmRecorder::EntryHasMetric(
      ukm_entries[1].get(), ukm::builders::PageContentAnnotations2::
                                kCategoryClassifier_ShoppingScoreName));
  EXPECT_TRUE(ukm::TestUkmRecorder::EntryHasMetric(
      ukm_entries[1].get(), ukm::builders::PageContentAnnotations2::
                                kCategoryClassifier_TravelScoreName));
}
}  // namespace
