// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/tab_group_header.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace {

constexpr char kWorkHeaderName[] = "WorkGroupHeader";

class TabGroupFocusIphInteractiveUiTest
    : public InteractiveFeaturePromoTest,
      public testing::WithParamInterface<bool> {
 public:
  TabGroupFocusIphInteractiveUiTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHTabGroupsUnfocusingFeature,
             feature_engagement::kIPHTabGroupsNonGroupFocusingFeature})) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kTabGroupsFocusing,
         {{features::kTabGroupsUnfocusingIphPromoDelay.name, "0ms"}}},
        {features::kNonGroupFocus, {}},
    };
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam()) {
      enabled_features.push_back({tabs::kTabStripUnification, {}});
    } else {
      disabled_features.push_back(tabs::kTabStripUnification);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  ~TabGroupFocusIphInteractiveUiTest() override = default;

  auto NameGroupHeader(tab_groups::TabGroupId group_id,
                       const char* element_name) {
    return NameDescendantView(
        kBrowserViewElementId, element_name,
        base::BindRepeating(
            [](tab_groups::TabGroupId group_id, const views::View* view) {
              if (const auto* header =
                      views::AsViewClass<TabGroupHeader>(view)) {
                return header->group() == group_id;
              }
              if (const auto* header_view =
                      views::AsViewClass<TabGroupHeaderView>(view)) {
                return header_view->group() == group_id;
              }
              return false;
            },
            group_id));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that exiting focus mode on a permanent group does not mark
// IPH_TabGroupsNonGroupFocusingFeature as used (crbug.com/594667536).
IN_PROC_BROWSER_TEST_P(TabGroupFocusIphInteractiveUiTest,
                       NonGroupPromoShowsAfterUnfocusingPermanentGroup) {
  TabStripModel* const model = browser()->GetTabStripModel();

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  ASSERT_EQ(2, model->count());
  const tab_groups::TabGroupId work_group = model->AddToNewGroup({0});
  model->ChangeTabGroupVisuals(
      work_group, tab_groups::TabGroupVisualData(
                      u"Work", tab_groups::TabGroupColorId::kBlue));

  RunTestSequence(
      WaitForShow(kTabGroupHeaderElementId),
      NameGroupHeader(work_group, kWorkHeaderName),
      Do([model, work_group]() { model->EnterFocusMode(work_group); }),
      WaitForPromo(feature_engagement::kIPHTabGroupsUnfocusingFeature),
      PressButton(kUnfocusTabGroupButtonElementId),
      WaitForHide(kUnfocusTabGroupButtonElementId),
      Do([model]() { model->EnterFocusMode(std::vector<int>{1}); }),
      Do([this]() {
        chrome::NewTab(browser(), NewTabTypes::kNewTabCommand);
        chrome::NewTab(browser(), NewTabTypes::kNewTabCommand);
      }),
      WaitForPromo(feature_engagement::kIPHTabGroupsNonGroupFocusingFeature),
      WaitForHide(kWorkHeaderName),
      CheckPromoActive(feature_engagement::kIPHTabGroupsNonGroupFocusingFeature,
                       true));
}

// Verifies that IPH_TabGroupsNonGroupFocusingFeature anchors to the focused
// ephemeral group's header.
IN_PROC_BROWSER_TEST_P(TabGroupFocusIphInteractiveUiTest,
                       NonGroupPromoAnchorsToFocusedHeaderDuringAnimation) {
  TabStripModel* const model = browser()->GetTabStripModel();
  BrowserUserEducationInterface::From(browser())->NotifyFeaturePromoFeatureUsed(
      feature_engagement::kIPHTabGroupsUnfocusingFeature,
      FeaturePromoFeatureUsedAction::kIgnorePromoIfPresent);

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  ASSERT_EQ(4, model->count());
  const tab_groups::TabGroupId work_group = model->AddToNewGroup({0});
  model->ChangeTabGroupVisuals(
      work_group, tab_groups::TabGroupVisualData(
                      u"Work", tab_groups::TabGroupColorId::kBlue));

  RunTestSequence(
      WaitForShow(kTabGroupHeaderElementId),
      NameGroupHeader(work_group, kWorkHeaderName),
      Do([model]() { model->EnterFocusMode(std::vector<int>{1, 2, 3}); }),
      WaitForPromo(feature_engagement::kIPHTabGroupsNonGroupFocusingFeature),
      WaitForHide(kWorkHeaderName),
      CheckPromoActive(feature_engagement::kIPHTabGroupsNonGroupFocusingFeature,
                       true));
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabGroupFocusIphInteractiveUiTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "UnifiedTabStrip"
                                             : "LegacyTabStrip";
                         });

}  // namespace
