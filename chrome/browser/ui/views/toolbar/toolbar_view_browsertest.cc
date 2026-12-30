// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/toolbar_view.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/i18n/base_i18n_switches.h"
#include "base/i18n/rtl.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/toolbar_controller_util.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_desktop.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/page_action/page_action_container_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/home_button.h"
#include "chrome/browser/ui/views/toolbar/overflow_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_controller.h"
#include "chrome/browser/ui/views/toolbar/toolbar_divider.h"
#include "chrome/browser/ui/views/toolbar/toolbar_glic_actor_task_icon.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_tasks/public/features.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/models/image_model.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#endif

using ToolbarViewUnitTest = InProcessBrowserTest;

class ToolbarViewResponsiveTest : public InProcessBrowserTest {
 public:
  ToolbarViewResponsiveTest() {
    ToolbarControllerUtil::SetPreventOverflowForTesting(false);
  }
  ~ToolbarViewResponsiveTest() override {
    ToolbarControllerUtil::SetPreventOverflowForTesting(true);
  }
};

namespace {

// This macro attaches the location that the helper function was called to any
// test failures. This helps disambiguate where the test failed when if fails
// in a test helper.
#define WITH_SCOPE(function_call) \
  do {                            \
    SCOPED_TRACE(#function_call); \
    function_call;                \
  } while (false)

void WaitForTrackedElementVisible(BrowserWindowInterface* browser,
                                  ui::ElementIdentifier id) {
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return BrowserElements::From(browser)->GetElement(id) != nullptr;
  }));
}

void WaitForTrackedElementNotVisible(BrowserWindowInterface* browser,
                                     ui::ElementIdentifier id) {
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return BrowserElements::From(browser)->GetElement(id) == nullptr;
  }));
}

}  // namespace

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest, ForwardButtonVisibility) {
  // Forward button should be visible by default.
  WITH_SCOPE(
      WaitForTrackedElementVisible(browser(), kToolbarForwardButtonElementId));

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  browser_view->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowForwardButton,
                                                     false);
  // Now it should disappear
  WITH_SCOPE(WaitForTrackedElementNotVisible(browser(),
                                             kToolbarForwardButtonElementId));
}

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest, AccessibleProperties) {
  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ui::AXNodeData data;

  toolbar->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kToolbar);
}

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest,
                       BubbleAnchorUsesLocationBarWhenDrawn) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);

  if (features::IsWebUILocationBarEnabled()) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return browser_view->toolbar()->location_bar()->GetAnchorOrNull() !=
             nullptr;
    }));
    views::BubbleAnchor anchor =
        browser_view->toolbar_button_provider()->GetBubbleAnchor(std::nullopt);
    EXPECT_EQ(anchor.GetIfElement(),
              browser_view->toolbar()->location_bar()->GetAnchorOrNull());
  } else {
    views::BubbleAnchor anchor =
        browser_view->toolbar_button_provider()->GetBubbleAnchor(std::nullopt);
    views::View* anchor_view = anchor.GetIfView();
    EXPECT_EQ(anchor_view, browser_view->toolbar()->location_bar_view());
  }
}

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest,
                       BubbleAnchorUsesTopContainerWhenLocationBarNotDrawn) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);

  ToolbarView* toolbar = browser_view->toolbar();
  ASSERT_TRUE(toolbar);
  // Simulate app windows (no visible location bar) by hiding the location bar.
  if (toolbar->location_bar_view()) {
    toolbar->location_bar_view()->SetVisible(false);
  } else {
    ASSERT_TRUE(toolbar->GetWebUIToolbarViewForTesting());
    toolbar->GetWebUIToolbarViewForTesting()->SetVisible(false);
  }

  views::BubbleAnchor anchor =
      browser_view->toolbar_button_provider()->GetBubbleAnchor(std::nullopt);
  views::View* anchor_view = anchor.GetIfView();
  // The fallback uses top_container when the location bar is not drawn.
  EXPECT_EQ(anchor_view,
            static_cast<views::View*>(browser_view->top_container()));
}

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest,
                       IsPositionInWindowCaption_EmptyArea) {
  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ASSERT_TRUE(toolbar);

  // A point in the toolbar's empty area (beyond all children on the right)
  // should be treated as caption. When the WebUI app menu button is enabled,
  // `ToolbarView` zeroes its trailing layout margin (applying only visual
  // spacing in CSS), and its vertical layout margins, so `WebUIToolbarWebView`
  // spans to the trailing edge and the full toolbar height, and
  // `IsPositionInWindowCaption` treats all these points as inside a child view.
  // Outside of vertical tabs mode, `WebUIToolbarWebView` has no draggable
  // region, so doesn't treat them as caption.
  const bool expect_caption = !features::IsWebUIAppMenuButtonEnabled();
  gfx::Point empty_area(toolbar->width() - 1, toolbar->height() / 2);
  EXPECT_EQ(toolbar->IsPositionInWindowCaption(empty_area), expect_caption);

  // A point in the upper portion of empty area is treated the same as
  // `empty_area`.
  gfx::Point upper_empty(toolbar->width() - 1, 1);
  EXPECT_EQ(toolbar->IsPositionInWindowCaption(upper_empty), expect_caption);

  // A point in the lower portion of empty area is treated the same as
  // `empty_area` (no centerline restriction).
  gfx::Point lower_empty(toolbar->width() - 1, toolbar->height() - 1);
  EXPECT_EQ(toolbar->IsPositionInWindowCaption(lower_empty), expect_caption);
}

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest,
                       IsPositionInWindowCaption_OnButton) {
  WITH_SCOPE(
      WaitForTrackedElementVisible(browser(), kToolbarForwardButtonElementId));

  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ASSERT_TRUE(toolbar);

  // The forward button center should NOT be caption (it's an interactive
  // control).
  ui::TrackedElement* forward = BrowserElements::From(browser())->GetElement(
      kToolbarForwardButtonElementId);
  ASSERT_TRUE(forward);
  gfx::Point forward_center = forward->GetScreenBounds().CenterPoint();
  views::View::ConvertPointFromScreen(toolbar, &forward_center);
  EXPECT_FALSE(toolbar->IsPositionInWindowCaption(forward_center));
}

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest,
                       IsPositionInWindowCaption_BelowButton) {
  WITH_SCOPE(
      WaitForTrackedElementVisible(browser(), kToolbarForwardButtonElementId));

  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ASSERT_TRUE(toolbar);

  // A point directly below a button (same x, but y below the button's bottom
  // edge). With a native forward button, it isn't inside any child's bounds,
  // so it's caption. With a WebUI forward button, it's inside
  // `WebUIToolbarWebView`, which spans the toolbar's full height and only
  // treats points as caption through its draggable region, which is only
  // enabled in vertical tabs mode, so it isn't caption.
  // WebUIToolbarWebViewBrowserTest.IsPositionInWindowCaptionInVerticalTabStrip
  // covers vertical tabs mode.
  ui::TrackedElement* forward = BrowserElements::From(browser())->GetElement(
      kToolbarForwardButtonElementId);
  ASSERT_TRUE(forward);
  gfx::Rect forward_bounds =
      views::View::ConvertRectFromScreen(toolbar, forward->GetScreenBounds());
  gfx::Point forward_center = forward_bounds.CenterPoint();
  gfx::Point below_button(forward_center.x(), toolbar->height() - 1);

  if (!forward_bounds.Contains(below_button)) {
    EXPECT_EQ(toolbar->IsPositionInWindowCaption(below_button),
              !features::IsWebUIBackForwardButtonEnabled());
  }
}

IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest,
                       IsPositionInWindowCaption_OnSeparator) {
  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ASSERT_TRUE(toolbar);

  // Find a visible separator or divider in the toolbar and verify it's treated
  // as caption.
  for (views::View* child : toolbar->children()) {
    if (!child->GetVisible()) {
      continue;
    }
    if (views::IsViewClass<views::Separator>(child) &&
        child->bounds().width() > 0 && child->bounds().height() > 0) {
      gfx::Point separator_center = child->bounds().CenterPoint();
      EXPECT_TRUE(toolbar->IsPositionInWindowCaption(separator_center));
      break;
    }
  }
}

// Regression test for crbug.com/505902447: Verify that popup windows still
// have pinned toolbar actions, as they're used for pinning the download button.
IN_PROC_BROWSER_TEST_F(ToolbarViewUnitTest, PinnedToolbarActionsInPopup) {
  BrowserWindowInterface* popup =
      CreateBrowserForPopup(browser()->GetProfile());
  EXPECT_TRUE(BrowserView::GetBrowserViewForBrowser(popup)
                  ->toolbar_button_provider()
                  ->GetPinnedToolbarActions());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewResponsiveTest,
                       OmniboxTwoStageFlexResizingAndButtonLifecycle) {
  if (features::IsWebUIToolbarFullyEnabled()) {
    GTEST_SKIP() << "C++ ToolbarController and FlexLayout overflow are "
                    "disabled when WebUIToolbar is fully enabled.";
  }
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowForwardButton,
                                                  true);
  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ASSERT_TRUE(toolbar);
  LocationBar* location_bar = toolbar->location_bar();
  views::View* forward = toolbar->forward_button();
  views::View* home = toolbar->home_button();
  ASSERT_TRUE(location_bar);
  if (!features::IsWebUIBackForwardButtonEnabled()) {
    ASSERT_TRUE(forward);
  }
  if (!features::IsWebUIHomeButtonEnabled()) {
    ASSERT_TRUE(home);
  }
  auto is_forward_visible = [&]() {
    if (forward) {
      return forward->GetVisible() && !forward->bounds().IsEmpty();
    }
    return !toolbar->toolbar_controller()->IsElementOverflowedForTesting(
        kToolbarForwardButtonElementId);
  };
  auto is_home_visible = [&]() {
    if (home) {
      return home->GetVisible() && !home->bounds().IsEmpty();
    }
    return !toolbar->toolbar_controller()->IsElementOverflowedForTesting(
        kToolbarHomeButtonElementId);
  };
  auto get_location_bar_width = [&]() {
    if (toolbar->location_bar_view()) {
      return toolbar->location_bar_view()->bounds().width();
    }
    return toolbar->GetWebUIToolbarViewForTesting()
        ->GetLocationBarWidthForTesting();
  };
  const int preferred_width = location_bar->PreferredSize().width();
  const int min_width = location_bar->MinimumSize().width();
  const int toolbar_height = toolbar->GetPreferredSize().height();
  EXPECT_GT(preferred_width, min_width);
  EXPECT_GT(toolbar_height, 0);

  const int super_wide_width = toolbar->GetPreferredSize().width() + 400;
  const int all_fit_width = toolbar->GetPreferredSize().width();
  const int omnibox_resizing_width = toolbar->GetMinimumSize().width() + 30;
  const int min_width_bound = toolbar->GetMinimumSize().width();

  // In a super wide toolbar, the omnibox absorbs all excess space beyond its
  // preferred width, and all responsive buttons remain visible.
  toolbar->SetSize(gfx::Size(super_wide_width, toolbar_height));
  EXPECT_TRUE(is_forward_visible());
  EXPECT_TRUE(is_home_visible());
  EXPECT_GT(get_location_bar_width(), preferred_width);

  // When resized down to a moderate width where all elements fit, the omnibox
  // shrinks down towards its preferred width while buttons remain visible.
  toolbar->SetSize(gfx::Size(all_fit_width, toolbar_height));
  EXPECT_TRUE(is_forward_visible());
  EXPECT_TRUE(is_home_visible());
  EXPECT_GE(get_location_bar_width(), preferred_width);

  // Under narrow widths where responsive buttons have dropped out, buttons are
  // hidden and the omnibox shrinks down from its preferred width towards its
  // minimum width.
  toolbar->SetSize(gfx::Size(omnibox_resizing_width, toolbar_height));
  EXPECT_FALSE(is_forward_visible());
  EXPECT_FALSE(is_home_visible());
  EXPECT_LT(get_location_bar_width(), preferred_width);
  EXPECT_GT(get_location_bar_width(), min_width);

  // At absolute minimum width, all responsive buttons remain hidden and the
  // omnibox reaches its minimum width.
  toolbar->SetSize(gfx::Size(min_width_bound, toolbar_height));
  EXPECT_FALSE(is_forward_visible());
  EXPECT_FALSE(is_home_visible());
  EXPECT_EQ(get_location_bar_width(), min_width);

  // When expanding to moderate width, responsive buttons reappear with
  // non-empty bounds and the omnibox recovers its preferred width.
  toolbar->SetSize(gfx::Size(all_fit_width, toolbar_height));
  EXPECT_TRUE(is_forward_visible());
  EXPECT_TRUE(is_home_visible());
  EXPECT_GE(get_location_bar_width(), preferred_width);

  // Expanding back to a super wide width allows the omnibox to expand into
  // excess space again.
  toolbar->SetSize(gfx::Size(super_wide_width, toolbar_height));
  EXPECT_TRUE(is_forward_visible());
  EXPECT_TRUE(is_home_visible());
  EXPECT_GT(get_location_bar_width(), preferred_width);
}

IN_PROC_BROWSER_TEST_F(ToolbarViewResponsiveTest,
                       ButtonsDoNotCollapseCrossAxisHeight) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowForwardButton,
                                                  true);
  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ASSERT_TRUE(toolbar);
  views::View* forward = toolbar->forward_button();
  views::View* home = toolbar->home_button();
  views::View* avatar = toolbar->avatar_toolbar_button();
  views::View* webui_toolbar = toolbar->GetWebUIToolbarViewForTesting();
  if (!features::IsWebUIBackForwardButtonEnabled()) {
    ASSERT_TRUE(forward);
  }
  if (!features::IsWebUIHomeButtonEnabled()) {
    ASSERT_TRUE(home);
  }
  if (features::IsWebUIToolbarEnabled()) {
    ASSERT_TRUE(webui_toolbar);
  }

  const int all_fit_width = toolbar->GetPreferredSize().width();
  // Constrain toolbar height so that the available cross-axis height is smaller
  // than the buttons' preferred height (simulating custom frame mode with
  // vertical tabs).
  const int constrained_height = toolbar->GetPreferredSize().height() - 4;

  toolbar->SetSize(gfx::Size(all_fit_width, constrained_height));

  if (forward) {
    EXPECT_TRUE(forward->GetVisible());
    EXPECT_GT(forward->bounds().height(), 0);
  }

  if (home) {
    EXPECT_TRUE(home->GetVisible());
    EXPECT_GT(home->bounds().height(), 0);
  }

  if (webui_toolbar) {
    EXPECT_TRUE(webui_toolbar->GetVisible());
    EXPECT_GT(webui_toolbar->bounds().height(), 0);
  }

  if (avatar && avatar->GetVisible()) {
    EXPECT_GT(avatar->bounds().height(), 0);
  }
}

// Ensures every direct ToolbarButton child of ToolbarView is either managed by
// ToolbarController for responsive overflow or explicitly allowlisted as
// non-overflowing, so newly added toolbar buttons cannot silently omit
// responsive toolbar support (crbug.com/466419496).
IN_PROC_BROWSER_TEST_F(ToolbarViewResponsiveTest,
                       AllToolbarButtonsSupportResponsiveToolbar) {
  if (features::IsWebUIToolbarFullyEnabled()) {
    GTEST_SKIP() << "C++ ToolbarController and FlexLayout overflow are "
                    "disabled when WebUIToolbar is fully enabled.";
  }

  ToolbarView* toolbar =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  ASSERT_TRUE(toolbar);
  const ToolbarController* toolbar_controller = toolbar->toolbar_controller();
  ASSERT_TRUE(toolbar_controller);

  // Direct ToolbarButton children that intentionally never overflow into the
  // responsive toolbar overflow menu.
  const std::array<ui::ElementIdentifier, 5> kNonOverflowingButtonIds = {
      kToolbarBackButtonElementId,
      kReloadButtonElementId,
      kToolbarPerformanceInterventionButtonElementId,
      kToolbarOverflowButtonElementId,
      kToolbarAppMenuButtonElementId,
  };

  const auto& responsive_buttons =
      toolbar_controller->pop_out_state_for_testing();
  size_t responsive_button_count = 0;

  for (const views::View* child : toolbar->children()) {
    if (!views::IsViewClass<ToolbarButton>(child)) {
      continue;
    }

    const ui::ElementIdentifier element_id =
        child->GetProperty(views::kElementIdentifierKey);
    EXPECT_TRUE(element_id)
        << "ToolbarButton '" << child->GetClassName()
        << "' is missing views::kElementIdentifierKey and cannot be handled by "
           "ToolbarController. Add responsive toolbar support in "
           "OverflowMenu::GetDefaultResponsiveElements() and "
           "ToolbarController::GetDefaultOverflowOrder().";
    if (!element_id) {
      continue;
    }

    const bool is_responsive = responsive_buttons.contains(element_id);
    if (is_responsive) {
      ++responsive_button_count;
      continue;
    }

    EXPECT_TRUE(std::ranges::contains(kNonOverflowingButtonIds, element_id))
        << "ToolbarButton '" << child->GetClassName() << "' ("
        << element_id.GetName()
        << ") is not handled by responsive toolbar. Add it to "
           "OverflowMenu::GetDefaultResponsiveElements() and "
           "ToolbarController::GetDefaultOverflowOrder(), or explicitly "
           "allowlist it in kNonOverflowingButtonIds if it must never "
           "overflow.";
  }

  EXPECT_GT(responsive_button_count, 0u);
}

class ToolbarViewInteriorMarginBrowserTestBase
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    if (GetParam()) {
      command_line->AppendSwitchASCII(switches::kForceUIDirection,
                                      switches::kForceDirectionRTL);
      command_line->AppendSwitchASCII(switches::kForceTextDirection,
                                      switches::kForceDirectionRTL);
    }
  }

  ToolbarView* toolbar() {
    return BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  }

  ToolbarButtonProvider* toolbar_button_provider() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->toolbar_button_provider();
  }

  views::FlexLayout* flex_layout() {
    return static_cast<views::FlexLayout*>(toolbar()->GetLayoutManager());
  }

  gfx::Insets default_margin() const {
    return GetLayoutInsets(LayoutInset::TOOLBAR_INTERIOR_MARGIN);
  }

  void ExpectDefaultMargins() {
    EXPECT_EQ(flex_layout()->interior_margin(), default_margin());
  }

  void ExpectLeadingMarginZeroed() {
    gfx::Insets expected = default_margin();
    expected.set_left(0);
    EXPECT_EQ(flex_layout()->interior_margin(), expected);
  }

  void ExpectTrailingMarginZeroed() {
    gfx::Insets expected = default_margin();
    expected.set_right(0);
    EXPECT_EQ(flex_layout()->interior_margin(), expected);
  }

  // Aligns the contextual tasks side panel to the right or left. The contextual
  // tasks button is placed on the toolbar edge next to the side panel.
  void SetContextualTasksRightAligned(bool right_aligned) {
    ScopedDictPrefUpdate(browser()->GetProfile()->GetPrefs(),
                         prefs::kSidePanelAlignmentOverrides)
        ->Set(SidePanelEntryIdToString(SidePanelEntryId::kContextualTasks),
              right_aligned);
  }
};

// Tests the baseline scenario without the ContextualTasks feature enabled in
// both LTR and RTL modes.
class ToolbarViewDefaultInteriorMarginBrowserTest
    : public ToolbarViewInteriorMarginBrowserTestBase {
 public:
  ToolbarViewDefaultInteriorMarginBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{
            contextual_tasks::kContextualTasks,
            contextual_tasks::kContextualTasksSidePanel,
            contextual_tasks::kContextualTasksRearchitecture,
            contextual_tasks::kContextualTasksSidePanelRearchitecture,
            contextual_tasks::kContextualTasksEphemeralBrandedEntryPoint,
            features::kWebUIToolbar, features::kWebUIBackForwardButton,
            features::kWebUIAppMenuButton});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(ToolbarViewDefaultInteriorMarginBrowserTest,
                       DefaultInteriorMarginWithoutFeature) {
  const bool is_rtl = GetParam();
  EXPECT_EQ(base::i18n::IsRTL(), is_rtl);

  ExpectDefaultMargins();
}

INSTANTIATE_TEST_SUITE_P(All,
                         ToolbarViewDefaultInteriorMarginBrowserTest,
                         testing::Bool());

class ToolbarViewGlicAvatarCrashTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  ToolbarViewGlicAvatarCrashTest() {
    const char* location =
        IsLeftOfProfile()
            ? features::kGlicToolbarButtonLocationLeftOfProfileChip
            : features::kGlicToolbarButtonLocationRightOfOmnibox;
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kInitialWebUI, {}},
        {features::kGlic, {}},
        {features::kGlicHorizontalTabToolbarButton, {}},
        {features::kGlicActorUi,
         {{features::kGlicActorUiTaskIconName, "true"}}},
        {features::kGlicToolbarButtonLocation,
         {{features::kGlicToolbarButtonLocationParam.name, location}}},
#if BUILDFLAG(IS_CHROMEOS)
        {chromeos::features::kFeatureManagementGlic, {}},
#endif
    };
    std::vector<base::test::FeatureRef> disabled_features = {
        features::kGlicCountryFiltering,
        features::kGlicLocaleFiltering,
        features::kWebUIGlicButton,
        features::kWebUIToolbar,
    };
    if (IsWebUIAvatarEnabled()) {
      enabled_features.push_back({features::kWebUIAvatarButton, {}});
    } else {
      disabled_features.push_back(features::kWebUIAvatarButton);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  bool IsLeftOfProfile() const { return std::get<0>(GetParam()); }
  bool IsWebUIAvatarEnabled() const { return std::get<1>(GetParam()); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(ToolbarViewGlicAvatarCrashTest,
                       ShowAndHideGlicSecondaryButton) {
  ToolbarView* toolbar_view =
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar();

  ASSERT_EQ(toolbar_view->avatar_toolbar_button() == nullptr,
            IsWebUIAvatarEnabled());

  views::LabelButton* glic_button = toolbar_view->GetGlicButton();
  ASSERT_TRUE(glic_button);
  ASSERT_EQ(glic_button->parent(), toolbar_view);

  // Show the Glic button first so sibling buttons anchored relative to a
  // visible Glic button (such as `contextual_tasks_button_`) settle into their
  // pre-task positions before recording `initial_index`.
  toolbar_view->SetGlicShowState(true);
  ASSERT_TRUE(glic_button->GetVisible());
  const size_t initial_index = toolbar_view->GetIndexOf(glic_button).value();

  auto expect_expected_slot = [&]() {
    EXPECT_EQ(toolbar_view->GetIndexOf(glic_button), initial_index);
    if (IsLeftOfProfile()) {
      views::View* expected_next =
          IsWebUIAvatarEnabled()
              ? static_cast<views::View*>(toolbar_view->overflow_button())
              : static_cast<views::View*>(
                    toolbar_view->avatar_toolbar_button());
      ASSERT_TRUE(expected_next);
      EXPECT_EQ(initial_index + 1, toolbar_view->GetIndexOf(expected_next));
    } else {
      ASSERT_LT(initial_index + 1, toolbar_view->children().size());
      EXPECT_TRUE(views::IsViewClass<ToolbarDivider>(
          toolbar_view->children()[initial_index + 1]));
      ASSERT_TRUE(toolbar_view->overflow_button());
      EXPECT_LT(initial_index + 1,
                toolbar_view->GetIndexOf(toolbar_view->overflow_button()));
    }
  };
  expect_expected_slot();

  auto* secondary_button = toolbar_view->glic_secondary_button();
  ASSERT_TRUE(secondary_button);
  EXPECT_FALSE(secondary_button->GetVisible());

  // Showing the Glic secondary button reparents `glic_button` into the actor
  // buttons container.
  toolbar_view->ShowGlicSecondaryButton();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(secondary_button->parent()->GetVisible());
  EXPECT_EQ(toolbar_view->GetGlicButton(), glic_button);
  EXPECT_EQ(glic_button->parent(), secondary_button->parent());
  EXPECT_NE(glic_button->parent(), toolbar_view);
  EXPECT_FALSE(toolbar_view->GetIndexOf(glic_button).has_value());

  // Hiding the Glic secondary button must not crash when `avatar_` is null and
  // must restore `glic_button` to its original toolbar index.
  toolbar_view->HideGlicSecondaryButton();
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_FALSE(secondary_button->parent()->GetVisible());
  EXPECT_TRUE(glic_button->GetVisible());
  EXPECT_EQ(toolbar_view->GetGlicButton(), glic_button);
  EXPECT_EQ(glic_button->parent(), toolbar_view);
  expect_expected_slot();

  // Re-running `FinalizeHideGlicSecondaryButton()` when `glic_button` is
  // already parented to `toolbar_view` must remain a no-op on child ordering.
  toolbar_view->FinalizeHideGlicSecondaryButton();
  expect_expected_slot();

  // Showing the secondary button while the Glic button is hidden must not
  // un-hide the Glic button or its container.
  toolbar_view->SetGlicShowState(false);
  ASSERT_FALSE(glic_button->GetVisible());
  toolbar_view->ShowGlicSecondaryButton();
  EXPECT_FALSE(glic_button->GetVisible());
  EXPECT_FALSE(secondary_button->parent()->GetVisible());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ToolbarViewGlicAvatarCrashTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

namespace {

constexpr char kAgentIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kAgentIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

ToolbarView* GetToolbar(BrowserWindowInterface* browser) {
  return BrowserView::GetBrowserViewForBrowser(browser)->toolbar();
}

agents::AgentToolbarButtonsContainer* GetAgentButtons(
    BrowserWindowInterface* browser) {
  return GetToolbar(browser)->agent_buttons_container_for_testing();
}

// Returns the agent buttons in `container`.
std::vector<agents::AgentToolbarButton*> GetAgentToolbarButtons(
    agents::AgentToolbarButtonsContainer* container) {
  std::vector<agents::AgentToolbarButton*> buttons;
  for (views::View* child : container->children()) {
    if (auto* button = views::AsViewClass<agents::AgentToolbarButton>(child)) {
      buttons.push_back(button);
    }
  }
  return buttons;
}

}  // namespace

class ToolbarViewAgentsTest : public InProcessBrowserTest {
 public:
  ToolbarViewAgentsTest() {
    feature_list_.InitAndEnableFeature(features::kAgents);
    ToolbarControllerUtil::SetPreventOverflowForTesting(false);
  }
  ~ToolbarViewAgentsTest() override {
    ToolbarControllerUtil::SetPreventOverflowForTesting(true);
  }

 protected:
  static agents::Agent MakeAgent(const char* id, const char16_t* title) {
    agents::Agent agent(id);
    agent.title = title;
    agent.icon = agents::Agent::GetPlaceholderIcon();
    return agent;
  }

  agents::AgentService* agent_service() {
    return agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  }

  // Gives the profile two agents, which the open window picks up.
  BrowserWindowInterface* SetTwoAgents() {
    std::vector<agents::Agent> agents;
    agents.push_back(MakeAgent(kAgentIdA, u"Agent A"));
    agents.push_back(MakeAgent(kAgentIdB, u"Agent B"));
    agent_service()->SetAgentsForTesting(std::move(agents));
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
    return browser();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       ShowsAgentButtonsRightOfLocationBar) {
  BrowserWindowInterface* browser = SetTwoAgents();
  ToolbarView* toolbar = GetToolbar(browser);
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser);
  ASSERT_TRUE(container);
  ASSERT_TRUE(toolbar->location_bar_view());
  EXPECT_EQ(2u, GetAgentToolbarButtons(container).size());
  EXPECT_TRUE(container->GetVisible());
  EXPECT_FALSE(container->bounds().IsEmpty());

  // The container sits to the right of the location bar (left of the Glic /
  // profile slot).
  const std::optional<size_t> location_index =
      toolbar->GetIndexOf(toolbar->location_bar_view());
  const std::optional<size_t> agent_index = toolbar->GetIndexOf(container);
  ASSERT_TRUE(location_index.has_value());
  ASSERT_TRUE(agent_index.has_value());
  EXPECT_LT(*location_index, *agent_index);
  EXPECT_LE(toolbar->location_bar_view()->bounds().right(), container->x());
  if (views::View* avatar = toolbar->avatar_toolbar_button()) {
    const std::optional<size_t> avatar_index = toolbar->GetIndexOf(avatar);
    ASSERT_TRUE(avatar_index.has_value());
    EXPECT_LT(*agent_index, *avatar_index);
  }
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest, NoAgentButtonsInIncognito) {
  EXPECT_FALSE(GetAgentButtons(CreateIncognitoBrowser()));
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest, NoAgentButtonsInGuest) {
  EXPECT_FALSE(GetAgentButtons(CreateGuestBrowser()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest, NoAgentButtonsInPopup) {
  EXPECT_FALSE(GetAgentButtons(CreateBrowserForPopup(browser()->GetProfile())));
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest, IsPositionInWindowCaption) {
  BrowserWindowInterface* browser = SetTwoAgents();
  ToolbarView* toolbar = GetToolbar(browser);
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser);
  ASSERT_TRUE(container);
  ASSERT_EQ(2u, GetAgentToolbarButtons(container).size());
  const views::View* first = GetAgentToolbarButtons(container)[0];
  const views::View* second = GetAgentToolbarButtons(container)[1];
  ASSERT_FALSE(first->bounds().IsEmpty());

  // An agent button is an interactive control, not caption.
  const gfx::Point on_button = views::View::ConvertPointToTarget(
      first, toolbar, first->GetLocalBounds().CenterPoint());
  EXPECT_FALSE(toolbar->IsPositionInWindowCaption(on_button));

  // The space between agent buttons stays draggable.
  if (second->x() <= first->bounds().right()) {
    GTEST_SKIP() << "No space between toolbar buttons in this layout.";
  }
  const gfx::Point between_buttons = views::View::ConvertPointToTarget(
      container, toolbar,
      gfx::Point(first->bounds().right(), first->bounds().CenterPoint().y()));
  EXPECT_TRUE(toolbar->IsPositionInWindowCaption(between_buttons));
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest, HidesAgentButtonsWhenNarrow) {
  if (features::IsWebUIToolbarFullyEnabled()) {
    GTEST_SKIP() << "C++ ToolbarController and FlexLayout overflow are "
                    "disabled when WebUIToolbar is fully enabled.";
  }
  BrowserWindowInterface* browser = SetTwoAgents();
  ToolbarView* toolbar = GetToolbar(browser);
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser);
  ASSERT_TRUE(container);
  auto is_visible = [&]() {
    return container->GetVisible() && !container->bounds().IsEmpty();
  };

  // The agent buttons can drop out entirely, so they don't add to the
  // toolbar's minimum width.
  const views::FlexSpecification* flex =
      container->GetProperty(views::kFlexBehaviorKey);
  ASSERT_TRUE(flex);
  EXPECT_EQ(0, flex->rule()
                   .Run(container, views::SizeBounds(0, views::SizeBound()))
                   .width());

  const int height = toolbar->GetPreferredSize().height();
  const int all_fit_width = toolbar->GetPreferredSize().width();
  const int min_width = toolbar->GetMinimumSize().width();

  toolbar->SetSize(gfx::Size(all_fit_width, height));
  EXPECT_TRUE(is_visible());

  // Hiding the agent buttons closes an open flyout, so it never anchors to an
  // invisible button.
  container->ShowFlyout(GetAgentToolbarButtons(container)[0]);
  EXPECT_TRUE(container->flyout_for_testing().IsShowing());
  toolbar->SetSize(gfx::Size(min_width, height));
  EXPECT_FALSE(is_visible());
  EXPECT_FALSE(container->flyout_for_testing().IsShowing());

  // The agent buttons come back when there is room again.
  toolbar->SetSize(gfx::Size(all_fit_width, height));
  EXPECT_TRUE(is_visible());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest, OpenWindowPicksUpAgents) {
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  ASSERT_TRUE(container);
  EXPECT_TRUE(GetAgentToolbarButtons(container).empty());
  EXPECT_FALSE(container->GetVisible());

  SetTwoAgents();
  EXPECT_EQ(2u, GetAgentToolbarButtons(container).size());
  EXPECT_TRUE(container->GetVisible());
  EXPECT_FALSE(container->bounds().IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       ChangingTheAgentsClosesTheFlyout) {
  SetTwoAgents();
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  ASSERT_TRUE(container);
  container->ShowFlyout(GetAgentToolbarButtons(container)[0]);
  ASSERT_TRUE(container->flyout_for_testing().IsShowing());

  std::vector<agents::Agent> agents;
  agents.push_back(MakeAgent(kAgentIdB, u"Agent B"));
  agent_service()->SetAgentsForTesting(std::move(agents));
  EXPECT_EQ(1u, GetAgentToolbarButtons(container).size());
  EXPECT_FALSE(container->flyout_for_testing().IsShowing());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       UnrelatedAgentChangesKeepFlyoutOpen) {
  using Target = agents::AgentFlyoutBubbleController::Target;

  SetTwoAgents();
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  ASSERT_TRUE(container);
  std::vector<agents::AgentToolbarButton*> initial =
      GetAgentToolbarButtons(container);
  ASSERT_EQ(2u, initial.size());
  agents::AgentToolbarButton* button_b = initial[1];
  container->ShowFlyout(button_b);
  ASSERT_TRUE(container->flyout_for_testing().IsShowingFor(
      Target::ForAgent(kAgentIdB)));

  // Removing A shifts B from index 1 to 0 while keeping B's flyout open.
  std::vector<agents::Agent> only_b;
  only_b.push_back(MakeAgent(kAgentIdB, u"Agent B"));
  agent_service()->SetAgentsForTesting(std::move(only_b));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  std::vector<agents::AgentToolbarButton*> after_remove =
      GetAgentToolbarButtons(container);
  ASSERT_EQ(1u, after_remove.size());
  EXPECT_EQ(button_b, after_remove[0]);
  EXPECT_TRUE(container->flyout_for_testing().IsShowingFor(
      Target::ForAgent(kAgentIdB)));

  // Re-adding A shifts B back to index 1 while keeping B's flyout open.
  SetTwoAgents();
  std::vector<agents::AgentToolbarButton*> after_add =
      GetAgentToolbarButtons(container);
  ASSERT_EQ(2u, after_add.size());
  EXPECT_EQ(button_b, after_add[1]);
  EXPECT_TRUE(container->flyout_for_testing().IsShowingFor(
      Target::ForAgent(kAgentIdB)));
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       UpdatingAnAgentKeepsTheFlyoutOpen) {
  SetTwoAgents();
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  ASSERT_TRUE(container);
  views::View* button = GetAgentToolbarButtons(container)[0];
  container->ShowFlyout(views::AsViewClass<agents::AgentToolbarButton>(button));
  ASSERT_TRUE(container->flyout_for_testing().IsShowing());

  std::vector<agents::Agent> agents = agent_service()->agents();
  agents[0].title = u"Renamed";
  agents[0].icon =
      ui::ImageModel::FromImageSkia(gfx::test::CreateImageSkia(32));
  agent_service()->SetAgentsForTesting(std::move(agents));
  EXPECT_EQ(button, GetAgentToolbarButtons(container)[0]);
  EXPECT_TRUE(container->flyout_for_testing().IsShowing());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       ShowFlyoutKeepsCompletedConversationsUnseen) {
  SetTwoAgents();
  agents::AgentService* service = agent_service();
  ASSERT_TRUE(service);

  agents::Agent::Conversation finished;
  finished.id = "done";
  finished.title = u"Done";
  finished.status = agents::Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service->SetConversations(kAgentIdA, {finished}));
  ASSERT_EQ(agents::Agent::Status::kUnseenCompleted,
            service->GetAgent(kAgentIdA)->GetStatus());

  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  ASSERT_TRUE(container);
  ASSERT_EQ(2u, GetAgentToolbarButtons(container).size());

  container->ShowFlyout(GetAgentToolbarButtons(container)[0]);
  EXPECT_TRUE(container->flyout_for_testing().IsShowing());
  EXPECT_EQ(agents::Agent::Status::kUnseenCompleted,
            service->GetAgent(kAgentIdA)->GetStatus());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       AgentToolbarButtonReflectsStatusTransitions) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      agents::prefs::kAgentsShowNotificationCenterButton, false);
  SetTwoAgents();
  agents::AgentService* service = agent_service();
  ASSERT_TRUE(service);
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  ASSERT_TRUE(container);
  ASSERT_EQ(2u, GetAgentToolbarButtons(container).size());

  auto* button = GetAgentToolbarButtons(container)[0];
  ASSERT_TRUE(button);
  EXPECT_EQ(agents::Agent::Status::kIdle, button->status());
  EXPECT_FALSE(button->StatusOverlayForTesting()->GetVisible());

  agents::Agent::Conversation conv;
  conv.id = "task-1";
  conv.title = u"Draft proposal";
  conv.status = agents::Agent::Conversation::Status::kOngoing;
  ASSERT_TRUE(service->SetConversations(kAgentIdA, {conv}));
  EXPECT_EQ(agents::Agent::Status::kOngoing, button->status());
  EXPECT_TRUE(button->StatusOverlayForTesting()->GetVisible());
  EXPECT_EQ(u"Agent A - Working", button->GetTooltipText());

  conv.status = agents::Agent::Conversation::Status::kNeedsHumanInput;
  ASSERT_TRUE(service->SetConversations(kAgentIdA, {conv}));
  EXPECT_EQ(agents::Agent::Status::kNeedsHumanInput, button->status());
  EXPECT_TRUE(button->StatusOverlayForTesting()->GetVisible());
  EXPECT_EQ(u"Agent A - Needs your input", button->GetTooltipText());

  conv.status = agents::Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service->SetConversations(kAgentIdA, {conv}));
  EXPECT_EQ(agents::Agent::Status::kUnseenCompleted, button->status());
  EXPECT_TRUE(button->StatusOverlayForTesting()->GetVisible());
  EXPECT_EQ(u"Agent A - Completed", button->GetTooltipText());

  container->MarkConversationsSeen(kAgentIdA);
  EXPECT_EQ(agents::Agent::Status::kIdle, button->status());
  EXPECT_FALSE(button->StatusOverlayForTesting()->GetVisible());
  EXPECT_EQ(u"Agent A", button->GetTooltipText());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       SwitchesEntryPointPositionViaPref) {
  BrowserWindowInterface* browser = SetTwoAgents();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  ToolbarView* toolbar = GetToolbar(browser);
  agents::AgentToolbarButtonsContainer* toolbar_container =
      GetAgentButtons(browser);
  agents::AgentToolbarButtonsContainer* tabstrip_container =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  ASSERT_TRUE(toolbar_container);
  ASSERT_TRUE(tabstrip_container);
  ASSERT_TRUE(toolbar->location_bar_view());

  PrefService* prefs = browser->GetProfile()->GetPrefs();

  // Default: right of the omnibox (left of the Glic / profile slot), TOP_RIGHT
  // flyout arrow.
  EXPECT_TRUE(toolbar_container->GetVisible());
  EXPECT_FALSE(tabstrip_container->GetVisible());
  const std::optional<size_t> default_index =
      toolbar->GetIndexOf(toolbar_container);
  ASSERT_TRUE(default_index.has_value());
  EXPECT_LT(*toolbar->GetIndexOf(toolbar->location_bar_view()), *default_index);
  if (views::View* extensions_container =
          toolbar->extensions_container_for_testing()) {
    EXPECT_LT(*toolbar->GetIndexOf(extensions_container), *default_index);
  }
  EXPECT_EQ(views::BubbleBorder::TOP_RIGHT,
            toolbar_container->flyout_for_testing().arrow());

  // Left of omnibox: immediately before location_bar_view_, TOP_LEFT arrow.
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kLeftOfOmnibox));
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(toolbar_container->GetVisible());
  EXPECT_FALSE(tabstrip_container->GetVisible());
  EXPECT_EQ(*toolbar->GetIndexOf(toolbar_container) + 1,
            *toolbar->GetIndexOf(toolbar->location_bar_view()));
  EXPECT_LE(toolbar_container->bounds().right(),
            toolbar->location_bar_view()->x());
  EXPECT_EQ(views::BubbleBorder::TOP_LEFT,
            toolbar_container->flyout_for_testing().arrow());

  // Tab strip: hides toolbar container and shows tab strip container.
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kTabStrip));
  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(toolbar_container->GetVisible());
  EXPECT_TRUE(tabstrip_container->GetVisible());

  // Back to right of omnibox: restores left-of-Glic / profile slot.
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kRightOfOmnibox));
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(toolbar_container->GetVisible());
  EXPECT_FALSE(tabstrip_container->GetVisible());
  EXPECT_EQ(*default_index, *toolbar->GetIndexOf(toolbar_container));
  EXPECT_EQ(views::BubbleBorder::TOP_RIGHT,
            toolbar_container->flyout_for_testing().arrow());
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       NotificationCenterButtonIsLastWhenLeftOfOmnibox) {
  BrowserWindowInterface* browser = SetTwoAgents();
  browser->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kLeftOfOmnibox));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser));
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser);
  ASSERT_TRUE(container);
  EXPECT_TRUE(views::IsViewClass<agents::AgentNotificationCenterToolbarButton>(
      container->children().back()));
}

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsTest,
                       ToggleFlyoutOpensClosesAndPromotesHoverFlyout) {
  SetTwoAgents();
  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  ASSERT_TRUE(container);
  auto* button = GetAgentToolbarButtons(container)[0];
  ASSERT_TRUE(button);

  // Opening via hover shows a non-persistent hover flyout.
  container->ShowFlyout(button, /*persistent=*/false);
  EXPECT_TRUE(container->flyout_for_testing().IsShowing());
  EXPECT_TRUE(container->flyout_for_testing().is_showing_for_hover());

  // Clicking (ToggleFlyout) while hover flyout is open promotes it to
  // persistent instead of closing it.
  container->ToggleFlyout(button);
  EXPECT_TRUE(container->flyout_for_testing().IsShowing());
  EXPECT_FALSE(container->flyout_for_testing().is_showing_for_hover());

  // Clicking again closes the persistent flyout.
  container->ToggleFlyout(button);
  EXPECT_FALSE(container->flyout_for_testing().IsShowing());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !container->flyout_for_testing()
                .bubble_manager_for_testing()
                ->GetBubbleWidget();
  }));

  // Clicking once more opens a persistent flyout directly.
  container->ToggleFlyout(button);
  EXPECT_TRUE(container->flyout_for_testing().IsShowing());
  EXPECT_FALSE(container->flyout_for_testing().is_showing_for_hover());
}

class ToolbarViewAgentsDisabledTest : public InProcessBrowserTest {
 public:
  ToolbarViewAgentsDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kAgents);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsDisabledTest, NoAgentButtons) {
  EXPECT_FALSE(GetAgentButtons(browser()));
}

class ToolbarViewAgentsWebUILocationBarTest : public InProcessBrowserTest {
 public:
  ToolbarViewAgentsWebUILocationBarTest() {
    feature_list_.InitWithFeatures({features::kAgents, features::kInitialWebUI,
                                    features::kWebUILocationBar},
                                   {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Agent toolbar buttons do not support the WebUI location bar yet, so enabling
// `features::kAgents` disables the WebUI location bar and shows the Views
// location bar and agent buttons.
IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsWebUILocationBarTest,
                       DisablesWebUILocationBarAndShowsAgentButtons) {
  EXPECT_FALSE(features::IsWebUILocationBarEnabled());
  EXPECT_TRUE(GetToolbar(browser())->location_bar_view());
  EXPECT_TRUE(GetAgentButtons(browser()));
}

class ToolbarViewAgentsWebUIToolbarTest : public InProcessBrowserTest {
 public:
  ToolbarViewAgentsWebUIToolbarTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, features::kInitialWebUI, features::kWebUIToolbar},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// When `features::kWebUIToolbar` is enabled while `IsWebUILocationBarEnabled()`
// is false (e.g. under `features::kAgents`), right-of-omnibox controls must not
// be enabled in the single `WebUIToolbarWebView` (which sits before the Views
// `LocationBarView`), so Extensions and other right-side controls remain to the
// right of the omnibox.
IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsWebUIToolbarTest,
                       KeepsRightOfOmniboxControlsRightOfViewsLocationBar) {
  EXPECT_TRUE(features::IsWebUIToolbarEnabled());
  EXPECT_TRUE(features::IsWebUIBackForwardButtonEnabled());
  EXPECT_TRUE(features::IsWebUIReloadButtonEnabled());
  EXPECT_TRUE(features::IsWebUIHomeButtonEnabled());
  EXPECT_TRUE(features::IsWebUISplitTabsButtonEnabled());

  EXPECT_FALSE(features::IsWebUILocationBarEnabled());
  EXPECT_FALSE(features::IsWebUIToolbarFullyEnabled());
  EXPECT_FALSE(features::IsWebUIExtensionsContainerEnabled());
  EXPECT_FALSE(features::IsWebUIPinnedToolbarActionsEnabled());
  EXPECT_FALSE(features::IsWebUIBatterySaverButtonEnabled());
  EXPECT_FALSE(features::IsWebUIPerformanceInterventionButtonEnabled());
  EXPECT_FALSE(features::IsWebUIMediaButtonEnabled());
  EXPECT_FALSE(features::IsWebUIGlicButtonEnabled());
  EXPECT_FALSE(features::IsWebUIAvatarButtonEnabled());
  EXPECT_FALSE(features::IsWebUIAppMenuButtonEnabled());

  ToolbarView* toolbar = GetToolbar(browser());
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  WebUIToolbarWebView* toolbar_webview =
      toolbar->GetWebUIToolbarViewForTesting();
  LocationBarView* location_bar = toolbar->location_bar_view();
  ExtensionsToolbarDesktop* extensions_container =
      toolbar->extensions_container_for_testing();
  agents::AgentToolbarButtonsContainer* agent_buttons =
      GetAgentButtons(browser());
  AvatarToolbarButton* avatar = toolbar->avatar_toolbar_button();
  OverflowButton* overflow = toolbar->overflow_button();
  views::View* app_menu = toolbar->GetViewByID(VIEW_ID_APP_MENU);

  ASSERT_TRUE(toolbar_webview);
  ASSERT_TRUE(location_bar);
  ASSERT_TRUE(extensions_container);
  ASSERT_TRUE(agent_buttons);
  ASSERT_TRUE(avatar);
  ASSERT_TRUE(overflow);
  ASSERT_TRUE(app_menu);

  const std::optional<size_t> webview_index =
      toolbar->GetIndexOf(toolbar_webview);
  const std::optional<size_t> location_bar_index =
      toolbar->GetIndexOf(location_bar);
  const std::optional<size_t> extensions_index =
      toolbar->GetIndexOf(extensions_container);
  const std::optional<size_t> agent_buttons_index =
      toolbar->GetIndexOf(agent_buttons);
  const std::optional<size_t> avatar_index = toolbar->GetIndexOf(avatar);
  const std::optional<size_t> overflow_index = toolbar->GetIndexOf(overflow);
  const std::optional<size_t> app_menu_index = toolbar->GetIndexOf(app_menu);

  ASSERT_TRUE(webview_index.has_value());
  ASSERT_TRUE(location_bar_index.has_value());
  ASSERT_TRUE(extensions_index.has_value());
  ASSERT_TRUE(agent_buttons_index.has_value());
  ASSERT_TRUE(avatar_index.has_value());
  ASSERT_TRUE(overflow_index.has_value());
  ASSERT_TRUE(app_menu_index.has_value());

  EXPECT_LT(*webview_index, *location_bar_index);
  EXPECT_LT(*location_bar_index, *extensions_index);
  EXPECT_LT(*location_bar_index, *agent_buttons_index);
  EXPECT_LT(*extensions_index, *avatar_index);
  EXPECT_LT(*avatar_index, *overflow_index);
  EXPECT_LT(*overflow_index, *app_menu_index);

  EXPECT_LE(toolbar_webview->bounds().right(), location_bar->x());
  EXPECT_LE(location_bar->bounds().right(), app_menu->x());
  if (avatar->GetVisible()) {
    EXPECT_LE(location_bar->bounds().right(), avatar->x());
  }
}

class ToolbarViewAgentsGlicLocationTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ToolbarViewAgentsGlicLocationTest() {
    const char* location =
        IsLeftOfProfile()
            ? features::kGlicToolbarButtonLocationLeftOfProfileChip
            : features::kGlicToolbarButtonLocationRightOfOmnibox;
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kAgents, {}},
        {features::kGlic, {}},
        {features::kGlicHorizontalTabToolbarButton, {}},
        {features::kGlicActorUi,
         {{features::kGlicActorUiTaskIconName, "true"}}},
        {features::kGlicToolbarButtonLocation,
         {{features::kGlicToolbarButtonLocationParam.name, location}}},
#if BUILDFLAG(IS_CHROMEOS)
        {chromeos::features::kFeatureManagementGlic, {}},
#endif
    };
    // Disable `kInitialWebUI` so intervening toolbar controls remain native
    // Views children rather than moving into `WebUIToolbarWebView` under
    // fieldtrial_testing_config.json, preserving the child-index distinction
    // between right-of-omnibox and left-of-profile-chip.
    feature_list_.InitWithFeaturesAndParameters(
        enabled_features,
        {features::kGlicCountryFiltering, features::kGlicLocaleFiltering,
         features::kInitialWebUI, features::kWebUIGlicButton,
         features::kWebUIToolbar});
  }

  bool IsLeftOfProfile() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(ToolbarViewAgentsGlicLocationTest,
                       ShowsAgentButtonsImmediatelyLeftOfGlicButton) {
  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  agents::Agent a(kAgentIdA);
  a.title = u"Agent A";
  a.icon = agents::Agent::GetPlaceholderIcon();
  agents::Agent b(kAgentIdB);
  b.title = u"Agent B";
  b.icon = agents::Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(a), std::move(b)});

  ToolbarView* toolbar = GetToolbar(browser());
  toolbar->SetGlicShowState(true);
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::test::RunScheduledLayout(browser_view);

  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  views::LabelButton* glic_button = toolbar->GetGlicButton();
  ASSERT_TRUE(container);
  ASSERT_TRUE(glic_button);
  ASSERT_TRUE(container->GetVisible());
  ASSERT_TRUE(glic_button->GetVisible());

  auto expect_immediately_left_of_glic = [&]() {
    const std::optional<size_t> agent_index = toolbar->GetIndexOf(container);
    const std::optional<size_t> glic_index = toolbar->GetIndexOf(glic_button);
    ASSERT_TRUE(agent_index.has_value());
    ASSERT_TRUE(glic_index.has_value());
    EXPECT_LT(*agent_index, *glic_index);
    EXPECT_LE(container->bounds().right(), glic_button->x());
    // No other visible toolbar views sit between the agent container and the
    // Glic button.
    for (size_t i = *agent_index + 1; i < *glic_index; ++i) {
      EXPECT_FALSE(toolbar->children()[i]->GetVisible());
    }
    if (!IsLeftOfProfile()) {
      const std::optional<size_t> location_index =
          toolbar->GetIndexOf(toolbar->location_bar_view());
      ASSERT_TRUE(location_index.has_value());
      EXPECT_EQ(*location_index + 1, *agent_index);
      EXPECT_LE(toolbar->location_bar_view()->bounds().right(), container->x());
    }
  };

  expect_immediately_left_of_glic();

  // Switching to left-of-omnibox and back restores immediately left of Glic.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kLeftOfOmnibox));
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(*toolbar->GetIndexOf(container) + 1,
            *toolbar->GetIndexOf(toolbar->location_bar_view()));

  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kRightOfOmnibox));
  views::test::RunScheduledLayout(browser_view);
  expect_immediately_left_of_glic();

  // Toggling the split Glic secondary button preserves the agent container's
  // position immediately left of the Glic button.
  toolbar->ShowGlicSecondaryButton();
  toolbar->HideGlicSecondaryButton();
  toolbar->FinalizeHideGlicSecondaryButton();
  EXPECT_EQ(glic_button->parent(), toolbar);
  expect_immediately_left_of_glic();
}

IN_PROC_BROWSER_TEST_P(ToolbarViewAgentsGlicLocationTest,
                       FollowGlicPositionsLeftOfGlicAndSurvivesSplitToggle) {
  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  agents::Agent a(kAgentIdA);
  a.title = u"Agent A";
  a.icon = agents::Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(a)});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ToolbarView* toolbar = GetToolbar(browser());
  toolbar->SetGlicShowState(true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kFollowGlic));
  views::test::RunScheduledLayout(browser_view);

  agents::AgentToolbarButtonsContainer* container = GetAgentButtons(browser());
  agents::AgentToolbarButtonsContainer* tabstrip_container =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  views::LabelButton* glic_button = toolbar->GetGlicButton();
  ASSERT_TRUE(container);
  ASSERT_TRUE(tabstrip_container);
  ASSERT_TRUE(glic_button);
  EXPECT_TRUE(container->GetVisible());
  EXPECT_FALSE(tabstrip_container->GetVisible());
  EXPECT_TRUE(glic_button->GetVisible());
  EXPECT_EQ(views::BubbleBorder::TOP_RIGHT,
            container->flyout_for_testing().arrow());

  auto expect_immediately_left_of_glic = [&]() {
    const std::optional<size_t> location_index =
        toolbar->GetIndexOf(toolbar->location_bar_view());
    const std::optional<size_t> agent_index = toolbar->GetIndexOf(container);
    const views::View* glic_slot =
        glic_button->parent() == toolbar ? glic_button : glic_button->parent();
    const std::optional<size_t> glic_slot_index =
        toolbar->GetIndexOf(glic_slot);
    ASSERT_TRUE(location_index.has_value());
    ASSERT_TRUE(agent_index.has_value());
    ASSERT_TRUE(glic_slot_index.has_value());
    EXPECT_LT(*agent_index, *glic_slot_index);
    for (size_t i = *agent_index + 1; i < *glic_slot_index; ++i) {
      EXPECT_FALSE(toolbar->children()[i]->GetVisible());
    }
    EXPECT_LE(container->bounds().right(), glic_slot->x());
    if (IsLeftOfProfile()) {
      EXPECT_GT(*agent_index, *location_index + 1);
      if (toolbar->avatar_toolbar_button()) {
        EXPECT_LT(*glic_slot_index,
                  *toolbar->GetIndexOf(toolbar->avatar_toolbar_button()));
      }
    } else {
      EXPECT_EQ(*location_index + 1, *agent_index);
    }
  };
  expect_immediately_left_of_glic();

  // Showing and hiding the Glic secondary button reparents `glic_button`; the
  // agent buttons must remain immediately left of Glic throughout.
  toolbar->ShowGlicSecondaryButton();
  views::test::RunScheduledLayout(browser_view);
  expect_immediately_left_of_glic();

  // Toggling away and back to FollowGlic while split-button is active still
  // anchors immediately left of the split container.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kLeftOfOmnibox));
  views::test::RunScheduledLayout(browser_view);
  EXPECT_LT(*toolbar->GetIndexOf(container),
            *toolbar->GetIndexOf(toolbar->location_bar_view()));
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kFollowGlic));
  views::test::RunScheduledLayout(browser_view);
  expect_immediately_left_of_glic();

  toolbar->HideGlicSecondaryButton();
  views::test::RunScheduledLayout(browser_view);
  expect_immediately_left_of_glic();
}

INSTANTIATE_TEST_SUITE_P(All,
                         ToolbarViewAgentsGlicLocationTest,
                         testing::Bool());

class ToolbarViewAgentsGlicIneligibleTest : public InProcessBrowserTest {
 public:
  ToolbarViewAgentsGlicIneligibleTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents},
        {features::kGlic, features::kGlicHorizontalTabToolbarButton,
         features::kGlicHorizontalTabToolbarButtonWhitespace});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ToolbarViewAgentsGlicIneligibleTest,
                       FollowGlicFallsBackToToolbarWhenGlicIneligible) {
  ASSERT_FALSE(glic::GlicEnabling::IsProfileEligible(browser()->GetProfile()));
  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  agents::Agent a(kAgentIdA);
  a.title = u"Agent A";
  a.icon = agents::Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(a)});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kFollowGlic));
  views::test::RunScheduledLayout(browser_view);

  agents::AgentToolbarButtonsContainer* toolbar_container =
      GetAgentButtons(browser());
  agents::AgentToolbarButtonsContainer* tabstrip_container =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  ASSERT_TRUE(toolbar_container);
  ASSERT_TRUE(tabstrip_container);
  EXPECT_TRUE(toolbar_container->GetVisible());
  EXPECT_FALSE(tabstrip_container->GetVisible());
}

class ToolbarViewWebUIToolbarGuardsTest : public InProcessBrowserTest {
 public:
  ToolbarViewWebUIToolbarGuardsTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIToolbar},
        {features::kAgents});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that normal windows use the WebUI location bar for page actions,
// while popup windows (`DisplayMode::kLocation`) with WebUI toolbar enabled
// return null from `GetExtensionsContainerViews()` and fall through to their
// native `LocationBarView` in `GetPageActionViewInterface()`.
IN_PROC_BROWSER_TEST_F(ToolbarViewWebUIToolbarGuardsTest,
                       PopupHandlesNullWebViewAndNativeLocationBar) {
  ASSERT_TRUE(features::IsWebUIExtensionsContainerEnabled());
  ASSERT_TRUE(features::IsWebUILocationBarEnabled());

  BrowserView* normal_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(normal_view);
  WebUIToolbarWebView* normal_webview =
      normal_view->toolbar()->GetWebUIToolbarViewForTesting();
  ASSERT_NE(normal_webview, nullptr);
  ASSERT_NE(normal_webview->GetLocationBar(), nullptr);
  EXPECT_EQ(normal_view->toolbar()->location_bar_view(), nullptr);
  page_actions::PageActionViewInterface* webui_zoom_action =
      normal_view->toolbar_button_provider()->GetPageActionViewInterface(
          kActionShowZoomBubble);
  ASSERT_NE(webui_zoom_action, nullptr);
  EXPECT_EQ(webui_zoom_action,
            normal_webview->GetLocationBar()->GetPageActionViewInterface(
                kActionShowZoomBubble));

  BrowserWindowInterface* popup =
      CreateBrowserForPopup(browser()->GetProfile());
  BrowserView* popup_view = BrowserView::GetBrowserViewForBrowser(popup);
  ASSERT_TRUE(popup_view);
  ToolbarView* popup_toolbar = popup_view->toolbar();
  ASSERT_TRUE(popup_toolbar);
  ASSERT_TRUE(popup_toolbar->location_bar_view());
  EXPECT_EQ(popup_toolbar->GetWebUIToolbarViewForTesting(), nullptr);

  ToolbarButtonProvider* provider = popup_view->toolbar_button_provider();
  ASSERT_TRUE(provider);
  EXPECT_EQ(provider->GetExtensionsContainerViews(), nullptr);

  page_actions::PageActionViewInterface* zoom_action =
      provider->GetPageActionViewInterface(kActionShowZoomBubble);
  ASSERT_NE(zoom_action, nullptr);
  EXPECT_EQ(zoom_action, popup_toolbar->location_bar_view()
                             ->page_action_container()
                             ->EnsurePageActionView(kActionShowZoomBubble));
}

// Verifies that a `ToolbarView` constructed before `Init()` safely handles
// `IDC_BACK`/`IDC_FORWARD` command observer notifications and returns null from
// WebUI-backed getters when `toolbar_webview_` has not been created yet.
IN_PROC_BROWSER_TEST_F(ToolbarViewWebUIToolbarGuardsTest,
                       PreInitCommandUpdatesAndGettersDoNotCrash) {
  ASSERT_TRUE(features::IsWebUIBackForwardButtonEnabled());
  ASSERT_TRUE(features::IsWebUIExtensionsContainerEnabled());
  ASSERT_TRUE(features::IsWebUILocationBarEnabled());

  testing::NiceMock<MockBrowserWindowInterface> mock_browser;
  ON_CALL(mock_browser, GetProfile())
      .WillByDefault(testing::Return(browser()->GetProfile()));
  ui::UnownedUserDataHost& user_data_host =
      mock_browser.GetUnownedUserDataHost();
  ui::ScopedUnownedUserData<WindowFeatureController> window_feature_controller(
      user_data_host, *WindowFeatureController::From(browser()));
  ASSERT_TRUE(
      WindowFeatureController::From(&mock_browser)
          ->SupportsWindowFeature(
              WindowFeatureController::WindowFeature::kFeatureTabStrip));
  chrome::BrowserCommandController* command_controller =
      chrome::BrowserCommandController::From(browser());
  ui::ScopedUnownedUserData<chrome::BrowserCommandController>
      scoped_command_controller(user_data_host, *command_controller);

  ToolbarView uninitialized_toolbar(&mock_browser, /*browser_view=*/nullptr);
  ASSERT_EQ(uninitialized_toolbar.GetWebUIToolbarViewForTesting(), nullptr);
  ASSERT_EQ(uninitialized_toolbar.location_bar_view(), nullptr);
  ToolbarButtonProvider* provider = ToolbarButtonProvider::From(&mock_browser);
  ASSERT_EQ(provider, &uninitialized_toolbar);

  const bool initial_back = command_controller->IsCommandEnabled(IDC_BACK);
  const bool initial_forward =
      command_controller->IsCommandEnabled(IDC_FORWARD);
  command_controller->UpdateCommandEnabled(IDC_BACK, !initial_back);
  command_controller->UpdateCommandEnabled(IDC_FORWARD, !initial_forward);
  command_controller->UpdateCommandEnabled(IDC_BACK, initial_back);
  command_controller->UpdateCommandEnabled(IDC_FORWARD, initial_forward);

  EXPECT_EQ(provider->GetExtensionsContainerViews(), nullptr);
  EXPECT_EQ(provider->GetPageActionViewInterface(kActionShowZoomBubble),
            nullptr);
}

// Verifies that regular and Incognito profiles still initialize the WebUI
// extensions container and expose it through `GetExtensionsContainerViews()`.
IN_PROC_BROWSER_TEST_F(ToolbarViewWebUIToolbarGuardsTest,
                       RegularAndIncognitoHaveWebUIExtensionsContainer) {
  ASSERT_TRUE(features::IsWebUIExtensionsContainerEnabled());

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  ASSERT_TRUE(incognito_browser->GetProfile()->IsIncognitoProfile());

  for (BrowserWindowInterface* target_browser :
       {static_cast<BrowserWindowInterface*>(browser()), incognito_browser}) {
    EXPECT_NE(ExtensionsContainer::From(*target_browser), nullptr);
    BrowserView* view = BrowserView::GetBrowserViewForBrowser(target_browser);
    ASSERT_TRUE(view);
    WebUIToolbarWebView* webview =
        view->toolbar()->GetWebUIToolbarViewForTesting();
    ASSERT_NE(webview, nullptr);
    ToolbarButtonProvider* provider = view->toolbar_button_provider();
    ASSERT_TRUE(provider);
    EXPECT_NE(provider->GetExtensionsContainerViews(), nullptr);
    EXPECT_EQ(provider->GetExtensionsContainerViews(),
              webview->extensions_container_views());
  }
}

#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that Guest sessions do not initialize the WebUI extensions
// container, matching the native Views `ToolbarView::Init()` behavior.
IN_PROC_BROWSER_TEST_F(ToolbarViewWebUIToolbarGuardsTest,
                       GuestSessionHasNoWebUIExtensionsContainer) {
  ASSERT_TRUE(features::IsWebUIExtensionsContainerEnabled());

  BrowserWindowInterface* guest_browser = CreateGuestBrowser();
  ASSERT_TRUE(guest_browser);
  ASSERT_TRUE(guest_browser->GetProfile()->IsGuestSession());

  BrowserView* guest_view =
      BrowserView::GetBrowserViewForBrowser(guest_browser);
  ASSERT_TRUE(guest_view);
  WebUIToolbarWebView* guest_webview =
      guest_view->toolbar()->GetWebUIToolbarViewForTesting();
  ASSERT_NE(guest_webview, nullptr);
  ASSERT_NE(guest_webview->GetWidget(), nullptr);
  EXPECT_EQ(ExtensionsContainer::From(*guest_browser), nullptr);

  ToolbarButtonProvider* provider = guest_view->toolbar_button_provider();
  ASSERT_TRUE(provider);
  EXPECT_EQ(provider->GetExtensionsContainerViews(), nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

class ToolbarViewPartialWebUIToolbarTest : public InProcessBrowserTest {
 public:
  ToolbarViewPartialWebUIToolbarTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIReloadButton},
        {features::kWebUILocationBar, features::kWebUIToolbar});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that when `toolbar_webview_` is present for a partial WebUI toolbar
// without a WebUI location bar, `GetPageActionViewInterface()` falls through to
// the native `LocationBarView`.
IN_PROC_BROWSER_TEST_F(ToolbarViewPartialWebUIToolbarTest,
                       PageActionFallsThroughWhenWebUILocationBarDisabled) {
  ASSERT_TRUE(features::IsWebUIToolbarEnabled());
  ASSERT_FALSE(features::IsWebUILocationBarEnabled());

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  ToolbarView* toolbar = browser_view->toolbar();
  ASSERT_TRUE(toolbar);
  WebUIToolbarWebView* webview = toolbar->GetWebUIToolbarViewForTesting();
  ASSERT_NE(webview, nullptr);
  EXPECT_EQ(webview->GetLocationBar(), nullptr);
  ASSERT_NE(toolbar->location_bar_view(), nullptr);

  page_actions::PageActionViewInterface* zoom_action =
      browser_view->toolbar_button_provider()->GetPageActionViewInterface(
          kActionShowZoomBubble);
  ASSERT_NE(zoom_action, nullptr);
  EXPECT_EQ(zoom_action, toolbar->location_bar_view()
                             ->page_action_container()
                             ->EnsurePageActionView(kActionShowZoomBubble));
}
