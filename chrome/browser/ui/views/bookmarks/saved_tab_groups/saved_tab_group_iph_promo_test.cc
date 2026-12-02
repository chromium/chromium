// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "chrome/test/user_education/interactive_feature_promo_test_common.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/test/browser_test.h"
#include "ui/base/interaction/interactive_test.h"

class SavedTabGroupV2PromoTest : public InteractiveFeaturePromoTest {
 public:
  SavedTabGroupV2PromoTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHTabGroupsSaveV2CloseGroupFeature})) {}

  ~SavedTabGroupV2PromoTest() override = default;

  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTest::SetUpOnMainThread();
    ASSERT_TRUE(tab_groups::WaitForTabGroupSyncServiceInitialized(
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(
            browser()->GetProfile())));
  }

  auto TriggerPromo() {
    auto steps = Steps(
        Do([this]() {
          tab_groups::TabGroupSyncService* service =
              tab_groups::TabGroupSyncServiceFactory::GetForProfile(
                  browser()->GetProfile());
          ASSERT_TRUE(service);

          chrome::AddTabAt(browser(), GURL(), 0, true);
          chrome::AddTabAt(browser(), GURL(), 1, true);
          tab_groups::TabGroupId group_id =
              browser()->GetTabStripModel()->AddToNewGroup({0});

          tab_groups::SavedTabGroupUtils::RemoveGroupFromTabstrip(browser(),
                                                                  group_id);
        }),
        WaitForPromo(feature_engagement::kIPHTabGroupsSaveV2CloseGroupFeature));
    AddDescriptionPrefix(steps, "SaveAndCloseGroup()");
    return steps;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SavedTabGroupV2PromoTest,
                       TestShowingIPHOnSavedTabGroupBar) {
  // Show the SavedTabGroupBar and the BookmarkBar.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  const bool original_stgb_pref =
      prefs->GetBoolean(bookmarks::prefs::kShowTabGroupsInBookmarkBar);
  prefs->SetBoolean(bookmarks::prefs::kShowTabGroupsInBookmarkBar, true);

  RunTestSequence(
      TriggerPromo(), PressButton(kToolbarAppMenuButtonElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting));

  // reset the pref to the expected_value.
  prefs->SetBoolean(bookmarks::prefs::kShowTabGroupsInBookmarkBar,
                    original_stgb_pref);
}

IN_PROC_BROWSER_TEST_F(SavedTabGroupV2PromoTest,
                       TestShowingIPHWithoutSavedTabGroupBar) {
  // Show the SavedTabGroupBar and the BookmarkBar.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  const bool original_stgb_pref =
      prefs->GetBoolean(bookmarks::prefs::kShowTabGroupsInBookmarkBar);
  prefs->SetBoolean(bookmarks::prefs::kShowTabGroupsInBookmarkBar, false);

  RunTestSequence(
      TriggerPromo(), PressButton(kToolbarAppMenuButtonElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting));

  // reset the pref to the expected_value.
  prefs->SetBoolean(bookmarks::prefs::kShowTabGroupsInBookmarkBar,
                    original_stgb_pref);
}
