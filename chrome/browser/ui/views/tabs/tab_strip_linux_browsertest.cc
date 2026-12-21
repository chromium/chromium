// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_strip.h"

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/frame/horizontal_tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_unfocus_button.h"
#include "chrome/browser/ui/views/tabs/tab_group_header.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace {

class TabStripFocusModeLinuxBrowserTest : public InProcessBrowserTest {
 public:
  TabStripFocusModeLinuxBrowserTest() {
    feature_list_.InitWithFeatures({features::kTabGroupsFocusing},
                                   {tabs::kTabStripUnification});
  }

 protected:
  TabStrip* tab_strip() {
    return views::AsViewClass<HorizontalTabStripRegionView>(
               BrowserView::GetBrowserViewForBrowser(browser())
                   ->tab_strip_view())
        ->tab_strip();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that legacy TabGroupHeader::IsFrameCondensed(), its top-edge
// hit-testing, and its child TabGroupUnfocusButton follow
// BrowserFrameView::IsFrameCondensed() when Linux system titlebars are toggled
// on a restored window (https://crbug.com/584340748).
IN_PROC_BROWSER_TEST_F(TabStripFocusModeLinuxBrowserTest,
                       TabGroupHeaderIsFrameCondensedMatchesSystemTitlebar) {
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformRuntimeProperties()
           .supports_server_side_window_decorations) {
    GTEST_SKIP() << "The platform does not support system decorations.";
  }

  chrome::AddTabAt(browser(), GURL(), -1, true);
  chrome::AddTabAt(browser(), GURL(), -1, true);
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group = model->AddToNewGroup({1});
  model->EnterFocusMode(group);
  tab_strip()->StopAnimating();
  TabGroupHeader* const header = tab_strip()->group_header(group);
  ASSERT_NE(header, nullptr);
  TabGroupUnfocusButton* const unfocus_chip =
      header->unfocus_chip_for_testing();
  ASSERT_NE(unfocus_chip, nullptr);
  ASSERT_TRUE(unfocus_chip->GetVisible());

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_NE(browser_view, nullptr);
  views::View* const root_view = browser_view->GetWidget()->GetRootView();

  // Custom Chrome frame (restored): not condensed, so y=0 over both the header
  // and its Unfocus button misses while the header center hits. Toggling
  // kUseCustomChromeFrame recreates the frame view, so re-query it after each
  // pref change.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUseCustomChromeFrame,
                                                  true);
  views::test::RunScheduledLayout(browser_view);
  tab_strip()->StopAnimating();
  ASSERT_GT(header->width(), 0);
  ASSERT_GT(header->height(), 0);
  ASSERT_GT(unfocus_chip->width(), 0);
  ASSERT_NE(browser_view->browser_widget()->GetFrameView(), nullptr);
  ASSERT_FALSE(
      browser_view->browser_widget()->GetFrameView()->IsFrameCondensed());
  EXPECT_FALSE(header->IsFrameCondensed());
  EXPECT_FALSE(header->HitTestPoint(gfx::Point(header->width() / 2, 0)));
  EXPECT_TRUE(header->HitTestPoint(
      gfx::Point(header->width() / 2, header->height() / 2)));
  gfx::Point unfocus_top_in_root(unfocus_chip->width() / 2, -unfocus_chip->y());
  views::View::ConvertPointToTarget(unfocus_chip, root_view,
                                    &unfocus_top_in_root);
  EXPECT_NE(root_view->GetEventHandlerForPoint(unfocus_top_in_root),
            unfocus_chip);

  // System titlebar (restored): OpaqueBrowserFrameView reports condensed, so
  // IsFrameCondensed() and y=0 hit-testing extend to the top edge for both the
  // header and its child TabGroupUnfocusButton.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUseCustomChromeFrame,
                                                  false);
  views::test::RunScheduledLayout(browser_view);
  tab_strip()->StopAnimating();
  ASSERT_NE(browser_view->browser_widget()->GetFrameView(), nullptr);
  ASSERT_TRUE(
      browser_view->browser_widget()->GetFrameView()->IsFrameCondensed());
  EXPECT_TRUE(header->IsFrameCondensed());
  EXPECT_TRUE(header->HitTestPoint(gfx::Point(header->width() / 2, 0)));
  EXPECT_TRUE(header->HitTestPoint(
      gfx::Point(header->width() / 2, header->height() / 2)));
  unfocus_top_in_root =
      gfx::Point(unfocus_chip->width() / 2, -unfocus_chip->y());
  views::View::ConvertPointToTarget(unfocus_chip, root_view,
                                    &unfocus_top_in_root);
  EXPECT_EQ(root_view->GetEventHandlerForPoint(unfocus_top_in_root),
            unfocus_chip);
}

}  // namespace
