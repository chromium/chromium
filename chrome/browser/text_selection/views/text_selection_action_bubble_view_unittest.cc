// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/views/text_selection_action_bubble_view.h"

#include <algorithm>
#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"

namespace text_selection {
namespace {

constexpr char16_t kDefaultPillLabel[] = u"6:00 AM PST \u00B7 Copy";
constexpr char16_t kDefaultAccessibleName[] = u"Copy 6:00 AM PST";

views::BubbleDialogDelegate* GetBubbleDelegate(
    const views::ScopedWidget& widget) {
  return widget ? widget->widget_delegate()->AsBubbleDialogDelegate() : nullptr;
}

void ClickActionButton(views::MdTextButton* button) {
  const ui::MouseEvent click(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(button).NotifyClick(click);
}

class TextSelectionActionBubbleViewTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    parent_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    parent_widget_->SetBounds(gfx::Rect(50, 50, 600, 400));
    parent_widget_->Show();
  }

  void TearDown() override {
    if (parent_widget_) {
      parent_widget_->CloseNow();
      parent_widget_.reset();
    }
    ChromeViewsTestBase::TearDown();
  }

  gfx::Rect PrimaryWorkArea() const {
    return display::Screen::Get()->GetPrimaryDisplay().work_area();
  }

  gfx::Rect DefaultContainerBounds() const {
    const gfx::Rect work_area = PrimaryWorkArea();
    return gfx::Rect(work_area.x(), work_area.y(),
                     std::min(work_area.width(), 800),
                     std::min(work_area.height(), 600));
  }

  views::ScopedWidget CreateShownBubble(
      const gfx::Rect& anchor_rect,
      const gfx::Rect& container_bounds,
      const std::u16string& pill_label = kDefaultPillLabel,
      const std::u16string& accessible_name = kDefaultAccessibleName,
      base::OnceClosure on_action_clicked = base::DoNothing(),
      views::ScopedWidget::OnCloseCallback on_widget_closed =
          base::DoNothing()) {
    views::ScopedWidget widget = TextSelectionActionBubbleView::CreateWidget(
        parent_widget_->GetNativeView(), anchor_rect, container_bounds,
        pill_label, accessible_name, std::move(on_action_clicked),
        std::move(on_widget_closed));
    if (widget) {
      widget->ShowInactive();
    }
    return widget;
  }

  std::unique_ptr<views::Widget> parent_widget_;
};

TEST_F(TextSelectionActionBubbleViewTest,
       CreatesNonActivatingWidgetClosesBeforeClickCallbackAndSupportsFallback) {
  const gfx::Rect container_bounds = DefaultContainerBounds();
  const gfx::Rect anchor_rect(container_bounds.x() + 100,
                              container_bounds.y() + 100, 120, 20);

  int click_count = 0;
  int close_count = 0;
  bool widget_closed_before_click_callback = false;
  views::ScopedWidget bubble_widget;
  bubble_widget = CreateShownBubble(
      anchor_rect, container_bounds, kDefaultPillLabel, kDefaultAccessibleName,
      base::BindOnce(
          [](int* count, views::ScopedWidget* widget, bool* closed_before) {
            ++(*count);
            *closed_before = !(*widget);
          },
          &click_count, &bubble_widget, &widget_closed_before_click_callback),
      base::BindOnce(
          [](int* count, views::Widget::ClosedReason reason) {
            ++(*count);
            EXPECT_EQ(reason,
                      views::Widget::ClosedReason::kAcceptButtonClicked);
          },
          &close_count));

  ASSERT_TRUE(bubble_widget);
  views::BubbleDialogDelegate* bubble = GetBubbleDelegate(bubble_widget);
  ASSERT_NE(bubble, nullptr);
  EXPECT_EQ(bubble->anchor_widget(), parent_widget_.get());
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_FALSE(bubble->CanActivate());
  EXPECT_FALSE(bubble_widget->CanActivate());
  EXPECT_FALSE(bubble_widget->IsActive());
  EXPECT_EQ(bubble->GetAccessibleWindowRole(), ax::mojom::Role::kDialog);
  EXPECT_EQ(bubble->GetAccessibleWindowTitle(), kDefaultAccessibleName);

  views::MdTextButton* button =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<views::MdTextButton>(
              TextSelectionActionBubbleView::kActionButtonElementId,
              views::ElementTrackerViews::GetContextForWidget(
                  bubble_widget.get()),
              /*require_visible=*/true);
  ASSERT_NE(button, nullptr);
  EXPECT_EQ(button->GetText(), kDefaultPillLabel);
  EXPECT_EQ(button->GetViewAccessibility().GetCachedName(),
            kDefaultAccessibleName);
  EXPECT_FALSE(button->GetRequestFocusOnPress());
  EXPECT_EQ(button->GetFocusBehavior(), views::View::FocusBehavior::NEVER);

  ClickActionButton(button);

  EXPECT_EQ(click_count, 1);
  EXPECT_EQ(close_count, 1);
  EXPECT_TRUE(widget_closed_before_click_callback);
  EXPECT_FALSE(bubble_widget);

  // Empty `accessible_name` falls back to `pill_label` for the window title.
  views::ScopedWidget fallback_widget = CreateShownBubble(
      anchor_rect, container_bounds, kDefaultPillLabel, std::u16string());
  ASSERT_TRUE(fallback_widget);
  EXPECT_EQ(GetBubbleDelegate(fallback_widget)->GetAccessibleWindowTitle(),
            kDefaultPillLabel);
  fallback_widget = views::ScopedWidget();
}

TEST_F(TextSelectionActionBubbleViewTest,
       PositionsBelowAnchorFlipsAboveOnMarginOrOverflowAndClampsWhenTight) {
  const gfx::Rect work_area = PrimaryWorkArea();
  const gfx::Rect container_bounds = DefaultContainerBounds();

  // Normal placement: plenty of vertical space below anchor -> below anchor.
  const gfx::Rect top_anchor(container_bounds.x() + 120,
                             container_bounds.y() + 100, 120, 20);
  views::ScopedWidget below_widget =
      CreateShownBubble(top_anchor, container_bounds);
  ASSERT_TRUE(below_widget);
  views::BubbleDialogDelegate* below_bubble = GetBubbleDelegate(below_widget);
  EXPECT_EQ(below_bubble->arrow(), views::BubbleBorder::TOP_LEFT);
  EXPECT_GE(below_bubble->GetBubbleBounds().y(), top_anchor.bottom());
  below_widget = views::ScopedWidget();

  // Within the 64 DIP bottom margin (54 DIP remaining below anchor) even where
  // a compact pill would otherwise fit vertically -> flips above anchor.
  const gfx::Rect margin_anchor(container_bounds.x() + 120,
                                container_bounds.bottom() - 74, 120, 20);
  views::ScopedWidget margin_widget =
      CreateShownBubble(margin_anchor, container_bounds);
  ASSERT_TRUE(margin_widget);
  views::BubbleDialogDelegate* margin_bubble = GetBubbleDelegate(margin_widget);
  EXPECT_EQ(margin_bubble->arrow(), views::BubbleBorder::BOTTOM_LEFT);
  EXPECT_LE(margin_bubble->GetBubbleBounds().bottom(), margin_anchor.y());
  margin_widget = views::ScopedWidget();

  // Short container where the bubble fits neither below nor above -> stays
  // TOP_LEFT and clamps vertically inside `short_container`.
  const gfx::Rect short_container(work_area.x() + 40, work_area.y() + 40, 400,
                                  80);
  const gfx::Rect cramped_anchor(short_container.x() + 40,
                                 short_container.y() + 30, 100, 20);
  views::ScopedWidget cramped_widget =
      CreateShownBubble(cramped_anchor, short_container);
  ASSERT_TRUE(cramped_widget);
  views::BubbleDialogDelegate* cramped_bubble =
      GetBubbleDelegate(cramped_widget);
  EXPECT_EQ(cramped_bubble->arrow(), views::BubbleBorder::TOP_LEFT);
  const gfx::Rect cramped_bounds = cramped_bubble->GetBubbleBounds();
  EXPECT_GE(cramped_bounds.y(), short_container.y());
  EXPECT_LE(cramped_bounds.bottom(), short_container.bottom());
  cramped_widget = views::ScopedWidget();
}

TEST_F(TextSelectionActionBubbleViewTest,
       ClampsToContainerWorkAreaElidesLongLabelAndMirrorsInRtl) {
  const gfx::Rect work_area = PrimaryWorkArea();
  const gfx::Rect container_bounds(work_area.x() + 20, work_area.y() + 20,
                                   std::min(work_area.width() - 40, 760),
                                   std::min(work_area.height() - 40, 560));

  // Anchor right against the container's right edge.
  const gfx::Rect right_anchor(container_bounds.right() - 10,
                               container_bounds.y() + 100, 10, 20);
  views::ScopedWidget right_widget =
      CreateShownBubble(right_anchor, container_bounds);
  ASSERT_TRUE(right_widget);
  const gfx::Rect right_bounds =
      GetBubbleDelegate(right_widget)->GetBubbleBounds();
  EXPECT_LE(right_bounds.right(), container_bounds.right());
  EXPECT_GE(right_bounds.x(), container_bounds.x());
  right_widget = views::ScopedWidget();

  // Anchor left of the container's left edge.
  const gfx::Rect left_anchor(container_bounds.x() - 30,
                              container_bounds.y() + 100, 10, 20);
  views::ScopedWidget left_widget =
      CreateShownBubble(left_anchor, container_bounds);
  ASSERT_TRUE(left_widget);
  const gfx::Rect left_bounds =
      GetBubbleDelegate(left_widget)->GetBubbleBounds();
  EXPECT_GE(left_bounds.x(), container_bounds.x());
  EXPECT_LE(left_bounds.right(), container_bounds.right());
  left_widget = views::ScopedWidget();

  // Container extending beyond the display work area clamps to the work-area
  // intersection.
  const gfx::Rect oversized_container(work_area.x() + 20, work_area.y() + 20,
                                      work_area.width() + 200,
                                      work_area.height() + 200);
  const gfx::Rect edge_anchor(work_area.right() - 10, work_area.y() + 100, 10,
                              20);
  views::ScopedWidget work_area_widget =
      CreateShownBubble(edge_anchor, oversized_container);
  ASSERT_TRUE(work_area_widget);
  EXPECT_LE(GetBubbleDelegate(work_area_widget)->GetBubbleBounds().right(),
            work_area.right());
  work_area_widget = views::ScopedWidget();

  // Overlong pill label in a narrow container caps button width so the bubble
  // never overflows past the container's right edge.
  const gfx::Rect narrow_container(work_area.x() + 20, work_area.y() + 20, 140,
                                   300);
  const gfx::Rect narrow_anchor(narrow_container.x() + 10,
                                narrow_container.y() + 40, 40, 20);
  views::ScopedWidget narrow_widget = CreateShownBubble(
      narrow_anchor, narrow_container,
      std::u16string(80, u'W') + u" \u00B7 Copy", kDefaultAccessibleName);
  ASSERT_TRUE(narrow_widget);
  const gfx::Rect narrow_bounds =
      GetBubbleDelegate(narrow_widget)->GetBubbleBounds();
  EXPECT_GE(narrow_bounds.x(), narrow_container.x());
  EXPECT_LE(narrow_bounds.right(), narrow_container.right());
  narrow_widget = views::ScopedWidget();

  // Under RTL locales, BubbleDialogDelegate mirrors TOP_LEFT -> TOP_RIGHT and
  // an anchor near the left edge triggers left-edge clamping inside container.
  {
    base::i18n::ScopedDefaultIcuLocale scoped_rtl(
        base::i18n::GetKnownLanguageTag("ar"));
    const gfx::Rect rtl_anchor(container_bounds.x() + 10,
                               container_bounds.y() + 100, 10, 20);
    views::ScopedWidget rtl_widget =
        CreateShownBubble(rtl_anchor, container_bounds);
    ASSERT_TRUE(rtl_widget);
    views::BubbleDialogDelegate* rtl_bubble = GetBubbleDelegate(rtl_widget);
    EXPECT_EQ(rtl_bubble->arrow(), views::BubbleBorder::TOP_RIGHT);
    const gfx::Rect rtl_bounds = rtl_bubble->GetBubbleBounds();
    EXPECT_GE(rtl_bounds.x(), container_bounds.x());
    EXPECT_LE(rtl_bounds.right(), container_bounds.right());
    rtl_widget = views::ScopedWidget();
  }
}

TEST_F(TextSelectionActionBubbleViewTest,
       OwnWidgetMoveIgnoredParentMoveOrCloseDismissesAndGuardsInvalidInputs) {
  const gfx::Rect container_bounds(50, 50, 600, 400);
  const gfx::Rect anchor_rect(120, 150, 120, 20);

  // Moving/resizing the bubble's own widget must NOT collide with
  // `BubbleDialogDelegate`'s deprecated `OnWidgetBoundsChanged` or close the
  // bubble; moving the parent window dismisses it without firing click.
  int action_count = 0;
  int move_close_count = 0;
  views::ScopedWidget moved_widget = CreateShownBubble(
      anchor_rect, container_bounds, kDefaultPillLabel, kDefaultAccessibleName,
      base::BindOnce([](int* count) { ++(*count); }, &action_count),
      base::BindOnce(
          [](int* count, views::Widget::ClosedReason) { ++(*count); },
          &move_close_count));
  ASSERT_TRUE(moved_widget);

  gfx::Rect shifted_bubble_bounds = moved_widget->GetWindowBoundsInScreen();
  shifted_bubble_bounds.Offset(10, 10);
  moved_widget->SetBounds(shifted_bubble_bounds);
  EXPECT_EQ(move_close_count, 0);
  ASSERT_TRUE(moved_widget);
  EXPECT_TRUE(moved_widget->IsVisible());

  parent_widget_->SetBounds(gfx::Rect(110, 90, 600, 400));
  EXPECT_EQ(move_close_count, 1);
  EXPECT_EQ(action_count, 0);
  EXPECT_FALSE(moved_widget);

  // Asynchronous parent `Close()` dismisses the bubble immediately via
  // `OnWidgetClosing` without firing the action callback.
  int async_close_count = 0;
  std::unique_ptr<views::Widget> closing_parent =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  closing_parent->SetBounds(gfx::Rect(50, 50, 600, 400));
  closing_parent->Show();
  views::ScopedWidget async_widget =
      TextSelectionActionBubbleView::CreateWidget(
          closing_parent->GetNativeView(), anchor_rect, container_bounds,
          kDefaultPillLabel, kDefaultAccessibleName,
          base::BindOnce([](int* count) { ++(*count); }, &action_count),
          base::BindOnce(
              [](int* count, views::Widget::ClosedReason) { ++(*count); },
              &async_close_count));
  ASSERT_TRUE(async_widget);
  async_widget->ShowInactive();

  closing_parent->Close();
  EXPECT_EQ(async_close_count, 1);
  EXPECT_EQ(action_count, 0);
  EXPECT_FALSE(async_widget);

  // Creating a bubble for an already-closing parent returns empty.
  ASSERT_TRUE(closing_parent->IsClosed());
  EXPECT_FALSE(TextSelectionActionBubbleView::CreateWidget(
      closing_parent->GetNativeView(), anchor_rect, container_bounds,
      kDefaultPillLabel, kDefaultAccessibleName, base::DoNothing()));
  closing_parent->CloseNow();

  // Direct `CloseNow()` on parent tears down a live bubble synchronously.
  int destroy_close_count = 0;
  views::ScopedWidget closing_widget = CreateShownBubble(
      anchor_rect, container_bounds, kDefaultPillLabel, kDefaultAccessibleName,
      base::BindOnce([](int* count) { ++(*count); }, &action_count),
      base::BindOnce(
          [](int* count, views::Widget::ClosedReason) { ++(*count); },
          &destroy_close_count));
  ASSERT_TRUE(closing_widget);

  parent_widget_->CloseNow();
  parent_widget_.reset();
  EXPECT_EQ(destroy_close_count, 1);
  EXPECT_EQ(action_count, 0);
  EXPECT_FALSE(closing_widget);

  // Invalid inputs (null parent, empty anchor, empty pill label) return empty.
  std::unique_ptr<views::Widget> valid_parent =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  valid_parent->Show();
  EXPECT_FALSE(TextSelectionActionBubbleView::CreateWidget(
      gfx::NativeView(), anchor_rect, container_bounds, kDefaultPillLabel,
      kDefaultAccessibleName, base::DoNothing()));
  EXPECT_FALSE(TextSelectionActionBubbleView::CreateWidget(
      valid_parent->GetNativeView(), gfx::Rect(), container_bounds,
      kDefaultPillLabel, kDefaultAccessibleName, base::DoNothing()));
  EXPECT_FALSE(TextSelectionActionBubbleView::CreateWidget(
      valid_parent->GetNativeView(), anchor_rect, container_bounds,
      std::u16string(), kDefaultAccessibleName, base::DoNothing()));
  valid_parent->CloseNow();
}

}  // namespace
}  // namespace text_selection
