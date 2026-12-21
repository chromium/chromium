// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/horizontal/tab_scroll_button_container.h"

#include <memory>

#include "base/i18n/rtl.h"
#include "base/test/icu_test_util.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_highlight.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/animation/ink_drop_impl.h"
#include "ui/views/animation/test/ink_drop_impl_test_api.h"
#include "ui/views/background.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/scrollbar/scroll_bar.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

using TabScrollButtonContainerTest = ChromeViewsTestBase;

TEST_F(TabScrollButtonContainerTest,
       ScrollButtonsHaveExpectedColorsWhenActiveAndInactive) {
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetContentsView(
      std::make_unique<TabScrollButtonContainer>(&browser_window_interface));
  widget->ShowInactive();
  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget.get());
  auto* start_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kStartScrollButton, context);
  auto* end_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kEndScrollButton, context);
  ASSERT_NE(start_button, nullptr);
  ASSERT_NE(end_button, nullptr);

  auto active_lock = widget->LockPaintAsActive();
  ASSERT_TRUE(widget->ShouldPaintAsActive());
  views::InkDrop::Get(start_button)->GetInkDrop()->SetHovered(true);
  views::InkDrop::Get(end_button)->GetInkDrop()->SetHovered(true);
  views::test::InkDropImplTestApi start_ink_drop_api(
      static_cast<views::InkDropImpl*>(
          views::InkDrop::Get(start_button)->GetInkDrop()));
  views::test::InkDropImplTestApi end_ink_drop_api(
      static_cast<views::InkDropImpl*>(
          views::InkDrop::Get(end_button)->GetInkDrop()));
  ASSERT_NE(start_ink_drop_api.highlight(), nullptr);
  ASSERT_NE(end_ink_drop_api.highlight(), nullptr);

  const ui::ColorProvider* color_provider = widget->GetColorProvider();
  const SkColor expected_active_bg_color =
      color_provider->GetColor(kColorNewTabButtonBackgroundFrameActive);
  const SkColor expected_active_fg_color =
      color_provider->GetColor(kColorTabForegroundInactiveFrameActive);
  const SkColor expected_active_hover_color =
      SkColorSetA(color_provider->GetColor(kColorTabStripControlButtonInkDrop),
                  SK_AlphaOPAQUE);
  EXPECT_EQ(start_button->GetBackgroundColor(),
            kColorNewTabButtonBackgroundFrameActive);
  EXPECT_EQ(end_button->GetBackgroundColor(),
            kColorNewTabButtonBackgroundFrameActive);
  EXPECT_EQ(color_provider->GetColor(start_button->GetBackgroundColor()),
            expected_active_bg_color);
  EXPECT_EQ(color_provider->GetColor(end_button->GetBackgroundColor()),
            expected_active_bg_color);
  EXPECT_EQ(color_provider->GetColor(start_button->GetForegroundColor()),
            expected_active_fg_color);
  EXPECT_EQ(color_provider->GetColor(end_button->GetForegroundColor()),
            expected_active_fg_color);
  EXPECT_EQ(start_button->GetImageModel(views::Button::STATE_DISABLED)
                ->GetVectorIcon()
                .color()
                .ResolveToSkColor(color_provider),
            SkColorSetA(expected_active_fg_color, gfx::kDisabledControlAlpha));
  EXPECT_EQ(end_button->GetImageModel(views::Button::STATE_DISABLED)
                ->GetVectorIcon()
                .color()
                .ResolveToSkColor(color_provider),
            SkColorSetA(expected_active_fg_color, gfx::kDisabledControlAlpha));
  EXPECT_EQ(start_ink_drop_api.highlight()
                ->layer()
                ->AsSolidColor()
                ->background_color()
                .toSkColor(),
            expected_active_hover_color);
  EXPECT_EQ(end_ink_drop_api.highlight()
                ->layer()
                ->AsSolidColor()
                ->background_color()
                .toSkColor(),
            expected_active_hover_color);

  active_lock.reset();

  ASSERT_FALSE(widget->ShouldPaintAsActive());
  ASSERT_NE(start_ink_drop_api.highlight(), nullptr);
  ASSERT_NE(end_ink_drop_api.highlight(), nullptr);
  const SkColor expected_inactive_bg_color =
      color_provider->GetColor(kColorNewTabButtonBackgroundFrameInactive);
  const SkColor expected_inactive_fg_color =
      color_provider->GetColor(kColorTabForegroundInactiveFrameInactive);
  const SkColor expected_inactive_hover_color = SkColorSetA(
      color_provider->GetColor(kColorTabStripControlButtonInkDropFrameInactive),
      SK_AlphaOPAQUE);
  EXPECT_NE(expected_active_bg_color, expected_inactive_bg_color);
  EXPECT_NE(expected_active_hover_color, expected_inactive_hover_color);
  EXPECT_EQ(start_button->GetBackgroundColor(),
            kColorNewTabButtonBackgroundFrameInactive);
  EXPECT_EQ(end_button->GetBackgroundColor(),
            kColorNewTabButtonBackgroundFrameInactive);
  EXPECT_EQ(color_provider->GetColor(start_button->GetBackgroundColor()),
            expected_inactive_bg_color);
  EXPECT_EQ(color_provider->GetColor(end_button->GetBackgroundColor()),
            expected_inactive_bg_color);
  EXPECT_EQ(color_provider->GetColor(start_button->GetForegroundColor()),
            expected_inactive_fg_color);
  EXPECT_EQ(color_provider->GetColor(end_button->GetForegroundColor()),
            expected_inactive_fg_color);
  EXPECT_EQ(start_ink_drop_api.highlight()
                ->layer()
                ->AsSolidColor()
                ->background_color()
                .toSkColor(),
            expected_inactive_hover_color);
  EXPECT_EQ(end_ink_drop_api.highlight()
                ->layer()
                ->AsSolidColor()
                ->background_color()
                .toSkColor(),
            expected_inactive_hover_color);
}

TEST_F(TabScrollButtonContainerTest,
       IphOnlyTriggersWhenContainerIsActuallyDrawn) {
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  testing::NiceMock<MockBrowserUserEducationInterface> user_education(
      &browser_window_interface);
  ON_CALL(user_education, HasFeaturePromoBeenDismissed(testing::Ref(
                              feature_engagement::kIPHTabScrollButtonFeature)))
      .WillByDefault(testing::Return(false));
  ON_CALL(user_education, MaybeShowFeaturePromo(testing::_))
      .WillByDefault(testing::Return(true));

  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* root_container =
      widget->SetContentsView(std::make_unique<views::View>());
  TabScrollButtonContainer* scroll_container = root_container->AddChildView(
      std::make_unique<TabScrollButtonContainer>(&browser_window_interface));
  scroll_container->SetVisible(false);

  // Showing the widget propagates a visibility change with `visible = true`
  // from the RootView even though `scroll_container` is hidden. The IPH
  // must not trigger while the container is not drawn.
  EXPECT_CALL(user_education, MaybeShowFeaturePromo(testing::_)).Times(0);
  widget->ShowInactive();
  task_environment()->FastForwardBy(base::Seconds(5));
  testing::Mock::VerifyAndClearExpectations(&user_education);

  // Hiding before the delay elapses should also cancel the IPH timer.
  scroll_container->SetVisible(true);
  task_environment()->FastForwardBy(base::Seconds(1));
  scroll_container->SetVisible(false);
  EXPECT_CALL(user_education, MaybeShowFeaturePromo(testing::_)).Times(0);
  task_environment()->FastForwardBy(base::Seconds(5));
  testing::Mock::VerifyAndClearExpectations(&user_education);

  // Keeping the container drawn for the full delay triggers the IPH.
  EXPECT_CALL(
      user_education,
      MaybeShowFeaturePromo(testing::Field(
          &user_education::FeaturePromoParams::feature,
          testing::Property(
              &raw_ref<const base::Feature>::get,
              testing::Ref(feature_engagement::kIPHTabScrollButtonFeature)))))
      .Times(1);
  scroll_container->SetVisible(true);
  task_environment()->FastForwardBy(base::Seconds(5));
}

TEST_F(TabScrollButtonContainerTest,
       ScrollButtonsRemainNotAccessibilityFocusableWhenAncestorHidden) {
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* root_container =
      widget->SetContentsView(std::make_unique<views::View>());
  root_container->SetVisible(false);
  TabScrollButtonContainer* scroll_container = root_container->AddChildView(
      std::make_unique<TabScrollButtonContainer>(&browser_window_interface));
  widget->ShowInactive();

  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget.get());
  auto* start_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kStartScrollButton, context);
  auto* end_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kEndScrollButton, context);
  ASSERT_NE(start_button, nullptr);
  ASSERT_NE(end_button, nullptr);

  // Toggling `scroll_container` visible while an ancestor is hidden must not
  // leave its buttons accessibility-focusable.
  scroll_container->SetVisible(false);
  scroll_container->SetVisible(true);
  EXPECT_FALSE(scroll_container->IsDrawn());
  EXPECT_FALSE(start_button->GetViewAccessibility().IsAccessibilityFocusable());
  EXPECT_FALSE(end_button->GetViewAccessibility().IsAccessibilityFocusable());

  // Once the ancestor becomes visible, the buttons become focusable again.
  root_container->SetVisible(true);
  EXPECT_TRUE(scroll_container->IsDrawn());
  EXPECT_TRUE(start_button->GetViewAccessibility().IsAccessibilityFocusable());
  EXPECT_TRUE(end_button->GetViewAccessibility().IsAccessibilityFocusable());
}

TEST_F(TabScrollButtonContainerTest,
       ScrollButtonsEnabledStateFollowsScrollPosition) {
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* root_container =
      widget->SetContentsView(std::make_unique<views::View>());
  auto* scroll_view =
      root_container->AddChildView(std::make_unique<views::ScrollView>(
          views::ScrollView::ScrollWithLayers::kEnabled));
  scroll_view->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kHiddenButEnabled);
  scroll_view->SetVerticalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  auto* contents = scroll_view->SetContents(std::make_unique<views::View>());
  contents->SetSize(gfx::Size(800, 40));
  scroll_view->SetBounds(0, 0, 300, 40);
  scroll_view->InvalidateLayout();
  views::test::RunScheduledLayout(scroll_view);

  TabScrollButtonContainer* scroll_container = root_container->AddChildView(
      std::make_unique<TabScrollButtonContainer>(&browser_window_interface));
  scroll_container->SetBounds(300, 0, 60, 40);
  scroll_container->SetScrollView(scroll_view);
  widget->ShowInactive();

  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget.get());
  auto* start_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kStartScrollButton, context);
  auto* end_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kEndScrollButton, context);
  ASSERT_NE(start_button, nullptr);
  ASSERT_NE(end_button, nullptr);

  // At the start offset, only the end scroll button should be enabled.
  EXPECT_FALSE(start_button->GetEnabled());
  EXPECT_FALSE(start_button->GetViewAccessibility().GetIsEnabled());
  EXPECT_TRUE(end_button->GetEnabled());
  EXPECT_TRUE(end_button->GetViewAccessibility().GetIsEnabled());

  // Disabled scroll buttons must not show an ink-drop hover highlight.
  ui::MouseEvent mouse_enter(ui::EventType::kMouseEntered, gfx::Point(5, 5),
                             gfx::Point(5, 5), ui::EventTimeForNow(), 0, 0);
  start_button->OnMouseEntered(mouse_enter);
  EXPECT_FALSE(views::InkDrop::Get(start_button)->GetHighlighted());
  EXPECT_EQ(views::InkDrop::Get(start_button)->GetMode(),
            views::InkDropHost::InkDropMode::OFF);
  EXPECT_EQ(views::InkDrop::Get(end_button)->GetMode(),
            views::InkDropHost::InkDropMode::ON);

  // In the middle, both scroll buttons should be enabled.
  scroll_view->ScrollToOffset({100.0f, 0.0f});
  EXPECT_TRUE(start_button->GetEnabled());
  EXPECT_TRUE(end_button->GetEnabled());
  EXPECT_EQ(views::InkDrop::Get(start_button)->GetMode(),
            views::InkDropHost::InkDropMode::ON);

  // At the max scroll offset, only the start scroll button should be enabled.
  const float max_pos = scroll_view->horizontal_scroll_bar()->GetMaxPosition();
  scroll_view->ScrollToOffset({max_pos, 0.0f});
  EXPECT_TRUE(start_button->GetEnabled());
  EXPECT_FALSE(end_button->GetEnabled());
  EXPECT_FALSE(end_button->GetViewAccessibility().GetIsEnabled());

  // Clicking the start button when within one page of the start disables it
  // for the target offset, then updates again when animation finishes.
  scroll_view->ScrollToOffset({50.0f, 0.0f});
  EXPECT_TRUE(start_button->GetEnabled());
  EXPECT_TRUE(end_button->GetEnabled());
  ui::MouseEvent click_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(start_button).NotifyClick(click_event);
  EXPECT_FALSE(start_button->GetEnabled());
  EXPECT_TRUE(end_button->GetEnabled());
  task_environment()->FastForwardBy(base::Milliseconds(500));
  EXPECT_FALSE(start_button->GetEnabled());
  EXPECT_TRUE(end_button->GetEnabled());
  EXPECT_EQ(scroll_view->CurrentOffset().x(), 0.0f);

  // Expanding contents while scrolled to the prior end re-enables end button
  // after layout.
  scroll_view->ScrollToOffset({max_pos, 0.0f});
  EXPECT_FALSE(end_button->GetEnabled());
  contents->SetSize(gfx::Size(1200, 40));
  scroll_view->InvalidateLayout();
  views::test::RunScheduledLayout(scroll_view);
  scroll_container->UpdateButtonStates();
  EXPECT_TRUE(end_button->GetEnabled());

  scroll_container->SetScrollView(nullptr);
}

TEST_F(TabScrollButtonContainerTest,
       ScrollButtonsEnabledStateFollowsScrollPositionRTL) {
  base::test::ScopedRestoreICUDefaultLocale scoped_locale("he");
  ASSERT_TRUE(base::i18n::IsRTL());

  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* root_container =
      widget->SetContentsView(std::make_unique<views::View>());
  auto* scroll_view =
      root_container->AddChildView(std::make_unique<views::ScrollView>(
          views::ScrollView::ScrollWithLayers::kEnabled));
  scroll_view->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kHiddenButEnabled);
  scroll_view->SetVerticalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  auto* contents = scroll_view->SetContents(std::make_unique<views::View>());
  contents->SetSize(gfx::Size(800, 40));
  scroll_view->SetBounds(0, 0, 300, 40);
  scroll_view->InvalidateLayout();
  views::test::RunScheduledLayout(scroll_view);

  TabScrollButtonContainer* scroll_container = root_container->AddChildView(
      std::make_unique<TabScrollButtonContainer>(&browser_window_interface));
  scroll_container->SetScrollView(scroll_view);
  widget->ShowInactive();

  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget.get());
  auto* start_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kStartScrollButton, context);
  auto* end_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kEndScrollButton, context);
  ASSERT_NE(start_button, nullptr);
  ASSERT_NE(end_button, nullptr);

  // In RTL at the logical start (offset 0), the physical-right button
  // (`end_scroll_button_`, backwards) is disabled and the physical-left button
  // (`start_scroll_button_`, forward) is enabled.
  EXPECT_TRUE(start_button->GetEnabled());
  EXPECT_FALSE(end_button->GetEnabled());

  scroll_view->ScrollToOffset({100.0f, 0.0f});
  EXPECT_TRUE(start_button->GetEnabled());
  EXPECT_TRUE(end_button->GetEnabled());

  const float max_pos = scroll_view->horizontal_scroll_bar()->GetMaxPosition();
  scroll_view->ScrollToOffset({max_pos, 0.0f});
  EXPECT_FALSE(start_button->GetEnabled());
  EXPECT_TRUE(end_button->GetEnabled());

  scroll_container->SetScrollView(nullptr);
}

// Verifies that scroll buttons span the full tab strip height via vertical
// border insets while keeping the painted pill centered and passing top/bottom
// inset points through to window caption when restored
// (https://crbug.com/584340829).
TEST_F(TabScrollButtonContainerTest,
       ScrollButtonsSpanTabStripHeightWithVerticalBorderInsets) {
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* root_container =
      widget->SetContentsView(std::make_unique<views::View>());
  TabScrollButtonContainer* scroll_container = root_container->AddChildView(
      std::make_unique<TabScrollButtonContainer>(&browser_window_interface));
  const int strip_height = GetLayoutConstant(LayoutConstant::kTabStripHeight);
  const int overlap =
      GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap);
  const int extra_vertical_space =
      strip_height - overlap - TabStripControlButton::kButtonSize.height();
  const int expected_top = extra_vertical_space / 2;
  const int expected_bottom = extra_vertical_space - expected_top + overlap;
  const gfx::Insets expected_insets =
      gfx::Insets::TLBR(expected_top, 0, expected_bottom, 0);
  ASSERT_GT(expected_top, 0);
  ASSERT_GT(expected_bottom, 0);

  const gfx::Size pref_size = scroll_container->GetPreferredSize();
  scroll_container->SetBounds(0, 0, pref_size.width(), strip_height);
  views::test::RunScheduledLayout(scroll_container);
  widget->ShowInactive();

  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget.get());
  auto* start_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kStartScrollButton, context);
  auto* end_button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<TabStripControlButton>(
              TabScrollButtonContainer::kEndScrollButton, context);
  ASSERT_NE(start_button, nullptr);
  ASSERT_NE(end_button, nullptr);

  EXPECT_EQ(pref_size.height(), strip_height);
  for (TabStripControlButton* button : {start_button, end_button}) {
    SCOPED_TRACE(button == start_button ? "start_button" : "end_button");
    EXPECT_EQ(button->GetInsets(), expected_insets);
    EXPECT_EQ(button->y(), 0);
    EXPECT_EQ(button->height(), strip_height);
    EXPECT_EQ(
        button->GetContentsBounds(),
        gfx::Rect(0, expected_top, TabStripControlButton::kButtonSize.width(),
                  TabStripControlButton::kButtonSize.height()));
    const int center_x = button->width() / 2;
    const gfx::Point top_center(center_x, 0);
    const gfx::Point above_pill(center_x, expected_top - 1);
    const gfx::Point pill_top(center_x, expected_top);
    const gfx::Point pill_center = button->GetContentsBounds().CenterPoint();
    const gfx::Point bottom_inset(center_x, button->height() - 1);
    EXPECT_FALSE(button->HitTestPoint(top_center));
    EXPECT_FALSE(button->HitTestPoint(above_pill));
    EXPECT_TRUE(button->HitTestPoint(pill_top));
    EXPECT_TRUE(button->HitTestPoint(pill_center));
    EXPECT_FALSE(button->HitTestPoint(bottom_inset));
    for (const gfx::Point& caption_pt :
         {top_center, above_pill, bottom_inset}) {
      gfx::Point pt_in_container = caption_pt;
      views::View::ConvertPointToTarget(button, scroll_container,
                                        &pt_in_container);
      EXPECT_TRUE(scroll_container->IsPositionInWindowCaption(pt_in_container));
    }
    gfx::Point pill_in_container = pill_center;
    views::View::ConvertPointToTarget(button, scroll_container,
                                      &pill_in_container);
    EXPECT_FALSE(
        scroll_container->IsPositionInWindowCaption(pill_in_container));

    // Verify `AddedToWidget()` -> `UpdateColors()` painted the circular pill
    // inside the vertical border insets, leaving top/bottom inset pixels clear.
    gfx::Canvas canvas(button->size(), /*image_scale=*/1.0f,
                       /*is_opaque=*/false);
    ASSERT_NE(button->background(), nullptr);
    button->background()->Paint(&canvas, button);
    const SkBitmap bitmap = canvas.GetBitmap();
    EXPECT_EQ(SkColorGetA(bitmap.getColor(center_x, 0)), 0u);
    EXPECT_EQ(SkColorGetA(bitmap.getColor(center_x, button->height() - 1)), 0u);
    EXPECT_GT(SkColorGetA(bitmap.getColor(center_x, expected_top + 2)), 0u);
  }
}
