// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"

namespace glic {

class GlicNudgeControllerBrowserTest : public GlicBrowserTest {
 public:
  GlicNudgeControllerBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{contextual_cueing::kContextualCueingV2,
                               features::kGlicHorizontalTabToolbarButton});
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    scoped_glic_bypass_.emplace();
    GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);

    ASSERT_TRUE(tab_strip_action_container());
  }

  void TearDownOnMainThread() override {
    scoped_glic_bypass_.reset();
    GlicBrowserTest::TearDownOnMainThread();
  }

  GlicNudgeController* nudge_controller() {
    return GlicNudgeController::From(GetBrowser());
  }

  TabStripActionContainer* tab_strip_action_container() {
    return BrowserElementsViews::From(GetBrowser())
        ->GetViewAs<TabStripActionContainer>(kTabStripActionContainerElementId);
  }

 private:
  std::optional<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNudgeControllerBrowserTest, ShowsTabStripNudge) {
  content::WebContents* web_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();

  EXPECT_FALSE(tab_strip_action_container()->GetIsShowingGlicNudge());
  nudge_controller()->UpdateNudgeLabel(web_contents, "Nudge Label",
                                       "Prompt Suggestion", std::nullopt,
                                       base::DoNothing());

  EXPECT_TRUE(tab_strip_action_container()->GetIsShowingGlicNudge());
}

IN_PROC_BROWSER_TEST_F(GlicNudgeControllerBrowserTest, HidesTabStripNudge) {
  content::WebContents* web_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();

  EXPECT_FALSE(tab_strip_action_container()->GetIsShowingGlicNudge());
  nudge_controller()->UpdateNudgeLabel(web_contents, "Nudge Label",
                                       "Prompt Suggestion", std::nullopt,
                                       base::DoNothing());

  EXPECT_TRUE(tab_strip_action_container()->GetIsShowingGlicNudge());

  nudge_controller()->UpdateNudgeLabel(
      web_contents, std::string(), std::nullopt,
      GlicNudgeActivity::kNudgeDismissed, base::DoNothing());
  EXPECT_FALSE(tab_strip_action_container()->GetIsShowingGlicNudge());
}

class GlicNudgeControllerWarmingBrowserTest
    : public GlicNudgeControllerBrowserTest {
 public:
  GlicNudgeControllerWarmingBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicWarmOnNudge,
                              features::kGlicAnchorEntryPointForOnboardedUsers},
        /*disabled_features=*/{contextual_cueing::kContextualCueingV2,
                               features::kGlicWarming,
                               features::kGlicHorizontalTabToolbarButton});
  }

  void SetUp() override {
    ForceConnectionTypeForTesting(
        net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI);
    GlicNudgeControllerBrowserTest::SetUp();
  }

  void TearDown() override {
    GlicNudgeControllerBrowserTest::TearDown();
    ForceConnectionTypeForTesting(std::nullopt);
  }

  bool IsWarmed() {
    return coordinator()
        .GetWebContentsWarmingPoolForTesting()
        .HasWarmedContainerForTesting();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNudgeControllerWarmingBrowserTest,
                       WarmsOnNudgeShownWhenFeatureEnabled) {
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(IsWarmed());

  content::WebContents* web_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();
  nudge_controller()->UpdateNudgeLabel(web_contents, "Nudge Label",
                                       "Prompt Suggestion", std::nullopt,
                                       base::DoNothing());

  EXPECT_TRUE(tab_strip_action_container()->GetIsShowingGlicNudge());
  EXPECT_TRUE(base::test::RunUntil([this]() { return IsWarmed(); }));

  histogram_tester.ExpectBucketCount("Glic.Prewarming.ChecksResult.Nudge",
                                     GlicPrewarmingChecksResult::kSuccess, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kNudge, 1);
}

class GlicNudgeControllerWarmingDisabledBrowserTest
    : public GlicNudgeControllerBrowserTest {
 public:
  GlicNudgeControllerWarmingDisabledBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicAnchorEntryPointForOnboardedUsers},
        /*disabled_features=*/{
            contextual_cueing::kContextualCueingV2, features::kGlicWarmOnNudge,
            features::kGlicWarming, features::kGlicHorizontalTabToolbarButton});
  }

  void SetUp() override {
    ForceConnectionTypeForTesting(
        net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI);
    GlicNudgeControllerBrowserTest::SetUp();
  }

  void TearDown() override {
    GlicNudgeControllerBrowserTest::TearDown();
    ForceConnectionTypeForTesting(std::nullopt);
  }

  bool IsWarmed() {
    return coordinator()
        .GetWebContentsWarmingPoolForTesting()
        .HasWarmedContainerForTesting();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNudgeControllerWarmingDisabledBrowserTest,
                       DoesNotWarmOnNudgeShownWhenFeatureDisabled) {
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(IsWarmed());

  content::WebContents* web_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();
  nudge_controller()->UpdateNudgeLabel(web_contents, "Nudge Label",
                                       "Prompt Suggestion", std::nullopt,
                                       base::DoNothing());

  EXPECT_TRUE(tab_strip_action_container()->GetIsShowingGlicNudge());

  WaitForDuration(base::Milliseconds(200));
  EXPECT_FALSE(IsWarmed());

  histogram_tester.ExpectTotalCount("Glic.Prewarming.ChecksResult.Nudge", 0);
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kNudge, 0);
}

}  // namespace glic
