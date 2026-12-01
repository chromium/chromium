// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_content_annotations/page_embeddings_dark_experiment_service_factory.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/page_content_annotations/page_embeddings_dark_experiment_service.h"
#include "chrome/browser/page_content_annotations/page_embeddings_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/page_content_annotations/content/page_embeddings_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace page_content_annotations {

class PageEmbeddingsDarkExperimentServiceFactoryTest : public testing::Test {
 protected:
  std::unique_ptr<TestingProfile> CreateProfileWithMockEmbeddingsService() {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        PageEmbeddingsServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<PageEmbeddingsService>(
              /*page_content_extraction_service=*/nullptr);
        }));
    return builder.Build();
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(PageEmbeddingsDarkExperimentServiceFactoryTest,
       ReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kPageEmbeddingsDarkExperiment);

  std::unique_ptr<TestingProfile> profile =
      CreateProfileWithMockEmbeddingsService();
  EXPECT_EQ(nullptr, PageEmbeddingsDarkExperimentServiceFactory::GetForProfile(
                         profile.get()));
}

TEST_F(PageEmbeddingsDarkExperimentServiceFactoryTest,
       ReturnsNullForOffTheRecordProfile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPageEmbeddingsDarkExperiment);

  std::unique_ptr<TestingProfile> profile =
      CreateProfileWithMockEmbeddingsService();
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(nullptr, PageEmbeddingsDarkExperimentServiceFactory::GetForProfile(
                         otr_profile));
}

TEST_F(PageEmbeddingsDarkExperimentServiceFactoryTest,
       ReturnsNullWhenPageEmbeddingsServiceIsNull) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPageEmbeddingsDarkExperiment);

  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      PageEmbeddingsServiceFactory::GetInstance(),
      base::BindRepeating([](content::BrowserContext* context)
                              -> std::unique_ptr<KeyedService> {
        return nullptr;
      }));
  std::unique_ptr<TestingProfile> profile = builder.Build();

  EXPECT_EQ(nullptr, PageEmbeddingsDarkExperimentServiceFactory::GetForProfile(
                         profile.get()));
}

TEST_F(PageEmbeddingsDarkExperimentServiceFactoryTest,
       CreatesContinuousModeService) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kPageEmbeddingsDarkExperiment, {{"mode", "continuous"}});

  std::unique_ptr<TestingProfile> profile =
      CreateProfileWithMockEmbeddingsService();
  PageEmbeddingsDarkExperimentService* service =
      PageEmbeddingsDarkExperimentServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(nullptr, service);
  EXPECT_EQ(PageEmbeddingsService::kContinuous, service->GetUsageMode());
}

TEST_F(PageEmbeddingsDarkExperimentServiceFactoryTest,
       CreatesOnDemandModeService) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kPageEmbeddingsDarkExperiment, {{"mode", "ondemand"}});

  std::unique_ptr<TestingProfile> profile =
      CreateProfileWithMockEmbeddingsService();
  PageEmbeddingsDarkExperimentService* service =
      PageEmbeddingsDarkExperimentServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(nullptr, service);
  EXPECT_EQ(PageEmbeddingsService::kOnDemand, service->GetUsageMode());
}

}  // namespace page_content_annotations
