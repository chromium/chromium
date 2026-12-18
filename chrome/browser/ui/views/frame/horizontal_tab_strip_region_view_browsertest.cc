// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/horizontal_tab_strip_region_view.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tabs/fake_base_tab_strip_controller.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_button.h"
#include "chrome/browser/ui/views/tabs/new_tab_button.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "components/user_manager/user_names.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

class LayoutWaiter : public views::ViewObserver {
 public:
  explicit LayoutWaiter(views::View* view) : view_(view) {
    view_->AddObserver(this);
  }
  ~LayoutWaiter() override {
    if (view_) {
      view_->RemoveObserver(this);
    }
  }

  void Wait() {
    // The view can be null if it's deleted before Wait() is called.
    if (!view_) {
      return;
    }
    run_loop_.Run();
  }

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed_view) override {
    // Quit the run loop when the observed view's bounds change.
    run_loop_.Quit();
  }

  void OnViewIsDeleting(views::View* observed_view) override {
    // If the view is deleted while we're waiting, stop observing and
    // ensure we don't try to access it later.
    view_ = nullptr;
    run_loop_.Quit();
  }

 private:
  raw_ptr<views::View> view_ = nullptr;
  base::RunLoop run_loop_;
};

// HorizontalTabStripRegionViewTestBase contains no test cases.
class HorizontalTabStripRegionViewTest : public InProcessBrowserTest {
 public:
  HorizontalTabStripRegionViewTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED)) {
    feature_list_.InitAndDisableFeature(tabs::kTabStripUnification);
  }
  HorizontalTabStripRegionViewTest(const HorizontalTabStripRegionViewTest&) = delete;
  HorizontalTabStripRegionViewTest& operator=(const HorizontalTabStripRegionViewTest&) = delete;
  ~HorizontalTabStripRegionViewTest() override = default;

  void SetUp() override {
    InProcessBrowserTest::SetUp();

    // Prevent hover cards from appearing when the mouse is over the tab. Tests
    // don't typically account for this possibly, so it can cause unrelated
    // tests to fail due to tab data not being set. See crbug.com/40672885.
    Tab::SetShowHoverCardOnMouseHoverForTesting(false);
  }

  void TearDown() override {
    InProcessBrowserTest::TearDown();
    Tab::SetShowHoverCardOnMouseHoverForTesting(true);
  }

 protected:
  HorizontalTabStripRegionView* tab_strip_region_view() {
    return views::AsViewClass<HorizontalTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  }

  TabStrip* tab_strip() { return tab_strip_region_view()->tab_strip(); }

  TabStripModel* tab_strip_model() { return browser()->GetTabStripModel(); }

  views::View* new_tab_button() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::View>(
        kNewTabButtonElementId);
  }

  views::View* reserved_grab_handle_space() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::View>(
        kTabStripFrameGrabHandleElementId);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
};

// TODO(crbug.com/41493572): Skip for now due to test failing when CR2023
// enabled.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest,
                       DISABLED_GrabHandleSpaceStaysVisible) {
  const int kTabStripRegionViewWidth = 500;
  tab_strip_region_view()->SetBounds(0, 0, kTabStripRegionViewWidth, 20);

  for (int i = 0; i < 100; ++i) {
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, i == 0);
    {
      LayoutWaiter waiter(
          tab_strip()->tab_at(tab_strip()->GetModelCount() - 1));
      RunScheduledLayouts();
      waiter.Wait();
    }
    EXPECT_LE(reserved_grab_handle_space()->bounds().right(),
              kTabStripRegionViewWidth);
  }
}

// TODO(crbug.com/41493572): Skip for now due to test failing when CR2023
// enabled.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest,
                       DISABLED_NewTabButtonStaysVisible) {
  const int kTabStripRegionViewWidth = 500;
  tab_strip_region_view()->SetBounds(0, 0, kTabStripRegionViewWidth, 20);

  for (int i = 0; i < 100; ++i) {
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, i == 0);
    {
      LayoutWaiter waiter(
          tab_strip()->tab_at(tab_strip()->GetModelCount() - 1));
      RunScheduledLayouts();
      waiter.Wait();
    }
    EXPECT_LE(new_tab_button()->bounds().right(), kTabStripRegionViewWidth);
  }
}

// TODO(crbug.com/41493572): Skip for now due to test failing when CR2023
// enabled.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest,
                       DISABLED_NewTabButtonRightOfTabs) {
  const int kTabStripRegionViewWidth = 500;
  tab_strip_region_view()->SetBounds(0, 0, kTabStripRegionViewWidth, 20);

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);

  {
    LayoutWaiter waiter(tab_strip()->tab_at(tab_strip()->GetModelCount() - 1));
    RunScheduledLayouts();
    waiter.Wait();
  }

  EXPECT_EQ(new_tab_button()->bounds().x(),
            tab_strip()->tab_at(0)->bounds().right());
}

// TODO(crbug.com/41496209): Skip for now due to test failing when CR2023
// enabled.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest, DISABLED_NewTabButtonInkDrop) {
  constexpr int kTabStripRegionViewWidth = 500;
  tab_strip_region_view()->SetBounds(
      0, 0, kTabStripRegionViewWidth,
      GetLayoutConstant(LayoutConstant::kTabStripHeight));

  // Add a few tabs and simulate the new tab button's ink drop animation. This
  // should not cause any crashes since the ink drop layer size as well as the
  // ink drop container size should remain equal to the new tab button visible
  // bounds size. https://crbug.com/40563841.
  auto* button = static_cast<TabStripControlButton*>(new_tab_button());
  for (int i = 0; i < 10; ++i) {
    button->AnimateToStateForTesting(views::InkDropState::ACTION_TRIGGERED);
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
    {
      LayoutWaiter waiter(
          tab_strip()->tab_at(tab_strip()->GetModelCount() - 1));
      RunScheduledLayouts();
      waiter.Wait();
    }
    button->AnimateToStateForTesting(views::InkDropState::HIDDEN);
  }
}

// We want to make sure that the following children views sits flush with the
// top of tab strip region view:
// * tab strip
// * new tab button
// This is important in ensuring that we maximise the targetable area of these
// views when the tab strip is flush with the top of the screen when the window
// is maximized (Fitt's Law).
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest,
                       ChildrenAreFlushWithTopOfTabStripRegionView) {
  tab_strip_region_view()->SetBounds(0, 0, 1000, 100);
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);

  {
    LayoutWaiter waiter(tab_strip()->tab_at(tab_strip()->GetModelCount() - 1));
    RunScheduledLayouts();
    waiter.Wait();
  }

  // The tab strip should sit flush with the top of the
  // |tab_strip_region_view()|.
  gfx::Point tab_strip_origin(tab_strip()->bounds().origin());
  views::View::ConvertPointToTarget(tab_strip(), tab_strip_region_view(),
                                    &tab_strip_origin);
  EXPECT_EQ(0, tab_strip_origin.y());

  // The new tab button should sit flush with the top of the
  // |tab_strip_region_view()|.
  gfx::Point new_tab_button_origin(new_tab_button()->bounds().origin());
  views::View::ConvertPointToTarget(tab_strip(), tab_strip_region_view(),
                                    &new_tab_button_origin);
  EXPECT_EQ(0, new_tab_button_origin.y());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest, HasPaneRole) {
  ui::AXNodeData ax_node_data;
  tab_strip_region_view()->GetViewAccessibility().GetAccessibleNodeData(
      &ax_node_data);
  EXPECT_EQ(ax::mojom::Role::kPane, ax_node_data.role);
  EXPECT_FALSE(ax_node_data.HasState(ax::mojom::State::kMultiselectable));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest,
                       IncognitoLeadingButtonsCheckDoesntCrash) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  HorizontalTabStripRegionView* incognito_tab_strip_region_view =
      views::AsViewClass<HorizontalTabStripRegionView>(
          BrowserView::GetBrowserViewForBrowser(incognito_browser)
              ->tab_strip_view());
  // This should not crash.
  incognito_tab_strip_region_view->HasLeadingButtons();
}

// When scrolling is disabled, the tab strip cannot be larger than the container
// so tabs that do not fit in the tabstrip will become invisible. This is the
// opposite behavior from
// HorizontalTabStripRegionViewTestWithScrollingEnabled.TabStripCanBeLargerThanContainer.
IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewTest,
                       TabStripCannotBeLargerThanContainer) {
  const int minimum_active_width = TabStyle::Get()->GetMinimumInactiveWidth();
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  tab_strip()->StopAnimating();
  RunScheduledLayouts();

  // Add tabs to the tabstrip until it is full.
  while (tab_strip()->tab_at(0)->width() > minimum_active_width) {
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
    tab_strip()->StopAnimating();
    RunScheduledLayouts();
    EXPECT_LT(tab_strip()->width(), tab_strip_region_view()->width());
  }

  // Add a few more tabs after the tabstrip is full to ensure tabs added
  // afterwards are not visible.
  for (int i = 0; i < 10; i++) {
    chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
    tab_strip()->StopAnimating();
    RunScheduledLayouts();
  }
  EXPECT_LT(tab_strip()->width(), tab_strip_region_view()->width());
  EXPECT_FALSE(
      tab_strip()->tab_at(tab_strip()->GetModelCount() - 1)->GetVisible());
}

class HorizontalTabStripRegionViewNewTest : public InProcessBrowserTest {
 public:
  HorizontalTabStripRegionViewNewTest()
      : glic_test_env_({}, GetEnabledFeatures(), GetDisabledFeatures()) {}
  HorizontalTabStripRegionViewNewTest(
      const HorizontalTabStripRegionViewNewTest&) = delete;
  HorizontalTabStripRegionViewNewTest& operator=(
      const HorizontalTabStripRegionViewNewTest&) = delete;
  ~HorizontalTabStripRegionViewNewTest() override = default;

 protected:
  HorizontalTabStripRegionViewNew* tab_strip_region_view() {
    return views::AsViewClass<HorizontalTabStripRegionViewNew>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  }

  views::View* tab_strip_action_container() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::View>(
        kTabStripActionContainerElementId);
  }

  views::View* reserved_grab_handle_space() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::View>(
        kTabStripFrameGrabHandleElementId);
  }

 private:
  static std::vector<base::test::FeatureRef> GetEnabledFeatures() {
    std::vector<base::test::FeatureRef> enabled =
        glic::GetDefaultEnabledGlicTestFeatures();
    enabled.push_back(tabs::kTabStripUnification);
    return enabled;
  }

  static std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    std::vector<base::test::FeatureRef> disabled =
        glic::GetDefaultDisabledGlicTestFeatures();
    disabled.push_back(features::kGlicHorizontalTabToolbarButton);
    disabled.push_back(features::kGlicHorizontalTabToolbarButtonWhitespace);
    return disabled;
  }

  glic::GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewNewTest,
                       TabStripActionContainerIsNotInWindowCaption) {
  RunScheduledLayouts();
  HorizontalTabStripRegionViewNew* const region_view = tab_strip_region_view();
  views::View* const action_container = tab_strip_action_container();
  views::View* const grab_handle = reserved_grab_handle_space();
  ASSERT_NE(region_view, nullptr);
  ASSERT_NE(action_container, nullptr);
  ASSERT_NE(grab_handle, nullptr);
  ASSERT_TRUE(action_container->GetVisible());
  ASSERT_FALSE(action_container->bounds().IsEmpty());
  gfx::Point action_container_center =
      action_container->GetLocalBounds().CenterPoint();
  views::View::ConvertPointToTarget(action_container, region_view,
                                    &action_container_center);
  gfx::Point grab_handle_center = grab_handle->GetLocalBounds().CenterPoint();
  views::View::ConvertPointToTarget(grab_handle, region_view,
                                    &grab_handle_center);

  const bool is_action_container_in_caption =
      region_view->IsPositionInWindowCaption(action_container_center);
  const bool is_grab_handle_in_caption =
      region_view->IsPositionInWindowCaption(grab_handle_center);

  EXPECT_FALSE(is_action_container_in_caption);
  EXPECT_TRUE(is_grab_handle_in_caption);
}

class HorizontalTabStripRegionViewUnifiedTest : public InProcessBrowserTest {
 public:
  HorizontalTabStripRegionViewUnifiedTest() {
    feature_list_.InitAndEnableFeature(tabs::kTabStripUnification);
  }
  HorizontalTabStripRegionViewUnifiedTest(
      const HorizontalTabStripRegionViewUnifiedTest&) = delete;
  HorizontalTabStripRegionViewUnifiedTest& operator=(
      const HorizontalTabStripRegionViewUnifiedTest&) = delete;
  ~HorizontalTabStripRegionViewUnifiedTest() override = default;

 protected:
  views::Button* new_tab_button() {
    return BrowserElementsViews::From(browser())->GetViewAs<views::Button>(
        kNewTabButtonElementId);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedTest,
                       RecordsNewTabButtonUserAction) {
  base::UserActionTester user_action_tester;
  ASSERT_NE(new_tab_button(), nullptr);

  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(5, 5),
                             gfx::Point(5, 5), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(new_tab_button()).NotifyClick(press_event);

  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, user_action_tester.GetActionCount("NewTab_Button"));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedTest,
                       RecordsTimeToCreateNewTabFromPress) {
  base::HistogramTester histogram_tester;
  ASSERT_NE(new_tab_button(), nullptr);

  // Adding a tab without pressing the button should not record the metric.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  histogram_tester.ExpectTotalCount("TabStrip.TimeToCreateNewTabFromPress", 0);

  // Pressing the new tab button should record the creation latency once.
  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(5, 5),
                             gfx::Point(5, 5), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(new_tab_button()).NotifyClick(press_event);
  histogram_tester.ExpectTotalCount("TabStrip.TimeToCreateNewTabFromPress", 1);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedTest,
                       RecordsNewTabHistogramBucket) {
  base::HistogramTester histogram_tester;
  ASSERT_NE(new_tab_button(), nullptr);

  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(5, 5),
                             gfx::Point(5, 5), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(new_tab_button()).NotifyClick(press_event);

  histogram_tester.ExpectBucketCount("Tab.NewTab", NewTabTypes::kNewTabButton,
                                     1);
  histogram_tester.ExpectBucketCount("Tab.NewTab", NewTabTypes::kNewTabCommand,
                                     0);

  actions::ActionItem* new_tab_action =
      actions::ActionManager::Get().FindAction(
          kActionNewTab, BrowserActions::From(browser())->root_action_item());
  ASSERT_NE(new_tab_action, nullptr);
  new_tab_action->InvokeAction();
  histogram_tester.ExpectBucketCount("Tab.NewTab", NewTabTypes::kNewTabButton,
                                     1);
  histogram_tester.ExpectBucketCount("Tab.NewTab", NewTabTypes::kNewTabCommand,
                                     1);
}

class HorizontalTabStripRegionViewUnifiedGuestTest
    : public HorizontalTabStripRegionViewUnifiedTest {
 public:
  HorizontalTabStripRegionViewUnifiedGuestTest() = default;
  HorizontalTabStripRegionViewUnifiedGuestTest(
      const HorizontalTabStripRegionViewUnifiedGuestTest&) = delete;
  HorizontalTabStripRegionViewUnifiedGuestTest& operator=(
      const HorizontalTabStripRegionViewUnifiedGuestTest&) = delete;
  ~HorizontalTabStripRegionViewUnifiedGuestTest() override = default;

#if BUILDFLAG(IS_CHROMEOS)
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    HorizontalTabStripRegionViewUnifiedTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(ash::switches::kGuestSession);
    command_line->AppendSwitchASCII(ash::switches::kLoginUser,
                                    user_manager::kGuestUserName);
    command_line->AppendSwitchASCII(ash::switches::kLoginProfile,
                                    TestingProfile::kTestUserProfileDir);
    command_line->AppendSwitch(switches::kIncognito);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedGuestTest,
                       RecordsTabCountGuest) {
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* guest_browser = browser();
#else
  BrowserWindowInterface* guest_browser = CreateGuestBrowser();
#endif  // BUILDFLAG(IS_CHROMEOS)
  ASSERT_NE(guest_browser, nullptr);
  ASSERT_TRUE(guest_browser->GetProfile()->IsGuestSession());

  base::HistogramTester histogram_tester;
  chrome::AddTabAt(guest_browser, GURL("about:blank"), -1, true);
  histogram_tester.ExpectUniqueSample("Tab.Count.Guest", 2, 1);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedTest,
                       RecordsTabCountIncognito) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_NE(incognito_browser, nullptr);
  ASSERT_TRUE(incognito_browser->GetProfile()->IsIncognitoProfile());

  base::HistogramTester histogram_tester;
  chrome::AddTabAt(incognito_browser, GURL("about:blank"), -1, true);
  histogram_tester.ExpectUniqueSample("Tab.Count.Incognito", 2, 1);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedTest,
                       ChildrenAreFlushWithTopOfTabStripRegionView) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto* const region_view = views::AsViewClass<HorizontalTabStripRegionViewNew>(
      browser_view->tab_strip_view());
  ASSERT_NE(region_view, nullptr);
  views::Button* const ntb = new_tab_button();
  ASSERT_NE(ntb, nullptr);

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  views::test::RunScheduledLayout(browser_view);

  gfx::Point tab_strip_origin;
  views::View::ConvertPointToTarget(region_view->GetTabStripView(), region_view,
                                    &tab_strip_origin);
  EXPECT_EQ(0, tab_strip_origin.y());

  gfx::Point new_tab_button_origin;
  views::View::ConvertPointToTarget(ntb, region_view, &new_tab_button_origin);
  EXPECT_EQ(0, new_tab_button_origin.y());
  EXPECT_EQ(region_view->height(), ntb->height());
  EXPECT_GT(ntb->GetInsets().top(), 0);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedTest,
                       ChildrenInZOrderMatchChildrenDuringReset) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto* const region_view = views::AsViewClass<HorizontalTabStripRegionViewNew>(
      browser_view->tab_strip_view());
  ASSERT_NE(region_view, nullptr);
  ASSERT_NE(region_view->GetTabStripView(), nullptr);
  ASSERT_NE(region_view->GetDragContext(), nullptr);

  // Removal notifications can query the paint order (e.g. tooltip updates).
  // It must include every child, even the ones being removed.
  class ZOrderChecker : public views::ViewObserver {
   public:
    explicit ZOrderChecker(views::View* region) : region_(region) {}

    void Observe(views::View* view) { observations_.AddObservation(view); }

    // views::ViewObserver:
    void OnViewRemovedFromWidget(views::View* observed_view) override {
      ++removals_;
      EXPECT_EQ(region_->children().size(),
                region_->GetChildrenInZOrder().size());
      observations_.RemoveObservation(observed_view);
    }

    int removals() const { return removals_; }

   private:
    raw_ptr<views::View> region_;
    int removals_ = 0;
    base::ScopedMultiSourceObservation<views::View, views::ViewObserver>
        observations_{this};
  } checker(region_view);
  checker.Observe(region_view->GetTabStripView());
  checker.Observe(region_view->GetDragContext());

  region_view->ResetTabStrip();
  EXPECT_EQ(2, checker.removals());

  region_view->InitializeTabStrip();
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedTest,
                       NewTabButtonHitTestFittsLaw) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto* const region_view = views::AsViewClass<HorizontalTabStripRegionViewNew>(
      browser_view->tab_strip_view());
  ASSERT_NE(region_view, nullptr);
  views::Button* const ntb = new_tab_button();
  ASSERT_NE(ntb, nullptr);

#if BUILDFLAG(IS_LINUX)
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUseCustomChromeFrame,
                                                  true);
#endif
  views::test::RunScheduledLayout(browser_view);

  BrowserFrameView* const frame_view =
      browser_view->browser_widget()->GetFrameView();
  ASSERT_NE(frame_view, nullptr);
  ASSERT_FALSE(frame_view->IsFrameCondensed());

  const gfx::Point top_center(ntb->width() / 2, 0);
  gfx::Point top_center_in_region = top_center;
  views::View::ConvertPointToTarget(ntb, region_view, &top_center_in_region);

  const gfx::Point button_center = ntb->GetLocalBounds().CenterPoint();
  gfx::Point button_center_in_region = button_center;
  views::View::ConvertPointToTarget(ntb, region_view, &button_center_in_region);

  // When uncondensed, the top outer inset above the visual pill passes
  // hit-tests through to the window caption while the pill itself is clickable.
  EXPECT_FALSE(ntb->HitTestPoint(gfx::Point(0, 0)));
  EXPECT_FALSE(ntb->HitTestPoint(top_center));
  EXPECT_TRUE(region_view->IsPositionInWindowCaption(top_center_in_region));
  EXPECT_TRUE(ntb->HitTestPoint(button_center));
  EXPECT_FALSE(region_view->IsPositionInWindowCaption(button_center_in_region));

  // Enter fullscreen while keeping browser chrome visible so the frame becomes
  // condensed.
  BrowserWindowFullscreenController::From(browser())
      ->set_should_hide_ui_for_fullscreen_for_testing(false);
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::test::RunScheduledLayout(browser_view);
  ASSERT_TRUE(frame_view->IsFrameCondensed());

  // When condensed, the top edge above the button becomes clickable (Fitts'
  // law), while the bottom outer inset remains excluded.
  top_center_in_region = top_center;
  views::View::ConvertPointToTarget(ntb, region_view, &top_center_in_region);
  EXPECT_TRUE(ntb->HitTestPoint(gfx::Point(0, 0)));
  EXPECT_TRUE(ntb->HitTestPoint(top_center));
  EXPECT_TRUE(ntb->HitTestPoint(gfx::Point(ntb->width() - 1, 0)));
  EXPECT_TRUE(ntb->HitTestPoint(gfx::Point(ntb->width() / 2, 2)));
  EXPECT_FALSE(region_view->IsPositionInWindowCaption(top_center_in_region));
  EXPECT_FALSE(
      ntb->HitTestPoint(gfx::Point(ntb->width() / 2, ntb->height() - 1)));
}

class HorizontalTabStripRegionViewUnifiedIsolatedTest
    : public HorizontalTabStripRegionViewUnifiedTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(HorizontalTabStripRegionViewUnifiedIsolatedTest,
                       RecordsTabCountIsolated) {
  BrowserWindowInterface* isolated_browser = CreateIncognitoBrowser();
  ASSERT_NE(isolated_browser, nullptr);
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());

  base::HistogramTester histogram_tester;
  chrome::AddTabAt(isolated_browser, GURL("about:blank"), -1, true);
  histogram_tester.ExpectUniqueSample("Tab.Count.Isolated", 2, 1);
}

class HorizontalTabStripRegionViewGlicSpacingTestBase
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  static constexpr int kDefaultGrabHandleWidth = 42;

  HorizontalTabStripRegionViewGlicSpacingTestBase(
      std::vector<base::test::FeatureRefAndParams> enabled_features,
      std::vector<base::test::FeatureRef> disabled_features)
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {
    spacing_feature_list_.InitWithFeaturesAndParameters(
        std::move(enabled_features), std::move(disabled_features));
  }
  HorizontalTabStripRegionViewGlicSpacingTestBase(
      const HorizontalTabStripRegionViewGlicSpacingTestBase&) = delete;
  HorizontalTabStripRegionViewGlicSpacingTestBase& operator=(
      const HorizontalTabStripRegionViewGlicSpacingTestBase&) = delete;
  ~HorizontalTabStripRegionViewGlicSpacingTestBase() override = default;

  static std::string ParamToString(const testing::TestParamInfo<bool>& info) {
    return info.param ? "UnifiedTabStrip" : "LegacyTabStrip";
  }

 protected:
  TabStripRegionView* tab_strip_region_view(
      BrowserWindowInterface* target_browser) {
    return BrowserView::GetBrowserViewForBrowser(target_browser)
        ->tab_strip_view();
  }

  views::View* new_tab_button(BrowserWindowInterface* target_browser) {
    return BrowserElementsViews::From(target_browser)
        ->GetViewAs<views::View>(kNewTabButtonElementId);
  }

  views::View* reserved_grab_handle_space(
      BrowserWindowInterface* target_browser) {
    return BrowserElementsViews::From(target_browser)
        ->GetViewAs<views::View>(kTabStripFrameGrabHandleElementId);
  }

  TabStripActionContainer* tab_strip_action_container(
      BrowserWindowInterface* target_browser) {
    return BrowserElementsViews::From(target_browser)
        ->GetViewAs<TabStripActionContainer>(kTabStripActionContainerElementId);
  }

  int ExpectedGlicReservedWidth() const {
    const int extra_vertical_space =
        GetLayoutConstant(LayoutConstant::kTabStripHeight) -
        GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap) -
        TabStripControlButton::kButtonSize.height();
    const int top_inset = extra_vertical_space / 2;
    const int bottom_inset =
        extra_vertical_space - top_inset +
        GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap);
    const int min_vertical_inset = std::min(top_inset, bottom_inset);
    int expected_width =
        glic::TabStripGlicButton::CalculateNormalPreferredWidth(
            gfx::Insets(min_vertical_inset));
    if constexpr (!BUILDFLAG(IS_MAC)) {
      expected_width += TabStyle::Get()->GetSeparatorSize().width() + 2 + 8;
    }
    return expected_width;
  }

  void FillTabStripAndLayout() {
    auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    browser_view->GetWidget()->SetBounds(gfx::Rect(0, 0, 1000, 700));
    for (int i = 0; i < 15; ++i) {
      chrome::AddTabAt(browser(), GURL("about:blank"), -1, false);
    }
    if (auto* const legacy_region =
            views::AsViewClass<HorizontalTabStripRegionViewOld>(
                browser_view->tab_strip_view())) {
      legacy_region->tab_strip()->StopAnimating();
    }
    views::test::RunScheduledLayout(browser_view);
  }

 private:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
  glic::GlicTestEnvironment glic_test_env_;
  base::test::ScopedFeatureList spacing_feature_list_;
};

class HorizontalTabStripRegionViewGlicToolbarButtonWithExtraSpaceTest
    : public HorizontalTabStripRegionViewGlicSpacingTestBase {
 public:
  HorizontalTabStripRegionViewGlicToolbarButtonWithExtraSpaceTest()
      : HorizontalTabStripRegionViewGlicSpacingTestBase(
            GetEnabledFeatures(GetParam()),
            GetDisabledFeatures(GetParam())) {}

 private:
  static std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {features::kGlicHorizontalTabToolbarButtonWhitespace,
         {{features::kGlicHorizontalTabToolbarButtonReserveSpaceParamName,
           "true"}}}};
    if (enable_tab_strip_unification) {
      enabled.push_back({tabs::kTabStripUnification, {}});
    }
    return enabled;
  }

  static std::vector<base::test::FeatureRef> GetDisabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRef> disabled = {
        features::kGlicHorizontalTabToolbarButton, features::kAgents};
    if (!enable_tab_strip_unification) {
      disabled.push_back(tabs::kTabStripUnification);
    }
    return disabled;
  }
};

IN_PROC_BROWSER_TEST_P(
    HorizontalTabStripRegionViewGlicToolbarButtonWithExtraSpaceTest,
    GrabHandleReservesGlicSpaceAndUpdatesOnPinToggle) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  TabStripRegionView* const region_view = tab_strip_region_view(browser());
  views::View* const ntb = new_tab_button(browser());
  views::View* const grab_handle = reserved_grab_handle_space(browser());
  TabStripActionContainer* const action_container =
      tab_strip_action_container(browser());
  ASSERT_NE(region_view, nullptr);
  ASSERT_NE(ntb, nullptr);
  ASSERT_NE(grab_handle, nullptr);
  ASSERT_NE(action_container, nullptr);
  const int expected_glic_width = ExpectedGlicReservedWidth();

  FillTabStripAndLayout();

  EXPECT_EQ(action_container->GetGlicButtonForTesting(), nullptr);
  EXPECT_TRUE(browser_view->IsGlicButtonVisible());
  EXPECT_NE(browser_view->GetGlicButton(), nullptr);
  EXPECT_EQ(action_container->GetPreferredSize().width(), 0);
  EXPECT_EQ(action_container->width(), 0);
  EXPECT_EQ(action_container->reserved_glic_width(), expected_glic_width);
  const int expected_pinned_grab_handle_width =
      kDefaultGrabHandleWidth + expected_glic_width;
  EXPECT_EQ(grab_handle->GetPreferredSize().width(),
            expected_pinned_grab_handle_width);
  EXPECT_EQ(grab_handle->width(), expected_pinned_grab_handle_width);
  gfx::Point grab_handle_center = grab_handle->GetLocalBounds().CenterPoint();
  views::View::ConvertPointToTarget(grab_handle, region_view,
                                    &grab_handle_center);
  EXPECT_TRUE(region_view->IsPositionInWindowCaption(grab_handle_center));
  const int ntb_x_when_pinned = ntb->bounds().x();
  auto* const unified_region =
      views::AsViewClass<HorizontalTabStripRegionViewNew>(region_view);
  const std::optional<int> draggable_right_when_pinned =
      unified_region ? std::make_optional(
                           unified_region->GetTabStripDraggableBounds().right())
                     : std::nullopt;

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicPinnedToTabstrip, false);
  views::test::RunScheduledLayout(browser_view);

  EXPECT_EQ(action_container->reserved_glic_width(), 0);
  EXPECT_EQ(grab_handle->GetPreferredSize().width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(grab_handle->width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(ntb->bounds().x() - ntb_x_when_pinned, expected_glic_width);
  if (unified_region) {
    EXPECT_EQ(unified_region->GetTabStripDraggableBounds().right() -
                  *draggable_right_when_pinned,
              expected_glic_width);
  }

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicPinnedToTabstrip, true);
  views::test::RunScheduledLayout(browser_view);

  EXPECT_EQ(grab_handle->GetPreferredSize().width(),
            expected_pinned_grab_handle_width);
  EXPECT_EQ(grab_handle->width(), expected_pinned_grab_handle_width);
  EXPECT_EQ(ntb->bounds().x(), ntb_x_when_pinned);
  if (unified_region) {
    EXPECT_EQ(unified_region->GetTabStripDraggableBounds().right(),
              *draggable_right_when_pinned);
  }
}

IN_PROC_BROWSER_TEST_P(
    HorizontalTabStripRegionViewGlicToolbarButtonWithExtraSpaceTest,
    PolicyDisableResetsGrabHandleWidth) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* const ntb = new_tab_button(browser());
  views::View* const grab_handle = reserved_grab_handle_space(browser());
  TabStripActionContainer* const action_container =
      tab_strip_action_container(browser());
  ASSERT_NE(ntb, nullptr);
  ASSERT_NE(grab_handle, nullptr);
  ASSERT_NE(action_container, nullptr);
  const int expected_glic_width = ExpectedGlicReservedWidth();
  FillTabStripAndLayout();
  ASSERT_EQ(grab_handle->width(),
            kDefaultGrabHandleWidth + expected_glic_width);
  const int ntb_x_before = ntb->bounds().x();

  browser()->GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  views::test::RunScheduledLayout(browser_view);

  EXPECT_EQ(action_container->reserved_glic_width(), 0);
  EXPECT_EQ(grab_handle->GetPreferredSize().width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(grab_handle->width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(ntb->bounds().x() - ntb_x_before, expected_glic_width);
}

IN_PROC_BROWSER_TEST_P(
    HorizontalTabStripRegionViewGlicToolbarButtonWithExtraSpaceTest,
    IncognitoWindowDoesNotReserveExtraGrabHandleSpace) {
  BrowserWindowInterface* const incognito_browser = CreateIncognitoBrowser();
  ASSERT_NE(incognito_browser, nullptr);
  views::View* const grab_handle =
      reserved_grab_handle_space(incognito_browser);
  ASSERT_NE(grab_handle, nullptr);

  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(incognito_browser));

  EXPECT_EQ(tab_strip_action_container(incognito_browser), nullptr);
  EXPECT_EQ(grab_handle->GetPreferredSize().width(), kDefaultGrabHandleWidth);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    HorizontalTabStripRegionViewGlicToolbarButtonWithExtraSpaceTest,
    testing::Bool(),
    HorizontalTabStripRegionViewGlicSpacingTestBase::ParamToString);

class HorizontalTabStripRegionViewGlicToolbarButtonWithoutSpaceTest
    : public HorizontalTabStripRegionViewGlicSpacingTestBase {
 public:
  HorizontalTabStripRegionViewGlicToolbarButtonWithoutSpaceTest()
      : HorizontalTabStripRegionViewGlicSpacingTestBase(
            GetEnabledFeatures(GetParam()),
            GetDisabledFeatures(GetParam())) {}

 private:
  static std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {features::kGlicHorizontalTabToolbarButtonWhitespace,
         {{features::kGlicHorizontalTabToolbarButtonReserveSpaceParamName,
           "false"}}}};
    if (enable_tab_strip_unification) {
      enabled.push_back({tabs::kTabStripUnification, {}});
    }
    return enabled;
  }

  static std::vector<base::test::FeatureRef> GetDisabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRef> disabled = {
        features::kGlicHorizontalTabToolbarButton, features::kAgents};
    if (!enable_tab_strip_unification) {
      disabled.push_back(tabs::kTabStripUnification);
    }
    return disabled;
  }
};

IN_PROC_BROWSER_TEST_P(
    HorizontalTabStripRegionViewGlicToolbarButtonWithoutSpaceTest,
    ToolbarButtonEnabledWithoutExtraGrabHandleSpace) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* const ntb = new_tab_button(browser());
  views::View* const grab_handle = reserved_grab_handle_space(browser());
  TabStripActionContainer* const action_container =
      tab_strip_action_container(browser());
  ASSERT_NE(ntb, nullptr);
  ASSERT_NE(grab_handle, nullptr);
  ASSERT_NE(action_container, nullptr);

  FillTabStripAndLayout();

  EXPECT_EQ(action_container->GetGlicButtonForTesting(), nullptr);
  EXPECT_TRUE(browser_view->IsGlicButtonVisible());
  EXPECT_NE(browser_view->GetGlicButton(), nullptr);
  EXPECT_EQ(action_container->GetPreferredSize().width(), 0);
  EXPECT_EQ(action_container->reserved_glic_width(), 0);
  EXPECT_EQ(grab_handle->GetPreferredSize().width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(grab_handle->width(), kDefaultGrabHandleWidth);
  const int ntb_x_when_pinned = ntb->bounds().x();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicPinnedToTabstrip, false);
  views::test::RunScheduledLayout(browser_view);

  EXPECT_FALSE(browser_view->IsGlicButtonVisible());
  EXPECT_EQ(grab_handle->width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(ntb->bounds().x(), ntb_x_when_pinned);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    HorizontalTabStripRegionViewGlicToolbarButtonWithoutSpaceTest,
    testing::Bool(),
    HorizontalTabStripRegionViewGlicSpacingTestBase::ParamToString);

class HorizontalTabStripRegionViewGlicAgentsToolbarButtonWithExtraSpaceTest
    : public HorizontalTabStripRegionViewGlicSpacingTestBase {
 public:
  HorizontalTabStripRegionViewGlicAgentsToolbarButtonWithExtraSpaceTest()
      : HorizontalTabStripRegionViewGlicSpacingTestBase(
            GetEnabledFeatures(GetParam()),
            GetDisabledFeatures(GetParam())) {}

 private:
  static std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {features::kGlicHorizontalTabToolbarButtonWhitespace,
         {{features::kGlicHorizontalTabToolbarButtonReserveSpaceParamName,
           "true"}}},
        {features::kAgents, {}}};
    if (enable_tab_strip_unification) {
      enabled.push_back({tabs::kTabStripUnification, {}});
    }
    return enabled;
  }

  static std::vector<base::test::FeatureRef> GetDisabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRef> disabled = {
        features::kGlicHorizontalTabToolbarButton};
    if (!enable_tab_strip_unification) {
      disabled.push_back(tabs::kTabStripUnification);
    }
    return disabled;
  }
};

IN_PROC_BROWSER_TEST_P(
    HorizontalTabStripRegionViewGlicAgentsToolbarButtonWithExtraSpaceTest,
    GrabHandleReservesIconOnlyWidth) {
  views::View* const grab_handle = reserved_grab_handle_space(browser());
  TabStripActionContainer* const action_container =
      tab_strip_action_container(browser());
  ASSERT_NE(grab_handle, nullptr);
  ASSERT_NE(action_container, nullptr);
  const int expected_glic_width = ExpectedGlicReservedWidth();

  FillTabStripAndLayout();

  EXPECT_EQ(action_container->GetPreferredSize().width(), 0);
  EXPECT_EQ(action_container->reserved_glic_width(), expected_glic_width);
  EXPECT_EQ(grab_handle->GetPreferredSize().width(),
            kDefaultGrabHandleWidth + expected_glic_width);
  EXPECT_EQ(grab_handle->width(),
            kDefaultGrabHandleWidth + expected_glic_width);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    HorizontalTabStripRegionViewGlicAgentsToolbarButtonWithExtraSpaceTest,
    testing::Bool(),
    HorizontalTabStripRegionViewGlicSpacingTestBase::ParamToString);

class HorizontalTabStripRegionViewGlicTabStripButtonTest
    : public HorizontalTabStripRegionViewGlicSpacingTestBase {
 public:
  HorizontalTabStripRegionViewGlicTabStripButtonTest()
      : HorizontalTabStripRegionViewGlicSpacingTestBase(
            GetEnabledFeatures(GetParam()),
            GetDisabledFeatures(GetParam())) {}

 private:
  static std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRefAndParams> enabled;
    if (enable_tab_strip_unification) {
      enabled.push_back({tabs::kTabStripUnification, {}});
    }
    return enabled;
  }

  static std::vector<base::test::FeatureRef> GetDisabledFeatures(
      bool enable_tab_strip_unification) {
    std::vector<base::test::FeatureRef> disabled = {
        features::kGlicHorizontalTabToolbarButton,
        features::kGlicHorizontalTabToolbarButtonWhitespace, features::kAgents};
    if (!enable_tab_strip_unification) {
      disabled.push_back(tabs::kTabStripUnification);
    }
    return disabled;
  }
};

IN_PROC_BROWSER_TEST_P(HorizontalTabStripRegionViewGlicTabStripButtonTest,
                       GrabHandleUsesDefaultWidthAndMatchesToolbarButtonShift) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* const ntb = new_tab_button(browser());
  views::View* const grab_handle = reserved_grab_handle_space(browser());
  TabStripActionContainer* const action_container =
      tab_strip_action_container(browser());
  ASSERT_NE(ntb, nullptr);
  ASSERT_NE(grab_handle, nullptr);
  ASSERT_NE(action_container, nullptr);
  const int expected_glic_width = ExpectedGlicReservedWidth();

  FillTabStripAndLayout();

  EXPECT_EQ(grab_handle->GetPreferredSize().width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(grab_handle->width(), kDefaultGrabHandleWidth);
  EXPECT_EQ(action_container->reserved_glic_width(), 0);
  EXPECT_EQ(action_container->GetPreferredSize().width(), expected_glic_width);
  const int ntb_x_when_pinned = ntb->bounds().x();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicPinnedToTabstrip, false);
  views::test::RunScheduledLayout(browser_view);

  EXPECT_EQ(action_container->GetPreferredSize().width(), 0);
  EXPECT_EQ(ntb->bounds().x() - ntb_x_when_pinned, expected_glic_width);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    HorizontalTabStripRegionViewGlicTabStripButtonTest,
    testing::Bool(),
    HorizontalTabStripRegionViewGlicSpacingTestBase::ParamToString);
