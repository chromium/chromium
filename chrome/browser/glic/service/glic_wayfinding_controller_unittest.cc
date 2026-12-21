// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_wayfinding_controller.h"

#include <utility>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

using mojom::InvocationSource;

constexpr char kCueResult[] = "Glic.Wayfinding.CueResult";

}  // namespace

// Outside the anonymous namespace so the controller can befriend it.
class GlicWayfindingControllerTest : public testing::Test {
 protected:
  // Registers the profile prefs before `controller_` reads them.
  class RegisteredPrefService
      : public sync_preferences::TestingPrefServiceSyncable {
   public:
    RegisteredPrefService() { prefs::RegisterProfilePrefs(registry()); }
  };

  InvocationSource FirstSource() {
    return static_cast<InvocationSource>(
        pref_service_.GetInteger(prefs::kGlicWayfindingFirstInvocationSource));
  }

  bool UsedSelfStartedOpen() {
    return pref_service_.GetBoolean(prefs::kGlicWayfindingUsedSelfStartedOpen);
  }

  void Invoke(InvocationSource source) { controller_.OnInvoke(source); }

  // Records the result of leaving a panel with the given skip conditions.
  static bool RecordCueResult(GlicWayfindingController& controller,
                              bool promotions_disabled,
                              bool button_shown,
                              bool promo_showing) {
    return controller.RecordCueResult(GlicMetricReporter(nullptr),
                                      promotions_disabled, button_shown,
                                      /*button_can_cue=*/true, promo_showing);
  }

  // Records the result of leaving a panel whose button can't play the cue.
  static bool RecordCueResultForButtonThatCantCue(
      GlicWayfindingController& controller) {
    return controller.RecordCueResult(
        GlicMetricReporter(nullptr), /*promotions_disabled=*/false,
        /*button_shown=*/true, /*button_can_cue=*/false,
        /*promo_showing=*/false);
  }

  // Makes the profile eligible, the way a first right-click open would.
  void MakeEligible() { Invoke(InvocationSource::kWebContentsContextMenuPage); }

  void ExpectCueResult(WayfindingCueResult result) {
    base::HistogramTester histograms;
    EXPECT_EQ(RecordCueResult(controller_,
                              /*promotions_disabled=*/false,
                              /*button_shown=*/true,
                              /*promo_showing=*/false),
              result == WayfindingCueResult::kWouldCue);
    histograms.ExpectUniqueSample(kCueResult, result, 1);
  }

  int cue_count() {
    return pref_service_.GetInteger(prefs::kGlicWayfindingCueCount);
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histograms_;
  RegisteredPrefService pref_service_;
  GlicWayfindingController controller_{&pref_service_,
                                       /*was_opened_before=*/false};
};

namespace {

TEST_F(GlicWayfindingControllerTest, RecordsFirstInvocationSource) {
  Invoke(InvocationSource::kWebContentsContextMenuPage);
  Invoke(InvocationSource::kThreeDotsMenu);
  EXPECT_EQ(FirstSource(), InvocationSource::kWebContentsContextMenuPage);
  EXPECT_FALSE(UsedSelfStartedOpen());
}

TEST_F(GlicWayfindingControllerTest, ExistingUserHasNoFirstInvocationSource) {
  GlicWayfindingController controller(&pref_service_,
                                      /*was_opened_before=*/true);
  controller.OnInvoke(InvocationSource::kWebContentsContextMenuPage);
  EXPECT_EQ(FirstSource(), InvocationSource::kUnsupported);
}

TEST_F(GlicWayfindingControllerTest, RecordsButtonOrHotkeyOpen) {
  for (InvocationSource source :
       {InvocationSource::kTopChromeButton, InvocationSource::kToolbarButton,
        InvocationSource::kNudge, InvocationSource::kOsHotkey}) {
    pref_service_.ClearPref(prefs::kGlicWayfindingUsedSelfStartedOpen);
    Invoke(source);
    EXPECT_TRUE(UsedSelfStartedOpen()) << "source=" << source;
  }
}

TEST_F(GlicWayfindingControllerTest, FirstOpenFromButtonIsNotEligible) {
  Invoke(InvocationSource::kTopChromeButton);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest, ExistingUserIsNotEligible) {
  GlicWayfindingController controller(&pref_service_,
                                      /*was_opened_before=*/true);
  controller.OnInvoke(InvocationSource::kWebContentsContextMenuPage);
  base::HistogramTester histograms;
  RecordCueResult(controller,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true,
                  /*promo_showing=*/false);
  histograms.ExpectUniqueSample(kCueResult, WayfindingCueResult::kNotEligible,
                                1);
}

TEST_F(GlicWayfindingControllerTest, LaterButtonOpenEndsEligibility) {
  MakeEligible();
  Invoke(InvocationSource::kTopChromeButton);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest, LaterOtherOpenKeepsEligibility) {
  MakeEligible();
  Invoke(InvocationSource::kThreeDotsMenu);
  ExpectCueResult(WayfindingCueResult::kWouldCue);
}

TEST_F(GlicWayfindingControllerTest, ButtonToggleWhileShowingEndsEligibility) {
  MakeEligible();
  controller_.OnToggleWhileShowing(InvocationSource::kTopChromeButton);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest, OtherToggleWhileShowingKeepsEligibility) {
  MakeEligible();
  controller_.OnToggleWhileShowing(InvocationSource::kThreeDotsMenu);
  ExpectCueResult(WayfindingCueResult::kWouldCue);
}

TEST_F(GlicWayfindingControllerTest, FirstOpenFromThreeDotsIsNotEligible) {
  Invoke(InvocationSource::kThreeDotsMenu);
  Invoke(InvocationSource::kWebContentsContextMenuPage);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest, TextSelectionRightClickIsEligible) {
  Invoke(InvocationSource::kWebContentsContextMenuTextSelection);
  ExpectCueResult(WayfindingCueResult::kWouldCue);
}

TEST_F(GlicWayfindingControllerTest, EligibleProfileWouldCue) {
  MakeEligible();
  EXPECT_TRUE(RecordCueResult(controller_,
                              /*promotions_disabled=*/false,
                              /*button_shown=*/true,
                              /*promo_showing=*/false));
  histograms_.ExpectUniqueSample(kCueResult, WayfindingCueResult::kWouldCue, 1);
  EXPECT_EQ(cue_count(), 1);
}

TEST_F(GlicWayfindingControllerTest, AtMostOneCuePerDay) {
  MakeEligible();
  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true,
                  /*promo_showing=*/false);
  task_environment_.FastForwardBy(base::Hours(23));
  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true,
                  /*promo_showing=*/false);
  histograms_.ExpectBucketCount(
      kCueResult, WayfindingCueResult::kNotEnoughTimeBetweenCues, 1);
  EXPECT_EQ(cue_count(), 1);

  task_environment_.FastForwardBy(base::Hours(1));
  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true,
                  /*promo_showing=*/false);
  EXPECT_EQ(cue_count(), 2);
}

TEST_F(GlicWayfindingControllerTest, AtMostThreeCuesPerProfile) {
  MakeEligible();
  for (int i = 0; i < 4; ++i) {
    RecordCueResult(controller_,
                    /*promotions_disabled=*/false,
                    /*button_shown=*/true,
                    /*promo_showing=*/false);
    task_environment_.FastForwardBy(base::Days(1));
  }
  histograms_.ExpectBucketCount(kCueResult, WayfindingCueResult::kWouldCue, 3);
  histograms_.ExpectBucketCount(kCueResult,
                                WayfindingCueResult::kProfileCapReached, 1);
  EXPECT_EQ(cue_count(), 3);
}

TEST_F(GlicWayfindingControllerTest, HiddenButtonSkipsWithoutUsingACap) {
  MakeEligible();
  EXPECT_FALSE(RecordCueResult(controller_,
                               /*promotions_disabled=*/false,
                               /*button_shown=*/false,
                               /*promo_showing=*/false));
  histograms_.ExpectUniqueSample(kCueResult, WayfindingCueResult::kButtonHidden,
                                 1);
  EXPECT_EQ(cue_count(), 0);

  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true,
                  /*promo_showing=*/false);
  histograms_.ExpectBucketCount(kCueResult, WayfindingCueResult::kWouldCue, 1);
}

TEST_F(GlicWayfindingControllerTest, ButtonThatCantCueSkipsWithoutUsingACap) {
  MakeEligible();
  EXPECT_FALSE(RecordCueResultForButtonThatCantCue(controller_));
  histograms_.ExpectUniqueSample(kCueResult,
                                 WayfindingCueResult::kButtonCantCue, 1);
  EXPECT_EQ(cue_count(), 0);
}

TEST_F(GlicWayfindingControllerTest, PromoShowingSkipsWithoutUsingACap) {
  MakeEligible();
  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true,
                  /*promo_showing=*/true);
  histograms_.ExpectUniqueSample(kCueResult, WayfindingCueResult::kPromoShowing,
                                 1);
  EXPECT_EQ(cue_count(), 0);

  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true,
                  /*promo_showing=*/false);
  histograms_.ExpectBucketCount(kCueResult, WayfindingCueResult::kWouldCue, 1);
}

TEST_F(GlicWayfindingControllerTest, PromotionsDisabledSkipsWithoutUsingACap) {
  MakeEligible();
  RecordCueResult(controller_,
                  /*promotions_disabled=*/true,
                  /*button_shown=*/true, /*promo_showing=*/false);
  histograms_.ExpectUniqueSample(kCueResult,
                                 WayfindingCueResult::kPromotionsDisabled, 1);
  EXPECT_EQ(cue_count(), 0);

  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true, /*promo_showing=*/false);
  histograms_.ExpectBucketCount(kCueResult, WayfindingCueResult::kWouldCue, 1);
}

TEST_F(GlicWayfindingControllerTest, CapsAreReportedBeforeSkips) {
  MakeEligible();
  RecordCueResult(controller_,
                  /*promotions_disabled=*/false,
                  /*button_shown=*/true, /*promo_showing=*/false);
  RecordCueResult(controller_,
                  /*promotions_disabled=*/true,
                  /*button_shown=*/false, /*promo_showing=*/true);
  histograms_.ExpectBucketCount(
      kCueResult, WayfindingCueResult::kNotEnoughTimeBetweenCues, 1);
  histograms_.ExpectBucketCount(kCueResult, WayfindingCueResult::kButtonHidden,
                                0);

  pref_service_.SetInteger(prefs::kGlicWayfindingCueCount, 3);
  RecordCueResult(controller_,
                  /*promotions_disabled=*/true,
                  /*button_shown=*/false, /*promo_showing=*/true);
  histograms_.ExpectBucketCount(kCueResult,
                                WayfindingCueResult::kProfileCapReached, 1);
}

TEST_F(GlicWayfindingControllerTest, IneligibleIsReportedBeforeSkips) {
  Invoke(InvocationSource::kTopChromeButton);
  RecordCueResult(controller_,
                  /*promotions_disabled=*/true,
                  /*button_shown=*/false,
                  /*promo_showing=*/true);
  histograms_.ExpectUniqueSample(kCueResult, WayfindingCueResult::kNotEligible,
                                 1);
}

TEST_F(GlicWayfindingControllerTest, ShowingUiResetsCuesCountedWithoutUi) {
  pref_service_.SetInteger(prefs::kGlicWayfindingCueCount, 3);
  pref_service_.SetTime(prefs::kGlicWayfindingLastCueTime, base::Time::Now());
  pref_service_.SetBoolean(prefs::kGlicWayfindingCuesCountedWithoutUi, true);

  GlicWayfindingController controller(&pref_service_,
                                      /*was_opened_before=*/false);
  EXPECT_EQ(cue_count(), 0);
  EXPECT_EQ(pref_service_.GetTime(prefs::kGlicWayfindingLastCueTime),
            base::Time());
  EXPECT_FALSE(
      pref_service_.GetBoolean(prefs::kGlicWayfindingCuesCountedWithoutUi));
}

TEST_F(GlicWayfindingControllerTest, CuesCountedWithoutUiStayWhileUiIsOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding, {{"show_ui", "false"}});
  pref_service_.SetInteger(prefs::kGlicWayfindingCueCount, 3);
  pref_service_.SetBoolean(prefs::kGlicWayfindingCuesCountedWithoutUi, true);

  GlicWayfindingController controller(&pref_service_,
                                      /*was_opened_before=*/false);
  EXPECT_EQ(cue_count(), 3);
}

TEST_F(GlicWayfindingControllerTest, CuesCountedWithUiAreNotReset) {
  pref_service_.SetInteger(prefs::kGlicWayfindingCueCount, 2);

  GlicWayfindingController controller(&pref_service_,
                                      /*was_opened_before=*/false);
  EXPECT_EQ(cue_count(), 2);
}

TEST_F(GlicWayfindingControllerTest, DefaultEntryPointsExcludePromotionPage) {
  Invoke(InvocationSource::kPromotionPage);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest,
       PromotionPageEntryPointParamEnablesPromotionPage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding, {{"entry_points", "promotion_page"}});

  Invoke(InvocationSource::kPromotionPage);
  ExpectCueResult(WayfindingCueResult::kWouldCue);
}

TEST_F(GlicWayfindingControllerTest,
       PromotionPageEntryPointParamExcludesRightClick) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding, {{"entry_points", "promotion_page"}});

  Invoke(InvocationSource::kWebContentsContextMenuPage);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest,
       RightClickAndPromotionPageParamEnablesPromotionPage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding,
      {{"entry_points", "right_click_and_promotion_page"}});

  Invoke(InvocationSource::kPromotionPage);
  ExpectCueResult(WayfindingCueResult::kWouldCue);
}

TEST_F(GlicWayfindingControllerTest,
       RightClickAndPromotionPageParamEnablesRightClick) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding,
      {{"entry_points", "right_click_and_promotion_page"}});

  Invoke(InvocationSource::kWebContentsContextMenuPage);
  ExpectCueResult(WayfindingCueResult::kWouldCue);
}

TEST_F(GlicWayfindingControllerTest,
       RightClickAndPromotionPageParamExcludesOtherEntryPoints) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding,
      {{"entry_points", "right_click_and_promotion_page"}});

  Invoke(InvocationSource::kThreeDotsMenu);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest,
       InvalidEntryPointsParamExcludesPromotionPage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding, {{"entry_points", "unknown"}});

  Invoke(InvocationSource::kPromotionPage);
  ExpectCueResult(WayfindingCueResult::kNotEligible);
}

TEST_F(GlicWayfindingControllerTest,
       InvalidEntryPointsParamFallsBackToRightClick) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicAskGeminiWayfinding, {{"entry_points", "unknown"}});

  Invoke(InvocationSource::kWebContentsContextMenuPage);
  ExpectCueResult(WayfindingCueResult::kWouldCue);
}

}  // namespace
}  // namespace glic
