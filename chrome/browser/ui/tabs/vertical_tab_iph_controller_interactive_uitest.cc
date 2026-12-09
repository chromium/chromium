// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/common/user_education_storage_service.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/test/browser_test.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "url/gurl.h"

namespace {

struct DirectEntryVariantTestCase {
  const char* variant_param;
  int expected_title_id;
};

}  // namespace

class VerticalTabIphControllerInteractiveUiTest
    : public InteractiveFeaturePromoTest {
 public:
  VerticalTabIphControllerInteractiveUiTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromosWithParams(
            {{feature_engagement::kIPHVerticalTabstripTutorialFeature,
              {{"x_min_tabs_for_promo", "2"}}}})) {}
  ~VerticalTabIphControllerInteractiveUiTest() override = default;
};

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       ShowsPromoWithoutShrinkageWhenMinTabsBelow20) {
  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
      }),
      WaitForPromo(feature_engagement::kIPHVerticalTabstripTutorialFeature));
}

class VerticalTabIphDirectEntryInteractiveUiTest
    : public InteractiveFeaturePromoTest,
      public testing::WithParamInterface<DirectEntryVariantTestCase> {
 public:
  VerticalTabIphDirectEntryInteractiveUiTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromosWithParams(
            {{feature_engagement::kIPHVerticalTabstripTutorialFeature,
              {{"x_min_tabs_for_promo", "2"},
               {"x_iph_variant", GetParam().variant_param}}}})) {}
  ~VerticalTabIphDirectEntryInteractiveUiTest() override = default;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    VerticalTabIphDirectEntryInteractiveUiTest,
    testing::Values(
        DirectEntryVariantTestCase{"try_moving",
                                   IDS_VERTICAL_TABS_IPH_TRY_MOVING_TITLE},
        DirectEntryVariantTestCase{"see_more_titles",
                                   IDS_VERTICAL_TABS_IPH_SEE_MORE_TITLES_TITLE},
        DirectEntryVariantTestCase{"crowded_tabs",
                                   IDS_VERTICAL_TABS_IPH_CROWDED_TABS_TITLE}));

IN_PROC_BROWSER_TEST_P(VerticalTabIphDirectEntryInteractiveUiTest,
                       ShowsDirectEntryCopyAndSwitchesOnClick) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
      }),
      WaitForPromo(feature_engagement::kIPHVerticalTabstripTutorialFeature),
      CheckViewProperty(
          user_education::HelpBubbleView::kTitleTextIdForTesting,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(GetParam().expected_title_id)),
      CheckViewProperty(
          user_education::HelpBubbleView::kBodyTextIdForTesting,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_VERTICAL_TABS_IPH_SWITCH_BODY)),
      CheckViewProperty(
          user_education::HelpBubbleView::kDefaultButtonIdForTesting,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_VERTICAL_TABS_IPH_TRY_IT_NOW_BUTTON)),
      CheckViewProperty(
          user_education::HelpBubbleView::kFirstNonDefaultButtonIdForTesting,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_NO_THANKS)),
      PressDefaultPromoButton(),
      CheckResult(
          [this]() {
            return tabs::VerticalTabStripStateController::From(browser())
                ->ShouldDisplayVerticalTabs();
          },
          true),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetBoolean(
                prefs::kVerticalTabsEnabled);
          },
          true),
      CheckResult(
          [this]() {
            const auto data =
                UserEducationServiceFactory::GetForBrowserContext(
                    browser()->GetProfile())
                    ->user_education_storage_service()
                    .ReadPromoData(feature_engagement::
                                       kIPHVerticalTabstripTutorialFeature);
            return data.has_value() && data->is_dismissed &&
                   data->last_dismissed_by ==
                       user_education::FeaturePromoClosedReason::kAction;
          },
          true));

  histogram_tester.ExpectBucketCount("TabStrip.Vertical.EnteredMode",
                                     tabs::VerticalTabStripEntryPoint::kIph, 1);
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("SwitchToVerticalTabStrip_FromIph"));
}
