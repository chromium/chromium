// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/optimization_guide/optimization_guide_web_contents_observer.h"

#include <memory>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/optimization_guide/core/hints/optimization_guide_navigation_data.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/test/navigation_simulator.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace optimization_guide {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;

class OptimizationGuideWebContentsObserverTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    feature_list_.InitAndEnableFeature(features::kOptimizationHints);
    ChromeRenderViewHostTestHarness::SetUp();

    mock_optimization_guide_keyed_service_ =
        static_cast<NiceMock<MockOptimizationGuideKeyedService>*>(
            OptimizationGuideKeyedServiceFactory::GetInstance()
                ->SetTestingFactoryAndUse(
                    profile(),
                    base::BindRepeating([](content::BrowserContext* context)
                                            -> std::unique_ptr<KeyedService> {
                      return std::make_unique<
                          NiceMock<MockOptimizationGuideKeyedService>>();
                    })));
    OptimizationGuideWebContentsObserver::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    mock_optimization_guide_keyed_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  NiceMock<MockOptimizationGuideKeyedService>* mock_service() {
    return mock_optimization_guide_keyed_service_;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<NiceMock<MockOptimizationGuideKeyedService>>
      mock_optimization_guide_keyed_service_ = nullptr;
};

TEST_F(OptimizationGuideWebContentsObserverTest,
       NotifyNavigationFinishDestroysWebContents) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  const GURL url("https://example.com/");
  base::RunLoop run_loop;

  EXPECT_CALL(*mock_service(), OnNavigationStartOrRedirect(_))
      .WillOnce([](OptimizationGuideNavigationData* navigation_data) {
        navigation_data->set_registered_optimization_types({proto::NOSCRIPT});
      });
  EXPECT_CALL(*mock_service(), OnNavigationFinish(ElementsAre(url)))
      .WillOnce([this, &run_loop](const std::vector<GURL>&) {
        DeleteContents();
        run_loop.Quit();
      });

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             url);
  run_loop.Run();

  EXPECT_EQ(nullptr, web_contents());
  EXPECT_EQ(1u,
            ukm_recorder
                .GetEntriesByName(ukm::builders::OptimizationGuide::kEntryName)
                .size());
}

TEST_F(OptimizationGuideWebContentsObserverTest,
       NotifyNavigationFinishStoresNavigationDataUntilFlushed) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  const GURL url("https://example.com/");
  base::RunLoop run_loop;

  EXPECT_CALL(*mock_service(), OnNavigationStartOrRedirect(_))
      .WillOnce([](OptimizationGuideNavigationData* navigation_data) {
        navigation_data->set_registered_optimization_types({proto::NOSCRIPT});
      });
  EXPECT_CALL(*mock_service(), OnNavigationFinish(ElementsAre(url)))
      .WillOnce([&run_loop](const std::vector<GURL>&) { run_loop.Quit(); });

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             url);
  run_loop.Run();

  EXPECT_TRUE(
      ukm_recorder
          .GetEntriesByName(ukm::builders::OptimizationGuide::kEntryName)
          .empty());

  OptimizationGuideWebContentsObserver::FromWebContents(web_contents())
      ->FlushLastNavigationData();
  EXPECT_EQ(1u,
            ukm_recorder
                .GetEntriesByName(ukm::builders::OptimizationGuide::kEntryName)
                .size());
}

}  // namespace
}  // namespace optimization_guide
