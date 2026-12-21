// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/horizontal_tab_strip_region_view.h"

#include "base/i18n/base_i18n_switches.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/test_mock_time_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/horizontal_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/horizontal/tab_scroll_button_container.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_bubble_view.h"
#include "chrome/browser/ui/views/tabs/new_tab_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "ui/base/hit_test.h"
#include "ui/base/test/ui_controls.h"
#include "ui/base/ui_base_switches.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test_api.h"
#include "ui/views/view_utils.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chromeos/constants/chromeos_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

class HorizontalTabStripRegionViewBrowserBaseTest
    : public InteractiveBrowserTest {
 public:
  HorizontalTabStripRegionViewBrowserBaseTest() = default;
  HorizontalTabStripRegionViewBrowserBaseTest(const HorizontalTabStripRegionViewBrowserBaseTest&) =
      delete;
  HorizontalTabStripRegionViewBrowserBaseTest& operator=(
      const HorizontalTabStripRegionViewBrowserBaseTest&) = delete;
  ~HorizontalTabStripRegionViewBrowserBaseTest() override = default;

  void SetUp() override { InteractiveBrowserTest::SetUp(); }

  void AppendTab() { chrome::AddTabAt(browser(), GURL(), -1, false); }

  HorizontalTabStripRegionView* tab_strip_region_view() {
    return views::AsViewClass<HorizontalTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  }

  TabStrip* tab_strip() { return tab_strip_region_view()->tab_strip(); }

  views::LabelButton* tab_search_button() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::LabelButton>(
        kTabSearchButtonElementId);
  }

  views::View* new_tab_button() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::View>(
        kNewTabButtonElementId);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class HorizontalTabStripRegionViewBrowserTest : public HorizontalTabStripRegionViewBrowserBaseTest {
 public:
  HorizontalTabStripRegionViewBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlic, features::kGlicRollout,
#if BUILDFLAG(IS_CHROMEOS)
                              chromeos::features::kFeatureManagementGlic
#endif  // BUILDFLAG(IS_CHROMEOS)
        },
        /*disabled_features=*/{features::kGlicLocaleFiltering,
                               features::kGlicCountryFiltering,
                               tabs::kTabStripUnification});
  }
  HorizontalTabStripRegionViewBrowserTest(const HorizontalTabStripRegionViewBrowserTest&) = delete;
  HorizontalTabStripRegionViewBrowserTest& operator=(
      const HorizontalTabStripRegionViewBrowserTest&) = delete;
  ~HorizontalTabStripRegionViewBrowserTest() override = default;
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewBrowserTest, TestForwardFocus) {
  AppendTab();
  AppendTab();
  Tab* tab_0 = tab_strip()->tab_at(0);
  Tab* tab_1 = tab_strip()->tab_at(1);
  Tab* tab_2 = tab_strip()->tab_at(2);

  const auto press_right = [&]() {
    EXPECT_TRUE(tab_strip_region_view()->AcceleratorPressed(
        tab_strip_region_view()->right_key()));
  };
  const auto move_forward_over_tab = [&](Tab* tab) {
    // When skipping over tabs two right presses are needed if the close button
    // is showing.
    if (tab->showing_close_button_for_testing()) {
      press_right();
    }
    press_right();
  };

  // Request focus on the tab strip region view.
  tab_strip_region_view()->RequestFocus();
  EXPECT_TRUE(tab_strip_region_view()->pane_has_focus());

  // The first tab should be active.
  EXPECT_TRUE(tab_0->HasFocus());

  move_forward_over_tab(tab_0);
  EXPECT_TRUE(tab_1->HasFocus());

  move_forward_over_tab(tab_1);
  EXPECT_TRUE(tab_2->HasFocus());

  move_forward_over_tab(tab_2);
  EXPECT_TRUE(new_tab_button()->HasFocus());

  press_right();
  EXPECT_TRUE(tab_search_button()->HasFocus());

  // Focus should cycle back around to tab_0.
  press_right();
  EXPECT_TRUE(tab_0->HasFocus());
  EXPECT_TRUE(tab_strip_region_view()->pane_has_focus());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewBrowserTest, TestReverseFocus) {
  AppendTab();
  AppendTab();
  Tab* tab_0 = tab_strip()->tab_at(0);
  Tab* tab_1 = tab_strip()->tab_at(1);
  Tab* tab_2 = tab_strip()->tab_at(2);

  const auto press_left = [&]() {
    EXPECT_TRUE(tab_strip_region_view()->AcceleratorPressed(
        tab_strip_region_view()->left_key()));
  };
  const auto move_back_to_tab = [&](Tab* tab) {
    // When skipping back to the previous tab two left presses are needed if the
    // close button is showing.
    if (tab->showing_close_button_for_testing()) {
      press_left();
    }
    press_left();
  };

  // Request focus on the tab strip region view.
  tab_strip_region_view()->RequestFocus();
  EXPECT_TRUE(tab_strip_region_view()->pane_has_focus());

  // The first tab should be active.
  EXPECT_TRUE(tab_0->HasFocus());

  // Pressing left should immediately cycle back around to the last button.
  press_left();
  EXPECT_TRUE(tab_search_button()->HasFocus());

  press_left();
  EXPECT_TRUE(new_tab_button()->HasFocus());

  move_back_to_tab(tab_2);
  EXPECT_TRUE(tab_2->HasFocus());

  move_back_to_tab(tab_1);
  EXPECT_TRUE(tab_1->HasFocus());

  move_back_to_tab(tab_0);
  EXPECT_TRUE(tab_0->HasFocus());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewBrowserTest, TestBeginEndFocus) {
  AppendTab();
  AppendTab();
  Tab* tab_0 = tab_strip()->tab_at(0);
  tab_strip()->tab_at(1);
  tab_strip()->tab_at(2);

  // Request focus on the tab strip region view.
  tab_strip_region_view()->RequestFocus();
  EXPECT_TRUE(tab_strip_region_view()->pane_has_focus());

  if (tabs::GetTabSearchPosition(browser()) ==
      tabs::TabSearchPosition::kLeadingHorizontalTabstrip) {
    EXPECT_TRUE(tab_0->HasFocus());

#if !BUILDFLAG(IS_WIN)
    EXPECT_TRUE(tab_strip_region_view()->AcceleratorPressed(
        tab_strip_region_view()->end_key()));
    EXPECT_TRUE(new_tab_button()->HasFocus());
#endif  // !BUILDFLAG(IS_WIN)

    EXPECT_TRUE(tab_strip_region_view()->AcceleratorPressed(
        tab_strip_region_view()->home_key()));
    EXPECT_TRUE(tab_search_button()->HasFocus());
  } else {
    // The first tab should be active.
    EXPECT_TRUE(tab_0->HasFocus());

#if !BUILDFLAG(IS_WIN)
    EXPECT_TRUE(tab_strip_region_view()->AcceleratorPressed(
        tab_strip_region_view()->end_key()));
    EXPECT_TRUE(tab_search_button()->HasFocus());
#endif  // !BUILDFLAG(IS_WIN)

    EXPECT_TRUE(tab_strip_region_view()->AcceleratorPressed(
        tab_strip_region_view()->home_key()));
    EXPECT_TRUE(tab_0->HasFocus());
  }
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewBrowserTest,
                       DefaultTabSearchButtonIsEndAligned) {
  if (tabs::GetTabSearchPosition(browser()) ==
      tabs::TabSearchPosition::kLeadingHorizontalTabstrip) {
    // The tab search button is calculated as controls padding away from the
    // first tab (not including bottom extension width)
    int tab_search_button_expected_end =
        tab_strip_region_view()->tab_strip()->x() +
        TabStyle::Get()->GetBottomExtensionWidth() -
        (2 * GetLayoutConstant(LayoutConstant::kTabStripPadding));

    EXPECT_EQ(tab_search_button()->bounds().right(),
              tab_search_button_expected_end);
  } else {
    const int tab_search_button_expected_end =
        tab_strip_region_view()->GetLocalBounds().right() -
        GetLayoutConstant(LayoutConstant::kTabStripPadding);
    EXPECT_EQ(tab_search_button()->bounds().right(),
              tab_search_button_expected_end);
  }
}

// This test uses both shift+click and shift+ctrl/cmd+click to verify the
// AddSelectionFromAnchorTo function.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewBrowserTest,
                       MultiSelectAcrossNoncontiguousTabs) {
  AppendTab();
  AppendTab();
  AppendTab();
  Tab* tab_0 = tab_strip()->tab_at(0);
  Tab* tab_1 = tab_strip()->tab_at(1);
  Tab* tab_2 = tab_strip()->tab_at(2);
  Tab* tab_3 = tab_strip()->tab_at(3);

  auto click_tab = [](Tab* tab, int flags) {
    const int event_flags = flags | ui::EF_LEFT_MOUSE_BUTTON;
    ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(),
                               gfx::Point(), base::TimeTicks::Now(),
                               event_flags, ui::EF_LEFT_MOUSE_BUTTON);
    tab->OnMousePressed(press_event);
  };
#if BUILDFLAG(IS_MAC)
  const int kPlatformModifier = ui::EF_COMMAND_DOWN;
#else
  const int kPlatformModifier = ui::EF_CONTROL_DOWN;
#endif
  // Establish Tab 2 as an anchor.
  click_tab(tab_2, ui::EF_LEFT_MOUSE_BUTTON);
  EXPECT_FALSE(tab_strip()->IsTabSelected(tab_0));
  EXPECT_FALSE(tab_strip()->IsTabSelected(tab_1));
  EXPECT_TRUE(tab_strip()->IsTabSelected(tab_2));
  EXPECT_FALSE(tab_strip()->IsTabSelected(tab_3));
  EXPECT_TRUE(tab_2->IsActive());

  // Shift click tab_3.
  click_tab(tab_3, ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN);
  EXPECT_FALSE(tab_strip()->IsTabSelected(tab_0));
  EXPECT_FALSE(tab_strip()->IsTabSelected(tab_1));
  EXPECT_TRUE(tab_strip()->IsTabSelected(tab_2));
  EXPECT_TRUE(tab_strip()->IsTabSelected(tab_3));
  EXPECT_TRUE(tab_3->IsActive());

  // Shift + Platform click tab_0.
  click_tab(tab_0,
            ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN | kPlatformModifier);
  EXPECT_TRUE(tab_strip()->IsTabSelected(tab_0));
  EXPECT_TRUE(tab_strip()->IsTabSelected(tab_1));
  EXPECT_TRUE(tab_strip()->IsTabSelected(tab_2));
  EXPECT_TRUE(tab_strip()->IsTabSelected(tab_3));
  EXPECT_TRUE(tab_0->IsActive());
}

class HorizontalTabStripRegionViewTabSearchStartsUnpinned
    : public HorizontalTabStripRegionViewBrowserTest {
 public:
  HorizontalTabStripRegionViewTabSearchStartsUnpinned() = default;
  ~HorizontalTabStripRegionViewTabSearchStartsUnpinned() override = default;

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    HorizontalTabStripRegionViewBrowserTest::SetUpBrowserContextKeyedServices(
        context);
    Profile::FromBrowserContext(context)->GetPrefs()->SetBoolean(
        prefs::kTabSearchPinnedToTabstrip, false);
  }
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTabSearchStartsUnpinned,
                       PinTabSearch) {
  RunTestSequence(EnsureNotPresent(kTabSearchButtonElementId), Do([this]() {
                    browser()->GetProfile()->GetPrefs()->SetBoolean(
                        prefs::kTabSearchPinnedToTabstrip, true);
                  }),
                  WaitForShow(kTabSearchButtonElementId));
}

class HorizontalTabStripRegionViewNewInteractiveUiTest
    : public InteractiveBrowserTest {
 public:
  HorizontalTabStripRegionViewNewInteractiveUiTest()
      : render_mode_resetter_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {
    scoped_feature_list_.InitAndEnableFeature(tabs::kTabStripUnification);
  }
  HorizontalTabStripRegionViewNewInteractiveUiTest(
      const HorizontalTabStripRegionViewNewInteractiveUiTest&) = delete;
  HorizontalTabStripRegionViewNewInteractiveUiTest& operator=(
      const HorizontalTabStripRegionViewNewInteractiveUiTest&) = delete;
  ~HorizontalTabStripRegionViewNewInteractiveUiTest() override = default;

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
  }

  auto SetWindowBounds(const gfx::Rect& bounds) {
    return Do([this, bounds]() { browser()->GetWindow()->SetBounds(bounds); });
  }

  HorizontalTabStripRegionViewNew* horizontal_tab_strip_region_view() {
    auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    return views::AsViewClass<HorizontalTabStripRegionViewNew>(
        browser_view->tab_strip_view());
  }

  TabStripView* tab_strip_view() {
    return views::AsViewClass<TabStripView>(
        horizontal_tab_strip_region_view()->GetTabStripView());
  }

  views::View* scroll_button_container() {
    return tab_strip_view()->GetScrollButtonContainer();
  }

  void AppendTab() {
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
  }

  views::LabelButton* tab_search_button() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::LabelButton>(
        kTabSearchButtonElementId);
  }

  views::View* new_tab_button() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::View>(
        kNewTabButtonElementId);
  }

  TabView* GetTabViewAt(int index) {
    return views::AsViewClass<TabView>(
        horizontal_tab_strip_region_view()->GetTabAnchorView(
            browser()->GetTabStripModel()->GetTabAtIndex(index)->GetHandle()));
  }

  // Adds unpinned tabs until the unpinned tab container is scrollable. Will
  // also add `extra_tabs` tabs after reaching this state. Returns the number of
  // tabs added to reach the scrollable state.
  int AddTabsUntilScrollable(int extra_tabs = 0) {
    auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    views::View* scroll_buttons = scroll_button_container();

    views::test::RunScheduledLayout(browser_view);

    int tabs_added = 0;
    while (!scroll_buttons->GetVisible() && tabs_added < kMaxTabsToAdd) {
      chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
      views::test::RunScheduledLayout(browser_view);
      ++tabs_added;
    }

    for (int i = 0; i < extra_tabs; ++i) {
      chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
    }
    views::test::RunScheduledLayout(browser_view);
    return tabs_added;
  }

  // Adds unpinned tabs until the tab strip is scrollable, then removes tabs
  // until it is no longer scrollable (i.e. just before overflowing).
  void AddTabsUntilNearlyScrollable() {
    AddTabsUntilScrollable();
    auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    auto* const model = browser()->GetTabStripModel();
    while (scroll_button_container()->GetVisible() && model->count() > 1) {
      model->CloseWebContentsAt(model->count() - 1,
                                TabCloseTypes::CLOSE_USER_GESTURE);
      views::test::RunScheduledLayout(browser_view);
    }
  }

  void AddPinnedTabsUntilScrollable() {
    auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    views::View* scroll_buttons = scroll_button_container();

    views::test::RunScheduledLayout(browser_view);

    int tabs_added = 0;
    while (!scroll_buttons->GetVisible() && tabs_added < kMaxTabsToAdd) {
      chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
      browser()->GetTabStripModel()->SetTabPinned(
          browser()->GetTabStripModel()->count() - 1, true);
      views::test::RunScheduledLayout(browser_view);
      ++tabs_added;
    }
  }

  // Checks if the unpinned tab at `index` is visible in the unpinned scroll
  // view.
  bool IsTabVisible(int index) {
    views::ScrollView* scroll_view =
        tab_strip_view()->unpinned_tabs_scroll_view();
    views::View* tab =
        tab_strip_view()->GetUnpinnedTabsContainer()->children()[index];
    return scroll_view->GetVisibleRect().Intersects(tab->bounds());
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  gfx::AnimationTestApi::RenderModeResetter render_mode_resetter_;
  static constexpr int kMaxTabsToAdd = 100;
};

class HorizontalTabStripRegionViewNewRTLInteractiveUiTest
    : public HorizontalTabStripRegionViewNewInteractiveUiTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    HorizontalTabStripRegionViewNewInteractiveUiTest::SetUpCommandLine(
        command_line);
    command_line->AppendSwitchASCII(::switches::kForceUIDirection,
                                    ::switches::kForceDirectionRTL);
    command_line->AppendSwitchASCII(::switches::kForceTextDirection,
                                    ::switches::kForceDirectionRTL);
  }
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ScrollButtonsHiddenWhenTabsFit) {
  for (int i = 0; i < 4; ++i) {
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
  }
  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      EnsureNotPresent(TabScrollButtonContainer::kTabScrollButtonContainer));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ScrollButtonsShowOnTabsOverflowAndHideWhenTabsFitAgain) {
  base::UserActionTester user_action_tester;
  AddTabsUntilScrollable();
  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      Do([&user_action_tester]() {
        EXPECT_GE(user_action_tester.GetActionCount(
                      "HorizontalTabStrip.ScrollButtons.Visible"),
                  1);
      }),
      Do([this]() {
        auto* const model = browser()->GetTabStripModel();
        while (model->count() > 1) {
          model->CloseWebContentsAt(model->count() - 1,
                                    TabCloseTypes::CLOSE_USER_GESTURE);
        }
      }),
      WaitForHide(TabScrollButtonContainer::kTabScrollButtonContainer),
      Do([&user_action_tester]() {
        EXPECT_GE(user_action_tester.GetActionCount(
                      "HorizontalTabStrip.ScrollButtons.Hidden"),
                  1);
      }));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ScrollButtonsRespondToWindowResize) {
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->SetBounds(
      gfx::Rect(100, 100, 700, 600));
  AddTabsUntilScrollable();

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      SetWindowBounds(gfx::Rect(100, 100, 1200, 800)),
      WaitForHide(TabScrollButtonContainer::kTabScrollButtonContainer),
      SetWindowBounds(gfx::Rect(100, 100, 700, 600)),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      SetWindowBounds(gfx::Rect(100, 100, 1200, 800)),
      WaitForHide(TabScrollButtonContainer::kTabScrollButtonContainer));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ScrollsToActiveTabWhenScrollButtonsAppear) {
  AddTabsUntilNearlyScrollable();

  auto* const model = browser()->GetTabStripModel();
  const int active_tab_index = model->count() - 1;
  model->ActivateTabAt(active_tab_index);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kActiveTabVisibleObserver);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      EnsureNotPresent(TabScrollButtonContainer::kTabScrollButtonContainer),
      PollState(
          kActiveTabVisibleObserver,
          base::BindRepeating(
              &HorizontalTabStripRegionViewNewInteractiveUiTest::IsTabVisible,
              base::Unretained(this), active_tab_index)),
      WaitForState(kActiveTabVisibleObserver, true),
      Do([this]() { AddTabsUntilScrollable(); }),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      // The active tab at the end should be scrolled into view rather than
      // covered by the newly shown scroll buttons.
      WaitForState(kActiveTabVisibleObserver, true));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ScrollButtonsShowOnOverflowWithPinnedTabs) {
  // Add unpinned tabs and pinned tabs. The pinned tabs
  // should cause the unpinned tabs container to overflow.
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->SetBounds(
      gfx::Rect(100, 100, 1000, 800));

  AddTabsUntilNearlyScrollable();
  AddPinnedTabsUntilScrollable();

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      Do([this]() {
        auto* const model = browser()->GetTabStripModel();
        for (int i = model->IndexOfFirstNonPinnedTab() - 1; i >= 0; --i) {
          model->CloseWebContentsAt(i, /*close_types=*/0);
        }
      }),
      WaitForHide(TabScrollButtonContainer::kTabScrollButtonContainer));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ClickHorizontalScrollButtons) {
  base::HistogramTester histogram_tester;

  // We set the window size and number of tabs explicitly so that
  // first and last tabs are scrolled into and out of view.
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->SetBounds(
      gfx::Rect(10, 10, 1000, 780));

  AddTabsUntilScrollable(/*extra_tabs=*/10);
  browser()->GetTabStripModel()->ActivateTabAt(0);

  const int last_tab_index = browser()->GetTabStripModel()->count() - 1;

  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kFirstTabVisibleObserver);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kLastTabVisibleObserver);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      PollState(
          kFirstTabVisibleObserver,
          base::BindRepeating(
              &HorizontalTabStripRegionViewNewInteractiveUiTest::IsTabVisible,
              base::Unretained(this), 0)),
      PollState(
          kLastTabVisibleObserver,
          base::BindRepeating(
              &HorizontalTabStripRegionViewNewInteractiveUiTest::IsTabVisible,
              base::Unretained(this), last_tab_index)),
      WaitForState(kFirstTabVisibleObserver, true),
      WaitForState(kLastTabVisibleObserver, false),
      CheckViewProperty(TabScrollButtonContainer::kStartScrollButton,
                        &views::View::GetEnabled, false),
      CheckViewProperty(TabScrollButtonContainer::kEndScrollButton,
                        &views::View::GetEnabled, true),
      // After scrolling to the end, last tab should be scrolled into view and
      // first tab should no longer be visible.
      PressButton(TabScrollButtonContainer::kEndScrollButton),
      WaitForState(kFirstTabVisibleObserver, false),
      WaitForState(kLastTabVisibleObserver, true),
      CheckViewProperty(TabScrollButtonContainer::kStartScrollButton,
                        &views::View::GetEnabled, true),
      CheckViewProperty(TabScrollButtonContainer::kEndScrollButton,
                        &views::View::GetEnabled, false),
      // We should be in previous state.
      PressButton(TabScrollButtonContainer::kStartScrollButton),
      WaitForState(kFirstTabVisibleObserver, true),
      WaitForState(kLastTabVisibleObserver, false),
      CheckViewProperty(TabScrollButtonContainer::kStartScrollButton,
                        &views::View::GetEnabled, false),
      CheckViewProperty(TabScrollButtonContainer::kEndScrollButton,
                        &views::View::GetEnabled, true),
      Do([&histogram_tester]() {
        histogram_tester.ExpectBucketCount(
            "TabStrip.Horizontal.ScrollSource",
            tabs::HorizontalTabStripScrollSource::kButtons, 2);
      }));
}

// TODO(crbug.com/596575529): Re-enable once flakiness on Win ASan is fixed.
#if BUILDFLAG(IS_WIN) && defined(ADDRESS_SANITIZER)
#define MAYBE_FullPageScrollMaintainsFrameOfReferenceTab \
  DISABLED_FullPageScrollMaintainsFrameOfReferenceTab
#else
#define MAYBE_FullPageScrollMaintainsFrameOfReferenceTab \
  FullPageScrollMaintainsFrameOfReferenceTab
#endif
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       MAYBE_FullPageScrollMaintainsFrameOfReferenceTab) {
  // Set the window size explicitly so we have a known viewport size.
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->SetBounds(
      gfx::Rect(10, 10, 1000, 780));

  // Add tabs until the container becomes scrollable, then add the same number
  // of tabs again so that the content fills the viewport twice.
  const int tabs_added = AddTabsUntilScrollable();
  for (int i = 0; i < tabs_added; ++i) {
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
  }
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  browser()->GetTabStripModel()->ActivateTabAt(0);

  const int total_tabs = browser()->GetTabStripModel()->count();

  // Find the last tab index that is visible in the initial view before
  // scrolling.
  int last_visible_tab_before_scroll = -1;
  for (int i = 0; i < total_tabs; ++i) {
    if (IsTabVisible(i)) {
      last_visible_tab_before_scroll = i;
    } else {
      break;
    }
  }

  ASSERT_GT(last_visible_tab_before_scroll, 0);
  ASSERT_LT(last_visible_tab_before_scroll, total_tabs - 1);

  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kFirstTabVisibleObserver);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kFrameOfReferenceTabVisibleObserver);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      PollState(
          kFirstTabVisibleObserver,
          base::BindRepeating(
              &HorizontalTabStripRegionViewNewInteractiveUiTest::IsTabVisible,
              base::Unretained(this), 0)),
      PollState(
          kFrameOfReferenceTabVisibleObserver,
          base::BindRepeating(
              &HorizontalTabStripRegionViewNewInteractiveUiTest::IsTabVisible,
              base::Unretained(this), last_visible_tab_before_scroll)),
      // Initially, first tab and the frame-of-reference tab are visible.
      WaitForState(kFirstTabVisibleObserver, true),
      WaitForState(kFrameOfReferenceTabVisibleObserver, true),
      // Scroll right by one full page increment.
      PressButton(TabScrollButtonContainer::kEndScrollButton),
      // The first tab should have scrolled out of view.
      WaitForState(kFirstTabVisibleObserver, false),
      // The last tab from the previous page should still be showing to provide
      // a frame of reference.
      WaitForState(kFrameOfReferenceTabVisibleObserver, true),
      // Scroll back left by one full page increment.
      PressButton(TabScrollButtonContainer::kStartScrollButton),
      // First tab and frame of reference tab should be visible again.
      WaitForState(kFirstTabVisibleObserver, true),
      WaitForState(kFrameOfReferenceTabVisibleObserver, true));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       DirectScrollLogsScrollSourceHistogram) {
  base::HistogramTester histogram_tester;
  AddTabsUntilScrollable(10);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      Do([this]() {
        BrowserView* const browser_view =
            BrowserView::GetBrowserViewForBrowser(browser());
        views::View* const unpinned_container =
            tab_strip_view()->GetUnpinnedTabsContainer();
        const gfx::Point location = views::View::ConvertPointToTarget(
            unpinned_container, browser_view->GetWidget()->GetRootView(),
            unpinned_container->GetLocalBounds().CenterPoint());
        ui::MouseWheelEvent wheel_event(
            gfx::Vector2d(0, -ui::MouseWheelEvent::kWheelDelta), location,
            gfx::Point(), base::TimeTicks::Now(), /*flags=*/0,
            /*changed_button_flags=*/0);
        browser_view->GetWidget()->GetRootView()->OnMouseWheel(wheel_event);
      }),
      Do([&histogram_tester]() {
  // On Linux, mouse wheel events over the horizontal tab strip are
  // intercepted by BrowserRootView to switch tabs
  // (kScrollEventChangesTab).
#if BUILDFLAG(IS_LINUX)
        constexpr int kExpectedCount = 0;
#else
        constexpr int kExpectedCount = 1;
#endif
        histogram_tester.ExpectBucketCount(
            "TabStrip.Horizontal.ScrollSource",
            tabs::HorizontalTabStripScrollSource::kTouchpadOrMouseWheel,
            kExpectedCount);
      }));
}

// On Linux, scrolling over the tab strip navigates between tabs. Wheel events
// should not directly scroll the ScrollView, as active tab changes handle
// keeping the active tab in view.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       WheelScrollChangesTabWithoutScrollingScrollView) {
  if (!browser_defaults::kScrollEventChangesTab) {
    GTEST_SKIP() << "Test does not apply to this platform.";
  }

  AddTabsUntilScrollable(10);
  browser()->GetTabStripModel()->ActivateTabAt(0);

  auto send_wheel_event = [this](int y_offset) {
    return Do([this, y_offset]() {
      BrowserView* const browser_view =
          BrowserView::GetBrowserViewForBrowser(browser());
      views::View* const root_view = browser_view->GetWidget()->GetRootView();
      views::ScrollView* const scroll_view =
          tab_strip_view()->unpinned_tabs_scroll_view();
      const gfx::Point scroll_view_center =
          scroll_view->GetLocalBounds().CenterPoint();
      const gfx::Point location = views::View::ConvertPointToTarget(
          scroll_view, root_view, scroll_view_center);
      const gfx::Point root_location =
          views::View::ConvertPointToScreen(scroll_view, scroll_view_center);

      ui::MouseWheelEvent wheel_event(gfx::Vector2d(0, y_offset), location,
                                      root_location, base::TimeTicks::Now(),
                                      /*flags=*/0, /*changed_button_flags=*/0);
      root_view->OnMouseWheel(wheel_event);
      views::test::RunScheduledLayout(browser_view);
    });
  };

  auto active_tab_index = [this]() {
    return browser()->GetTabStripModel()->active_index();
  };

  auto scroll_offset_x = [this]() {
    return tab_strip_view()->unpinned_tabs_scroll_view()->GetVisibleRect().x();
  };

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      Check([this]() {
        views::View* const root_view =
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetWidget()
                ->GetRootView();
        views::ScrollView* const scroll_view =
            tab_strip_view()->unpinned_tabs_scroll_view();
        const gfx::Point location = views::View::ConvertPointToTarget(
            scroll_view, root_view,
            scroll_view->GetLocalBounds().CenterPoint());
        return scroll_view->Contains(
            root_view->GetEventHandlerForPoint(location));
      }),
      CheckResult(active_tab_index, 0), CheckResult(scroll_offset_x, 0),
      // Scrolling less than the threshold should not change tabs or scroll.
      send_wheel_event(-ui::MouseWheelEvent::kWheelDelta / 4),
      CheckResult(active_tab_index, 0), CheckResult(scroll_offset_x, 0),
      // Scrolling past the threshold switches to the next tab without
      // scrolling the scroll view.
      send_wheel_event(-ui::MouseWheelEvent::kWheelDelta / 4),
      CheckResult(active_tab_index, 1), CheckResult(scroll_offset_x, 0),
      // A full wheel scroll advances to the next tab without scrolling.
      send_wheel_event(-ui::MouseWheelEvent::kWheelDelta),
      CheckResult(active_tab_index, 2), CheckResult(scroll_offset_x, 0));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       GestureScrollLogsScrollSourceHistogram) {
  base::HistogramTester histogram_tester;
  AddTabsUntilScrollable(10);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      Do([this]() {
        BrowserView* const browser_view =
            BrowserView::GetBrowserViewForBrowser(browser());
        views::View* const unpinned_container =
            tab_strip_view()->GetUnpinnedTabsContainer();
        const gfx::Point location = views::View::ConvertPointToTarget(
            unpinned_container, browser_view->GetWidget()->GetRootView(),
            unpinned_container->GetLocalBounds().CenterPoint());

        ui::GestureEventDetails details(ui::EventType::kGestureScrollBegin);
        ui::GestureEvent gesture_event(location.x(), location.y(), /*flags=*/0,
                                       base::TimeTicks::Now(), details);
        browser_view->GetWidget()->OnGestureEvent(&gesture_event);
      }),
      Do([&histogram_tester]() {
        histogram_tester.ExpectBucketCount(
            "TabStrip.Horizontal.ScrollSource",
            tabs::HorizontalTabStripScrollSource::kTouchpadOrMouseWheel, 1);
      }));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ScrollableHistogramLogsIsScrollableState) {
  auto task_runner = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
  tab_strip_view()
      ->unpinned_tab_scrollable_state_recorder_for_testing()
      ->SetTaskRunnerForTesting(task_runner);
  base::HistogramTester histogram_tester;

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      // Fast forward 5 minutes when tabs fit (not scrollable).
      Do([&task_runner, &histogram_tester]() {
        task_runner->FastForwardBy(base::Minutes(5));
        histogram_tester.ExpectBucketCount("TabStrip.Horizontal.IsScrollable",
                                           false, 1);
      }),
      // Add tabs until scrollable.
      Do([this]() { AddTabsUntilScrollable(10); }),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      // Fast forward 5 minutes when tabs overflow (scrollable).
      Do([&task_runner, &histogram_tester]() {
        task_runner->FastForwardBy(base::Minutes(5));
        histogram_tester.ExpectBucketCount("TabStrip.Horizontal.IsScrollable",
                                           true, 1);
      }));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ScrollButtonsRespectPinnedPref) {
  AddTabsUntilScrollable(10);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      Do([this]() {
        browser()->GetProfile()->GetPrefs()->SetBoolean(
            prefs::kTabScrollButtonsPinnedToTabstrip, false);
      }),
      WaitForHide(TabScrollButtonContainer::kTabScrollButtonContainer),
      Do([this]() {
        browser()->GetProfile()->GetPrefs()->SetBoolean(
            prefs::kTabScrollButtonsPinnedToTabstrip, true);
      }),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer));
}

// Disabled on macOS as context menu kombucha tests are flaky on that platform.
#if BUILDFLAG(IS_MAC)
#define MAYBE_UnpinScrollButtonsFromContextMenu \
  DISABLED_UnpinScrollButtonsFromContextMenu
#else
#define MAYBE_UnpinScrollButtonsFromContextMenu \
  UnpinScrollButtonsFromContextMenu
#endif
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       MAYBE_UnpinScrollButtonsFromContextMenu) {
  base::UserActionTester user_action_tester;
  AddTabsUntilScrollable(10);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      MoveMouseTo(TabScrollButtonContainer::kStartScrollButton),
      ClickMouse(ui_controls::RIGHT),
      WaitForShow(TabScrollButtonContainer::kUnpinMenuItem),
      SelectMenuItem(TabScrollButtonContainer::kUnpinMenuItem),
      WaitForHide(TabScrollButtonContainer::kTabScrollButtonContainer),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetBoolean(
                prefs::kTabScrollButtonsPinnedToTabstrip);
          },
          false),
      Do([&user_action_tester]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "TabScrollButton.ContextMenu.Unpinned"));
      }));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewRTLInteractiveUiTest,
                       ClickHorizontalScrollButtonsRTL) {
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->SetBounds(
      gfx::Rect(10, 10, 1000, 780));
  AddTabsUntilScrollable(/*extra_tabs=*/10);
  browser()->GetTabStripModel()->ActivateTabAt(0);

  const int last_tab_index = browser()->GetTabStripModel()->count() - 1;

  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kFirstTabVisibleObserver);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kLastTabVisibleObserver);

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      PollState(
          kFirstTabVisibleObserver,
          base::BindRepeating(
              &HorizontalTabStripRegionViewNewInteractiveUiTest::IsTabVisible,
              base::Unretained(this), 0)),
      PollState(
          kLastTabVisibleObserver,
          base::BindRepeating(
              &HorizontalTabStripRegionViewNewInteractiveUiTest::IsTabVisible,
              base::Unretained(this), last_tab_index)),
      WaitForState(kFirstTabVisibleObserver, true),
      WaitForState(kLastTabVisibleObserver, false),
      CheckViewProperty(TabScrollButtonContainer::kStartScrollButton,
                        &views::View::GetEnabled, true),
      CheckViewProperty(TabScrollButtonContainer::kEndScrollButton,
                        &views::View::GetEnabled, false),
      // After scrolling to the left, last tab should be scrolled into view and
      // first tab should no longer be visible. Note we are in RTL.
      PressButton(TabScrollButtonContainer::kStartScrollButton),
      WaitForState(kFirstTabVisibleObserver, false),
      WaitForState(kLastTabVisibleObserver, true),
      CheckViewProperty(TabScrollButtonContainer::kStartScrollButton,
                        &views::View::GetEnabled, false),
      CheckViewProperty(TabScrollButtonContainer::kEndScrollButton,
                        &views::View::GetEnabled, true),
      PressButton(TabScrollButtonContainer::kEndScrollButton),
      // We should be in previous state.
      WaitForState(kFirstTabVisibleObserver, true),
      WaitForState(kLastTabVisibleObserver, false),
      CheckViewProperty(TabScrollButtonContainer::kStartScrollButton,
                        &views::View::GetEnabled, true),
      CheckViewProperty(TabScrollButtonContainer::kEndScrollButton,
                        &views::View::GetEnabled, false));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       HoverCardDismissedWhenHoveringScrollButtons) {
  AddTabsUntilScrollable();

  constexpr char kFirstTabName[] = "FirstTab";
  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      EnsurePresent(kNewTabButtonElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      MoveMouseTo(kNewTabButtonElementId),
      NameDescendantViewByType<TabView>(kTabStripRegionElementId, kFirstTabName,
                                        0),
      MoveMouseTo(kFirstTabName),
      WaitForShow(TabHoverCardBubbleView::kHoverCardBubbleElementId),
      MoveMouseTo(TabScrollButtonContainer::kStartScrollButton),
      WaitForHide(TabHoverCardBubbleView::kHoverCardBubbleElementId),
      MoveMouseTo(kFirstTabName),
      WaitForShow(TabHoverCardBubbleView::kHoverCardBubbleElementId),
      MoveMouseTo(TabScrollButtonContainer::kEndScrollButton),
      WaitForHide(TabHoverCardBubbleView::kHoverCardBubbleElementId));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       HoverCardDismissedWhenFocusingScrollButtons) {
  AddTabsUntilScrollable();

  constexpr char kFirstTabName[] = "FirstTab";
  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      WaitForShow(TabScrollButtonContainer::kTabScrollButtonContainer),
      NameDescendantViewByType<TabView>(kTabStripRegionElementId, kFirstTabName,
                                        0),
      WithView(kFirstTabName,
               [](views::View* view) {
                 view->GetFocusManager()->SetFocusedView(view);
                 EXPECT_TRUE(view->HasFocus());
               }),
      WaitForShow(TabHoverCardBubbleView::kHoverCardBubbleElementId),
      WithView(TabScrollButtonContainer::kEndScrollButton,
               [](views::View* view) {
                 view->GetFocusManager()->SetFocusedView(view);
                 EXPECT_TRUE(view->HasFocus());
               }),
      WaitForHide(TabHoverCardBubbleView::kHoverCardBubbleElementId));
}

// Verify tab strip draggable bounds extend across the available region space to
// the control buttons even if tabs don't currently fill that space.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       TabStripDraggableBoundsReservesTrailingControls) {
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->SetBounds(
      gfx::Rect(100, 100, 1000, 700));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      EnsurePresent(kNewTabButtonElementId), Do([this]() {
        auto* const region_view = horizontal_tab_strip_region_view();
        ASSERT_NE(nullptr, region_view);

        const gfx::Rect draggable_bounds =
            region_view->GetTabStripDraggableBounds();
        const gfx::Rect tab_strip_bounds =
            tab_strip_view()->GetBoundsInScreen();
        const gfx::Rect region_bounds = region_view->GetBoundsInScreen();

        // Draggable bounds should start at the leading edge of the tab strip.
        EXPECT_EQ(draggable_bounds.x(), tab_strip_bounds.x());
        EXPECT_EQ(draggable_bounds.y(), tab_strip_bounds.y());
        EXPECT_EQ(draggable_bounds.height(), tab_strip_bounds.height());

        // Draggable bounds should extend past the current tab strip width into
        // available region space.
        EXPECT_GT(draggable_bounds.width(), tab_strip_bounds.width());

        // Draggable bounds stop before the end of the region, leaving room
        // for trailing controls (grab handle, NTB, etc).
        EXPECT_LT(draggable_bounds.right(), region_bounds.right());
      }));
}

// Verify tab strip draggable bounds extend across the available region space to
// the control buttons even if tabs don't currently fill that space in RTL.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewRTLInteractiveUiTest,
                       TabStripDraggableBoundsReservesTrailingControlsRTL) {
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->SetBounds(
      gfx::Rect(100, 100, 1000, 700));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  RunTestSequence(
      EnsurePresent(kTabStripRegionElementId),
      EnsurePresent(kNewTabButtonElementId), Do([this]() {
        auto* const region_view = horizontal_tab_strip_region_view();
        ASSERT_NE(nullptr, region_view);

        const gfx::Rect draggable_bounds =
            region_view->GetTabStripDraggableBounds();
        const gfx::Rect tab_strip_bounds =
            tab_strip_view()->GetBoundsInScreen();
        const gfx::Rect region_bounds = region_view->GetBoundsInScreen();

        // In RTL, the draggable bounds right edge aligns with the tab strip's
        // right edge.
        EXPECT_EQ(draggable_bounds.right(), tab_strip_bounds.right());
        EXPECT_EQ(draggable_bounds.y(), tab_strip_bounds.y());
        EXPECT_EQ(draggable_bounds.height(), tab_strip_bounds.height());

        // Draggable bounds should extend to the left beyond the current tab
        // strip into available space.
        EXPECT_LT(draggable_bounds.x(), tab_strip_bounds.x());

        // Draggable bounds save room for trailing controls on the left.
        EXPECT_GT(draggable_bounds.x(), region_bounds.x());
      }));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       UnpinAndPinTabSearch) {
  RunTestSequence(WaitForShow(kTabSearchButtonElementId), Do([this]() {
                    browser()->GetProfile()->GetPrefs()->SetBoolean(
                        prefs::kTabSearchPinnedToTabstrip, false);
                  }),
                  WaitForHide(kTabSearchButtonElementId), Do([this]() {
                    browser()->GetProfile()->GetPrefs()->SetBoolean(
                        prefs::kTabSearchPinnedToTabstrip, true);
                  }),
                  WaitForShow(kTabSearchButtonElementId));
}

class HorizontalTabStripRegionViewNewTabSearchStartsUnpinned
    : public HorizontalTabStripRegionViewNewInteractiveUiTest {
 public:
  HorizontalTabStripRegionViewNewTabSearchStartsUnpinned() = default;
  ~HorizontalTabStripRegionViewNewTabSearchStartsUnpinned() override = default;

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    HorizontalTabStripRegionViewNewInteractiveUiTest::
        SetUpBrowserContextKeyedServices(context);
    Profile::FromBrowserContext(context)->GetPrefs()->SetBoolean(
        prefs::kTabSearchPinnedToTabstrip, false);
  }
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewTabSearchStartsUnpinned,
                       PinTabSearch) {
  RunTestSequence(EnsureNotPresent(kTabSearchButtonElementId), Do([this]() {
                    browser()->GetProfile()->GetPrefs()->SetBoolean(
                        prefs::kTabSearchPinnedToTabstrip, true);
                  }),
                  WaitForShow(kTabSearchButtonElementId));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       TestForwardFocus) {
  AppendTab();
  AppendTab();
  browser()->GetTabStripModel()->ActivateTabAt(1);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  HorizontalTabStripRegionViewNew* region_view =
      horizontal_tab_strip_region_view();
  TabView* tab_0 = GetTabViewAt(0);
  TabView* tab_1 = GetTabViewAt(1);
  TabView* tab_2 = GetTabViewAt(2);
  ASSERT_TRUE(tab_0);
  ASSERT_TRUE(tab_1);
  ASSERT_TRUE(tab_2);
  ASSERT_TRUE(new_tab_button());
  ASSERT_TRUE(tab_search_button());

  const auto press_right = [&]() {
    EXPECT_TRUE(region_view->AcceleratorPressed(region_view->right_key()));
  };
  const auto move_forward_over_tab = [&](TabView* tab) {
    // When skipping over tabs two right presses are needed if the close button
    // is showing.
    if (tab->close_button_for_testing()->GetVisible()) {
      press_right();
    }
    press_right();
  };

  region_view->RequestFocus();
  EXPECT_TRUE(region_view->pane_has_focus());
  EXPECT_TRUE(tab_1->HasFocus());

  move_forward_over_tab(tab_1);
  EXPECT_TRUE(tab_2->HasFocus());

  move_forward_over_tab(tab_2);
  EXPECT_TRUE(new_tab_button()->HasFocus());

  // Advancing past the last view cycles back to the first focusable view.
  press_right();
  EXPECT_TRUE(tab_search_button()->HasFocus());
  EXPECT_TRUE(region_view->pane_has_focus());

  press_right();
  EXPECT_TRUE(tab_0->HasFocus());

  move_forward_over_tab(tab_0);
  EXPECT_TRUE(tab_1->HasFocus());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       TestReverseFocus) {
  AppendTab();
  AppendTab();
  browser()->GetTabStripModel()->ActivateTabAt(1);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  HorizontalTabStripRegionViewNew* region_view =
      horizontal_tab_strip_region_view();
  TabView* tab_0 = GetTabViewAt(0);
  TabView* tab_1 = GetTabViewAt(1);
  TabView* tab_2 = GetTabViewAt(2);
  ASSERT_TRUE(tab_0);
  ASSERT_TRUE(tab_1);
  ASSERT_TRUE(tab_2);
  ASSERT_TRUE(new_tab_button());
  ASSERT_TRUE(tab_search_button());

  const auto press_left = [&]() {
    EXPECT_TRUE(region_view->AcceleratorPressed(region_view->left_key()));
  };
  const auto move_back_to_tab = [&](TabView* tab) {
    // When skipping back to the previous tab two left presses are needed if the
    // close button is showing.
    if (tab->close_button_for_testing()->GetVisible()) {
      press_left();
    }
    press_left();
  };

  region_view->RequestFocus();
  EXPECT_TRUE(region_view->pane_has_focus());
  EXPECT_TRUE(tab_1->HasFocus());

  move_back_to_tab(tab_0);
  EXPECT_TRUE(tab_0->HasFocus());

  press_left();
  EXPECT_TRUE(tab_search_button()->HasFocus());

  // Reversing past the first view cycles around to the last view.
  press_left();
  EXPECT_TRUE(new_tab_button()->HasFocus());

  move_back_to_tab(tab_2);
  EXPECT_TRUE(tab_2->HasFocus());

  move_back_to_tab(tab_1);
  EXPECT_TRUE(tab_1->HasFocus());
  EXPECT_TRUE(region_view->pane_has_focus());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       TestBeginEndFocus) {
  AppendTab();
  AppendTab();
  browser()->GetTabStripModel()->ActivateTabAt(1);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  HorizontalTabStripRegionViewNew* region_view =
      horizontal_tab_strip_region_view();
  TabView* tab_1 = GetTabViewAt(1);
  ASSERT_TRUE(tab_1);
  ASSERT_TRUE(new_tab_button());
  ASSERT_TRUE(tab_search_button());

  region_view->RequestFocus();
  EXPECT_TRUE(region_view->pane_has_focus());
  EXPECT_TRUE(tab_1->HasFocus());

#if !BUILDFLAG(IS_WIN)
  EXPECT_TRUE(region_view->AcceleratorPressed(region_view->end_key()));
  EXPECT_TRUE(new_tab_button()->HasFocus());
#endif  // !BUILDFLAG(IS_WIN)

  EXPECT_TRUE(region_view->AcceleratorPressed(region_view->home_key()));
  EXPECT_TRUE(tab_search_button()->HasFocus());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewInteractiveUiTest,
                       ClickNewTabButtonTopEdgeInFullscreen) {
  auto get_top_center_in_ncv = [](views::View* button) {
    const gfx::Rect bounds = button->GetBoundsInScreen();
    gfx::Point point(bounds.CenterPoint().x(), bounds.y());
    views::View::ConvertPointFromScreen(button->GetWidget()->non_client_view(),
                                        &point);
    return point;
  };
  auto get_top_center_in_root = [](views::View* button) {
    gfx::Point point(button->width() / 2, 0);
    views::View::ConvertPointToTarget(
        button, button->GetWidget()->GetRootView(), &point);
    return point;
  };
#if BUILDFLAG(IS_LINUX)
  {
    auto widget_waiter =
        ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser());
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        prefs::kUseCustomChromeFrame, true);
    widget_waiter.Wait();
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
  }
#endif

  // Outside fullscreen/maximized mode, the space directly above the NTB
  // belongs to the window caption/frame rather than the button.
  RunTestSequence(
      EnsurePresent(kNewTabButtonElementId),
      CheckView(kNewTabButtonElementId,
                [this, &get_top_center_in_ncv,
                 &get_top_center_in_root](views::View* button) {
                  BrowserView* const browser_view =
                      BrowserView::GetBrowserViewForBrowser(browser());
                  auto* const region_view = horizontal_tab_strip_region_view();
                  gfx::Point top_center_in_region(button->width() / 2, 0);
                  views::View::ConvertPointToTarget(button, region_view,
                                                    &top_center_in_region);
                  views::Widget* const widget = button->GetWidget();
                  return !browser_view->browser_widget()
                              ->GetFrameView()
                              ->IsFrameCondensed() &&
                         region_view->IsPositionInWindowCaption(
                             top_center_in_region) &&
                         widget->GetRootView()->GetEventHandlerForPoint(
                             get_top_center_in_root(button)) != button &&
                         widget->non_client_view()->NonClientHitTest(
                             get_top_center_in_ncv(button)) != HTCLIENT;
                }));

  // Enter fullscreen while keeping browser chrome visible. Wait for async
  // widget requests outside RunTestSequence() so Wayland/X11 finish
  // configuring and committing the fullscreen window geometry before mouse
  // emulation runs.
  {
    auto widget_waiter =
        ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser());
    BrowserWindowFullscreenController::From(browser())
        ->set_should_hide_ui_for_fullscreen_for_testing(false);
    ui_test_utils::ToggleFullscreenModeAndWait(browser());
    widget_waiter.Wait();
  }
#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, entering fullscreen starts a slide-out animation for
  // TopContainerView unless a reveal lock is held.
  std::unique_ptr<ImmersiveRevealedLock> revealed_lock =
      ImmersiveModeController::From(browser())->GetRevealedLock(
          ImmersiveModeController::ANIMATE_REVEAL_NO);
#endif  // BUILDFLAG(IS_CHROMEOS)
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  RunTestSequence(
      WaitForShow(kNewTabButtonElementId),
      CheckView(kNewTabButtonElementId,
                [this, &get_top_center_in_ncv,
                 &get_top_center_in_root](views::View* button) {
                  BrowserView* const browser_view =
                      BrowserView::GetBrowserViewForBrowser(browser());
                  auto* const region_view = horizontal_tab_strip_region_view();
                  gfx::Point top_center_in_region(button->width() / 2, 0);
                  views::View::ConvertPointToTarget(button, region_view,
                                                    &top_center_in_region);
                  views::Widget* const widget = button->GetWidget();
                  // On macOS immersive fullscreen, the tab strip is hosted in
                  // a TYPE_POPUP overlay widget that has no NonClientView.
                  const bool ncv_hit_ok =
                      !widget->non_client_view() ||
                      widget->non_client_view()->NonClientHitTest(
                          get_top_center_in_ncv(button)) == HTCLIENT;
                  return browser_view->browser_widget()
                             ->GetFrameView()
                             ->IsFrameCondensed() &&
                         !region_view->IsPositionInWindowCaption(
                             top_center_in_region) &&
                         widget->GetRootView()->GetEventHandlerForPoint(
                             get_top_center_in_root(button)) == button &&
                         ncv_hit_ok;
                }),
#if BUILDFLAG(IS_MAC)
      // In macOS immersive fullscreen, tab_overlay_widget_'s content NSView is
      // reparented into NSToolbarFullScreenWindow while tab_window_ ignores
      // mouse events, so InteractiveMouseTestApi targeting
      // widget->GetNativeWindow() cannot deliver OS clicks to the overlay.
      // Dispatch through the widget's root view directly at the top center.
      WithView(kNewTabButtonElementId,
               [&get_top_center_in_root](views::View* button) {
                 const gfx::Point point = get_top_center_in_root(button);
                 ui::MouseEvent press(ui::EventType::kMousePressed, point,
                                      point, ui::EventTimeForNow(),
                                      ui::EF_LEFT_MOUSE_BUTTON,
                                      ui::EF_LEFT_MOUSE_BUTTON);
                 button->GetWidget()->OnMouseEvent(&press);
                 ui::MouseEvent release(ui::EventType::kMouseReleased, point,
                                        point, ui::EventTimeForNow(),
                                        ui::EF_LEFT_MOUSE_BUTTON,
                                        ui::EF_LEFT_MOUSE_BUTTON);
                 button->GetWidget()->OnMouseEvent(&release);
               }),
#else
      MoveMouseTo(kNewTabButtonElementId,
                  base::BindOnce([](ui::TrackedElement* element) {
                    const gfx::Rect bounds = element->GetScreenBounds();
                    return gfx::Point(bounds.CenterPoint().x(), bounds.y());
                  })),
      ClickMouse(),
#endif
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  2));
}
