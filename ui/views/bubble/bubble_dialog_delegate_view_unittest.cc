// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/bubble/bubble_dialog_delegate_view.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/i18n/rtl.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/hit_test.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider_key.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_type.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#include "ui/events/event_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/test/ink_drop_host_test_api.h"
#include "ui/views/animation/test/test_ink_drop.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/interaction/element_highlighter_views.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/view_subregion_anchor.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/test_views.h"
#include "ui/views/test/test_widget_observer.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace views {

using test::TestInkDrop;

namespace {
constexpr gfx::Size kContentSize = gfx::Size(200, 200);
}

class TestBubbleDialogDelegateView : public BubbleDialogDelegateView {
  METADATA_HEADER(TestBubbleDialogDelegateView, BubbleDialogDelegateView)

 public:
  explicit TestBubbleDialogDelegateView(views::View* anchor_view)
      : TestBubbleDialogDelegateView(views::BubbleAnchor(anchor_view)) {}

  explicit TestBubbleDialogDelegateView(views::BubbleAnchor anchor)
      : BubbleDialogDelegateView(anchor,
                                 BubbleBorder::TOP_LEFT,
                                 BubbleBorder::NO_SHADOW,
                                 true) {
    view_->SetFocusBehavior(FocusBehavior::ALWAYS);
    AddChildViewRaw(view_.get());
  }
  ~TestBubbleDialogDelegateView() override = default;
  TestBubbleDialogDelegateView(const TestBubbleDialogDelegateView&) = delete;
  TestBubbleDialogDelegateView& operator=(const TestBubbleDialogDelegateView&) =
      delete;

  using BubbleDialogDelegateView::SetAnchorView;

  // Creates a plain BubbleDialogDelegateView with the anchor-only constructor.
  static std::unique_ptr<BubbleDialogDelegateView> CreateWithAnchorOnly(
      View* anchor_view) {
    return std::make_unique<BubbleDialogDelegateView>(CreatePassKey(),
                                                      anchor_view);
  }

  // BubbleDialogDelegateView overrides:
  View* GetInitiallyFocusedView() override { return view_; }
  gfx::Size CalculatePreferredSize(
      const SizeBounds& /*available_size*/) const override {
    return kContentSize;
  }

  std::u16string GetWindowTitle() const override {
    return u"TITLE TITLE TITLE";
  }

  bool ShouldShowWindowTitle() const override {
    return should_show_window_title_;
  }

  bool ShouldShowCloseButton() const override {
    return should_show_close_button_;
  }

  void show_close_button() {
    should_show_close_button_ = true;
    // It is necessary to keep visibility state synced.
    GetBubbleFrameView()->ResetWindowControls();
  }
  void hide_buttons() {
    should_show_close_button_ = false;
    // Autosize mode will layout() synchronously when SetButtons().
    // The synchronized Layout() requires ResetWindowControls() use
    // SetVisible(ShouldShowCloseButton()) to synchronize the visible state.
    // Otherwise, `DCHECK_EQ(button_area_rect.size(),GetButtonAreaSize());` in
    // BubbleFrameView::Layout() will fail. These two values use GetVisible()
    // and ShouldShowCloseButton() respectively to determine the button area.
    GetBubbleFrameView()->ResetWindowControls();

    DialogDelegate::SetButtons(
        static_cast<int>(ui::mojom::DialogButton::kNone));
  }
  void set_should_show_window_title(bool should_show_window_title) {
    should_show_window_title_ = should_show_window_title;
  }

  using BubbleDialogDelegateView::GetBubbleFrameView;
  using BubbleDialogDelegateView::SetAnchorRect;

 private:
  raw_ptr<View> view_ = new View;
  bool should_show_close_button_ = false;
  bool should_show_window_title_ = true;
};

BEGIN_METADATA(TestBubbleDialogDelegateView)
END_METADATA

namespace {

class TestAlertBubbleDialogDelegateView : public TestBubbleDialogDelegateView {
  METADATA_HEADER(TestAlertBubbleDialogDelegateView,
                  TestBubbleDialogDelegateView)

 public:
  explicit TestAlertBubbleDialogDelegateView(View* anchor_view)
      : TestBubbleDialogDelegateView(anchor_view) {
    SetAccessibleWindowRole(ax::mojom::Role::kAlertDialog);
  }
  ~TestAlertBubbleDialogDelegateView() override = default;
};

BEGIN_METADATA(TestAlertBubbleDialogDelegateView)
END_METADATA

// A Widget that returns something other than null as its ThemeProvider.  This
// allows us to see whether the theme provider returned by some object came from
// this widget.
class WidgetWithNonNullThemeProvider : public Widget {
 public:
  WidgetWithNonNullThemeProvider() = default;

  // Widget:
  const ui::ThemeProvider* GetThemeProvider() const override {
    return reinterpret_cast<ui::ThemeProvider*>(1);
  }
};

class BubbleDialogDelegateViewTest : public ViewsTestBase {
 public:
  BubbleDialogDelegateViewTest() {
    feature_list_.InitAndEnableFeature(features::kBubbleMetricsApi);

    ui::ElementHighlighter::GetElementHighlighter()
        ->MaybeRegisterBackend<ElementHighlighterViews>();
  }

  BubbleDialogDelegateViewTest(const BubbleDialogDelegateViewTest&) = delete;
  BubbleDialogDelegateViewTest& operator=(const BubbleDialogDelegateViewTest&) =
      delete;

  ~BubbleDialogDelegateViewTest() override = default;

  std::unique_ptr<views::Widget> CreateTestWidget(
      views::Widget::InitParams::Ownership ownership,
      views::Widget::InitParams::Type type) override {
    Widget::InitParams params = CreateParamsForTestWidget(ownership, type);
    auto widget = std::make_unique<WidgetWithNonNullThemeProvider>();
    widget->Init(std::move(params));
    widget->Show();
    return widget;
  }

  // Changes the theme of `widget` so that its theme observers are notified. One
  // of the two color modes always differs from the current one, so this works
  // whether or not theme changes that keep the same color provider key are
  // skipped.
  static void ChangeWidgetTheme(Widget* widget) {
    class ThemeChangedObserver : public WidgetObserver {
     public:
      explicit ThemeChangedObserver(Widget* widget) {
        observation_.Observe(widget);
      }

      bool theme_changed() const { return theme_changed_; }

      // WidgetObserver:
      void OnWidgetThemeChanged(Widget* widget) override {
        theme_changed_ = true;
      }

     private:
      bool theme_changed_ = false;
      base::ScopedObservation<Widget, WidgetObserver> observation_{this};
    };

    ThemeChangedObserver observer(widget);
    for (const auto color_mode : {ui::ColorProviderKey::ColorMode::kDark,
                                  ui::ColorProviderKey::ColorMode::kLight}) {
      widget->SetColorModeOverride(color_mode);
      widget->ThemeChanged();
    }
    EXPECT_TRUE(observer.theme_changed());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class BubbleUmaLoggerTest : public ViewsTestBase {
 public:
  BubbleUmaLoggerTest() {
    feature_list_.InitAndEnableFeature(features::kBubbleMetricsApi);
  }

  BubbleUmaLoggerTest(const BubbleUmaLoggerTest&) = delete;
  BubbleUmaLoggerTest& operator=(const BubbleUmaLoggerTest&) = delete;

  ~BubbleUmaLoggerTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

class SwallowsWindowClosingBubbleDelegate
    : public TestBubbleDialogDelegateView {
  METADATA_HEADER(SwallowsWindowClosingBubbleDelegate,
                  TestBubbleDialogDelegateView)

 public:
  explicit SwallowsWindowClosingBubbleDelegate(View* anchor_view)
      : TestBubbleDialogDelegateView(anchor_view) {}

  void WindowClosing() override {}
};

BEGIN_METADATA(SwallowsWindowClosingBubbleDelegate)
END_METADATA

}  // namespace

TEST_F(BubbleDialogDelegateViewTest, AnchorOnlyConstructorDefaults) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  std::unique_ptr<BubbleDialogDelegateView> bubble =
      TestBubbleDialogDelegateView::CreateWithAnchorOnly(
          anchor_widget->GetContentsView());
  EXPECT_EQ(anchor_widget->GetContentsView(), bubble->GetAnchorView());
  EXPECT_EQ(BubbleBorder::TOP_LEFT, bubble->arrow());
  EXPECT_EQ(BubbleBorder::DIALOG_SHADOW, bubble->shadow_config().shadow_type);
  EXPECT_FALSE(bubble->is_autosized());
}

TEST_F(BubbleDialogDelegateViewTest,
       BubbleDialogDelegateAnchorOnlyConstructorDefaults) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegate delegate(anchor_widget->GetContentsView());
  EXPECT_EQ(anchor_widget->GetContentsView(), delegate.GetAnchorView());
  EXPECT_EQ(BubbleBorder::TOP_LEFT, delegate.arrow());
  EXPECT_EQ(BubbleBorder::DIALOG_SHADOW, delegate.shadow_config().shadow_type);
  EXPECT_FALSE(delegate.is_autosized());

  // An unanchored delegate can be default-constructed.
  BubbleDialogDelegate unanchored_delegate;
  EXPECT_EQ(nullptr, unanchored_delegate.GetAnchorView());
  EXPECT_EQ(BubbleBorder::TOP_LEFT, unanchored_delegate.arrow());
}

TEST_F(BubbleDialogDelegateViewTest, SetAutosize) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  // TestBubbleDialogDelegateView is created with autosize enabled.
  EXPECT_TRUE(bubble_delegate->is_autosized());
  bubble_delegate->SetAutosize(false);
  EXPECT_FALSE(bubble_delegate->is_autosized());

  Widget* const bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  EXPECT_FALSE(bubble_delegate->is_autosized());
  // Autosize can't be changed once the widget exists.
  EXPECT_CHECK_DEATH(bubble_delegate->SetAutosize(true));
  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewTest, CreateDelegate) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  bubble_delegate->SetBackgroundColor(SK_ColorGREEN);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  EXPECT_EQ(bubble_delegate, bubble_widget->widget_delegate());
  EXPECT_EQ(bubble_widget, bubble_delegate->GetWidget());
  test::TestWidgetObserver bubble_observer(bubble_widget);
  bubble_widget->Show();

  BubbleBorder* border = bubble_delegate->GetBubbleFrameView()->bubble_border_;
  EXPECT_EQ(bubble_delegate->background_color(), border->color());
  EXPECT_EQ(anchor_widget.get(), bubble_widget->parent());

  EXPECT_FALSE(bubble_observer.widget_closed());
  bubble_widget->CloseNow();
  EXPECT_TRUE(bubble_observer.widget_closed());
}

TEST_F(BubbleDialogDelegateViewTest, BorderStyleInsetsAppliedToBorder) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  const gfx::Insets kInsets = gfx::Insets::VH(3, 7);
  bubble_delegate->set_border_style(
      {.insets = kInsets, .draw_border_stroke = true});
  EXPECT_EQ(kInsets, bubble_delegate->border_style().insets);
  EXPECT_EQ(true, bubble_delegate->border_style().draw_border_stroke);

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  BubbleBorder* border = bubble_delegate->GetBubbleFrameView()->bubble_border();
  EXPECT_EQ(kInsets, border->GetInsets());
  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewTest, DefaultBorderStyleKeepsDefaultInsets) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  EXPECT_FALSE(bubble_delegate->border_style().insets.has_value());
  EXPECT_FALSE(bubble_delegate->border_style().draw_border_stroke.has_value());

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  BubbleBorder* border = bubble_delegate->GetBubbleFrameView()->bubble_border();
  // A border with the same arrow/shadow and no explicit insets.
  BubbleBorder expected_border(border->arrow(), border->shadow());
  expected_border.set_visible_arrow(border->visible_arrow());
  EXPECT_EQ(expected_border.GetInsets(), border->GetInsets());
  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewTest, CreateBubbleWithUniquePtrAndCallback) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());

  bool close_callback_invoked = false;
  auto on_close = base::BindOnce(
      [](bool* invoked, Widget::ClosedReason reason) { *invoked = true; },
      &close_callback_invoked);

  // 1. Verify that CreateBubble properly returns a unique_ptr.
  std::unique_ptr<Widget> bubble_widget =
      BubbleDialogDelegate::CreateBubble(bubble_delegate, std::move(on_close));

  ASSERT_TRUE(bubble_widget);
  EXPECT_FALSE(close_callback_invoked);

  // 2. Verify that destroying the widget invokes the provided callback.
  bubble_widget->CloseNow();
  EXPECT_TRUE(close_callback_invoked);
}

TEST_F(BubbleDialogDelegateViewTest, CloseAnchorWidget) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  // Preventing close on deactivate should not prevent closing with the anchor.
  bubble_delegate->set_close_on_deactivate(false);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  EXPECT_EQ(bubble_delegate, bubble_widget->widget_delegate());
  EXPECT_EQ(bubble_widget, bubble_delegate->GetWidget());
  EXPECT_EQ(anchor_widget.get(), bubble_delegate->anchor_widget());
  test::TestWidgetObserver bubble_observer(bubble_widget);
  EXPECT_FALSE(bubble_observer.widget_closed());

  bubble_widget->Show();
  EXPECT_EQ(anchor_widget.get(), bubble_delegate->anchor_widget());
  EXPECT_FALSE(bubble_observer.widget_closed());

  // TODO(msw): Remove activation hack to prevent bookkeeping errors in:
  //            aura::test::TestActivationClient::OnWindowDestroyed().
  std::unique_ptr<Widget> smoke_and_mirrors_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  EXPECT_FALSE(bubble_observer.widget_closed());

  // Ensure that closing the anchor widget also closes the bubble itself.
  anchor_widget->CloseNow();
  EXPECT_TRUE(bubble_observer.widget_closed());
}

// This test checks that the bubble delegate is capable to handle an early
// destruction of the used anchor view. (Animations and delayed closure of the
// bubble will call upon the anchor view to get its location).
TEST_F(BubbleDialogDelegateViewTest, CloseAnchorViewTest) {
  // Create an anchor widget and add a view to be used as an anchor view.
  std::unique_ptr<Widget> anchor_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  View* anchor_view = anchor_widget->SetContentsView(std::make_unique<View>());
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_view);
  // Prevent flakes by avoiding closing on activation changes.
  bubble_delegate->set_close_on_deactivate(false);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);

  // Check that the anchor view is correct and set up an anchor view rect.
  // Make sure that this rect will get ignored (as long as the anchor view is
  // attached).
  EXPECT_EQ(anchor_view, bubble_delegate->GetAnchorView());
  const gfx::Rect set_anchor_rect = gfx::Rect(10, 10, 100, 100);
  bubble_delegate->SetAnchorRect(set_anchor_rect);
  const gfx::Rect view_rect = bubble_delegate->GetAnchorRect();
  EXPECT_NE(view_rect.ToString(), set_anchor_rect.ToString());

  // Create the bubble.
  bubble_widget->Show();
  EXPECT_EQ(anchor_widget.get(), bubble_delegate->anchor_widget());

  // Remove now the anchor view and make sure that the original found rect
  // is still kept, so that the bubble does not jump when the view gets deleted.
  anchor_view->parent()->RemoveChildViewT(anchor_view);
  EXPECT_EQ(nullptr, bubble_delegate->GetAnchorView());
  EXPECT_EQ(view_rect.ToString(), bubble_delegate->GetAnchorRect().ToString());
}

// Testing that a move of the anchor view will lead to new bubble locations.
TEST_F(BubbleDialogDelegateViewTest, TestAnchorRectMovesWithViewTest) {
  // Create an anchor widget and add a view to be used as anchor view.
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  BubbleDialogDelegateView::CreateBubble(bubble_delegate);

  anchor_widget->GetContentsView()->SetBounds(10, 10, 100, 100);
  const gfx::Rect view_rect = bubble_delegate->GetAnchorRect();

  anchor_widget->GetContentsView()->SetBounds(20, 10, 100, 100);
  const gfx::Rect view_rect_2 = bubble_delegate->GetAnchorRect();
  EXPECT_NE(view_rect.ToString(), view_rect_2.ToString());
}

TEST_F(BubbleDialogDelegateViewTest, ResetAnchorWidget) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());

  // Make sure the bubble widget is parented to a widget other than the anchor
  // widget so that closing the anchor widget does not close the bubble widget.
  std::unique_ptr<Widget> parent_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  bubble_delegate->set_parent_window(parent_widget->GetNativeView());
  // Preventing close on deactivate should not prevent closing with the parent.
  bubble_delegate->set_close_on_deactivate(false);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  EXPECT_EQ(bubble_delegate, bubble_widget->widget_delegate());
  EXPECT_EQ(bubble_widget, bubble_delegate->GetWidget());
  EXPECT_EQ(anchor_widget.get(), bubble_delegate->anchor_widget());
  EXPECT_EQ(parent_widget.get(), bubble_widget->parent());
  test::TestWidgetObserver bubble_observer(bubble_widget);
  EXPECT_FALSE(bubble_observer.widget_closed());

  // Showing and hiding the bubble widget should have no effect on its anchor.
  bubble_widget->Show();
  EXPECT_EQ(anchor_widget.get(), bubble_delegate->anchor_widget());
  bubble_widget->Hide();
  EXPECT_EQ(anchor_widget.get(), bubble_delegate->anchor_widget());

  // Ensure that closing the anchor widget clears the bubble's reference to that
  // anchor widget, but the bubble itself does not close.
  anchor_widget->CloseNow();
  EXPECT_NE(anchor_widget.get(), bubble_delegate->anchor_widget());
  EXPECT_FALSE(bubble_observer.widget_closed());

  // TODO(msw): Remove activation hack to prevent bookkeeping errors in:
  //            aura::test::TestActivationClient::OnWindowDestroyed().
  std::unique_ptr<Widget> smoke_and_mirrors_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  EXPECT_FALSE(bubble_observer.widget_closed());

  // Ensure that closing the parent widget also closes the bubble itself.
  parent_widget->CloseNow();
  EXPECT_TRUE(bubble_observer.widget_closed());
}

TEST_F(BubbleDialogDelegateViewTest, MultipleBubbleAnchorHighlightTestInOrder) {
  std::unique_ptr<Widget> anchor_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  LabelButton* button =
      anchor_widget->SetContentsView(std::make_unique<LabelButton>(
          Button::PressedCallback(), std::u16string()));
  TestInkDrop* ink_drop = new TestInkDrop();
  test::InkDropHostTestApi(InkDrop::Get(button))
      .SetInkDrop(base::WrapUnique(ink_drop));
  TestBubbleDialogDelegateView* bubble_delegate_first =
      new TestBubbleDialogDelegateView(button);
  bubble_delegate_first->set_parent_window(anchor_widget->GetNativeView());
  bubble_delegate_first->set_close_on_deactivate(false);

  Widget* bubble_widget_first =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate_first);
  bubble_widget_first->Show();
  bubble_delegate_first->OnBubbleWidgetVisibilityChanged(true);
  ASSERT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

  TestBubbleDialogDelegateView* bubble_delegate_second =
      new TestBubbleDialogDelegateView(button);
  bubble_delegate_second->set_parent_window(anchor_widget->GetNativeView());
  Widget* bubble_widget_second =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate_second);
  bubble_widget_second->Show();
  bubble_delegate_second->OnBubbleWidgetVisibilityChanged(true);
  ASSERT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

  bubble_delegate_second->OnBubbleWidgetVisibilityChanged(false);
  bubble_widget_second->CloseNow();

  EXPECT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());
  bubble_widget_first->Close();
  bubble_delegate_first->OnBubbleWidgetVisibilityChanged(false);
  EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop->GetTargetInkDropState());
}

TEST_F(BubbleDialogDelegateViewTest,
       MultipleBubbleAnchorHighlightTestOutOfOrder) {
  std::unique_ptr<Widget> anchor_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  LabelButton* button =
      anchor_widget->SetContentsView(std::make_unique<LabelButton>(
          Button::PressedCallback(), std::u16string()));
  TestInkDrop* ink_drop = new TestInkDrop();
  test::InkDropHostTestApi(InkDrop::Get(button))
      .SetInkDrop(base::WrapUnique(ink_drop));
  TestBubbleDialogDelegateView* bubble_delegate_first =
      new TestBubbleDialogDelegateView(button);
  bubble_delegate_first->set_parent_window(anchor_widget->GetNativeView());
  bubble_delegate_first->set_close_on_deactivate(false);

  Widget* bubble_widget_first =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate_first);
  bubble_widget_first->Show();
  bubble_delegate_first->OnBubbleWidgetVisibilityChanged(true);
  ASSERT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

  TestBubbleDialogDelegateView* bubble_delegate_second =
      new TestBubbleDialogDelegateView(button);
  bubble_delegate_second->set_parent_window(anchor_widget->GetNativeView());
  Widget* bubble_widget_second =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate_second);
  bubble_widget_second->Show();
  bubble_delegate_second->OnBubbleWidgetVisibilityChanged(true);
  ASSERT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

  bubble_widget_first->CloseNow();

  EXPECT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());
  bubble_widget_second->Close();
  bubble_delegate_second->OnBubbleWidgetVisibilityChanged(false);
  EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop->GetTargetInkDropState());
}

TEST_F(BubbleDialogDelegateViewTest, NoParentWidget) {
  test_views_delegate()->set_use_desktop_native_widgets(true);
#if BUILDFLAG(IS_CHROMEOS)
  test_views_delegate()->set_context(GetContext());
#endif
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(nullptr);
  bubble_delegate->set_has_parent(false);
  WidgetAutoclosePtr bubble_widget(
      BubbleDialogDelegateView::CreateBubble(bubble_delegate));
  EXPECT_EQ(bubble_delegate, bubble_widget->widget_delegate());
  EXPECT_EQ(bubble_widget.get(), bubble_delegate->GetWidget());
  EXPECT_EQ(nullptr, bubble_widget->parent());
}

TEST_F(BubbleDialogDelegateViewTest, InitiallyFocusedView) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();
  EXPECT_EQ(bubble_delegate->GetInitiallyFocusedView(),
            bubble_widget->GetFocusManager()->GetFocusedView());
  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewTest, NonClientHitTest) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  BubbleFrameView* frame = bubble_delegate->GetBubbleFrameView();

  struct {
    const int point;
    const int hit;
  } kTestCases[] = {
      {0, HTTRANSPARENT},
      {60, HTCLIENT},
      {1000, HTNOWHERE},
  };

  for (const auto& test_case : kTestCases) {
    gfx::Point point(test_case.point, test_case.point);
    EXPECT_EQ(test_case.hit, frame->NonClientHitTest(point))
        << " at point " << test_case.point;
  }
}

TEST_F(BubbleDialogDelegateViewTest, VisibleWhenAnchorWidgetBoundsChanged) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  test::TestWidgetObserver bubble_observer(bubble_widget);
  EXPECT_FALSE(bubble_observer.widget_closed());

  bubble_widget->Show();
  EXPECT_TRUE(bubble_widget->IsVisible());
  anchor_widget->SetBounds(gfx::Rect(10, 10, 100, 100));
  EXPECT_TRUE(bubble_widget->IsVisible());
}

TEST_F(BubbleDialogDelegateViewTest, GetPrimaryWindowWidget) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  EXPECT_EQ(anchor_widget.get(), anchor_widget->GetPrimaryWindowWidget());
  EXPECT_EQ(anchor_widget.get(), bubble_widget->GetPrimaryWindowWidget());
}

// Test that setting WidgetDelegate::SetCanActivate() to false makes the
// widget created via BubbleDialogDelegateView::CreateBubble() not activatable.
TEST_F(BubbleDialogDelegateViewTest, NotActivatable) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  bubble_delegate->SetCanActivate(false);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();
  EXPECT_FALSE(bubble_widget->CanActivate());
}

TEST_F(BubbleDialogDelegateViewTest, CloseMethods) {
  {
    std::unique_ptr<Widget> anchor_widget =
        CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                         Widget::InitParams::TYPE_WINDOW);
    BubbleDialogDelegateView* bubble_delegate =
        new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
    bubble_delegate->set_close_on_deactivate(true);
    Widget* bubble_widget =
        BubbleDialogDelegateView::CreateBubble(bubble_delegate);
    bubble_widget->Show();
    anchor_widget->Activate();
    EXPECT_TRUE(bubble_widget->IsClosed());
  }

  {
    std::unique_ptr<Widget> anchor_widget =
        CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                         Widget::InitParams::TYPE_WINDOW);
    BubbleDialogDelegateView* bubble_delegate =
        new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
    Widget* bubble_widget =
        BubbleDialogDelegateView::CreateBubble(bubble_delegate);
    bubble_widget->Show();

    ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                              ui::EF_NONE);
    bubble_widget->OnKeyEvent(&escape_event);
    EXPECT_TRUE(bubble_widget->IsClosed());
  }

  {
    std::unique_ptr<Widget> anchor_widget =
        CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                         Widget::InitParams::TYPE_WINDOW);
    TestBubbleDialogDelegateView* bubble_delegate =
        new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
    Widget* bubble_widget =
        BubbleDialogDelegateView::CreateBubble(bubble_delegate);
    bubble_widget->Show();
    BubbleFrameView* frame_view = bubble_delegate->GetBubbleFrameView();
    frame_view->ResetViewShownTimeStampForTesting();
    Button* close_button = frame_view->close_;
    ASSERT_TRUE(close_button);
    test::ButtonTestApi(close_button)
        .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                    gfx::Point(), ui::EventTimeForNow(),
                                    ui::EF_NONE, ui::EF_NONE));
    EXPECT_TRUE(bubble_widget->IsClosed());
  }
}

TEST_F(BubbleDialogDelegateViewTest, PinBlocksCloseOnDeactivate) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  bubble_delegate->set_close_on_deactivate(true);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);

  // Pin the bubble so it does not go away on loss of focus.
  auto pin = bubble_delegate->PreventCloseOnDeactivate();
  bubble_widget->Show();
  anchor_widget->Activate();
  EXPECT_FALSE(bubble_widget->IsClosed());

  // Unpin the window. The next time the bubble loses activation, it should
  // close as expected.
  pin.reset();
  bubble_widget->Activate();
  EXPECT_FALSE(bubble_widget->IsClosed());
  anchor_widget->Activate();
  EXPECT_TRUE(bubble_widget->IsClosed());
}

TEST_F(BubbleDialogDelegateViewTest, CloseOnDeactivatePinCanOutliveBubble) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  bubble_delegate->set_close_on_deactivate(true);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);

  // Pin the bubble so it does not go away on loss of focus.
  auto pin = bubble_delegate->PreventCloseOnDeactivate();
  bubble_widget->Show();
  anchor_widget->Activate();
  EXPECT_FALSE(bubble_widget->IsClosed());
  bubble_widget->CloseNow();
  pin.reset();
}

TEST_F(BubbleDialogDelegateViewTest, MultipleCloseOnDeactivatePins) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  bubble_delegate->set_close_on_deactivate(true);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);

  // Pin the bubble so it does not go away on loss of focus.
  auto pin = bubble_delegate->PreventCloseOnDeactivate();
  auto pin2 = bubble_delegate->PreventCloseOnDeactivate();
  bubble_widget->Show();
  anchor_widget->Activate();

  // Unpinning one pin does not reset the state; both must be unpinned.
  pin.reset();
  bubble_widget->Activate();
  EXPECT_FALSE(bubble_widget->IsClosed());
  anchor_widget->Activate();
  EXPECT_FALSE(bubble_widget->IsClosed());

  // Fully unpin the window. The next time the bubble loses activation,
  // it should close as expected.
  pin2.reset();
  bubble_widget->Activate();
  EXPECT_FALSE(bubble_widget->IsClosed());
  anchor_widget->Activate();
  EXPECT_TRUE(bubble_widget->IsClosed());
}

TEST_F(BubbleDialogDelegateViewTest, CustomTitle) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  constexpr int kTitleHeight = 20;
  View* title_view = bubble_delegate->SetTitleView(
      std::make_unique<StaticSizedView>(gfx::Size(10, kTitleHeight)));
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  BubbleFrameView* bubble_frame = static_cast<BubbleFrameView*>(
      bubble_widget->non_client_view()->frame_view());
  EXPECT_EQ(title_view, bubble_frame->title());

  View* title_container = title_view->parent();
  EXPECT_EQ(bubble_frame, title_container->parent());
  // Title takes up the whole bubble width when there's no icon or close button.
  EXPECT_EQ(bubble_delegate->width(), title_view->size().width());
  EXPECT_EQ(kTitleHeight, title_view->size().height());

  bubble_delegate->show_close_button();

  views::test::RunScheduledLayout(bubble_frame);

  Button* close_button = bubble_frame->close_button();
  // Title moves over for the close button.
  EXPECT_GT(close_button->x(), title_container->bounds().right());

  LayoutProvider* provider = LayoutProvider::Get();
  const gfx::Insets content_margins = provider->GetDialogInsetsForContentType(
      views::DialogContentType::kText, views::DialogContentType::kText);
  const gfx::Insets title_margins =
      provider->GetInsetsMetric(INSETS_DIALOG_TITLE);
  EXPECT_EQ(content_margins, bubble_delegate->margins());
  // Note there is no title_margins() accessor (it should not be customizable).

  // To perform checks on the precise size, first hide the dialog buttons so the
  // calculations are simpler (e.g. platform font discrepancies can be ignored).
  bubble_delegate->hide_buttons();

  // hide_buttons() will trigger an asynchronous autosize task.
  views::test::RunScheduledLayout(bubble_widget);

  // Use GetContentsBounds() to exclude the bubble border, which can change per
  // platform.
  gfx::Rect frame_size = bubble_frame->GetContentsBounds();
  EXPECT_EQ(content_margins.height() + kContentSize.height() +
                title_margins.height() + kTitleHeight,
            frame_size.height());
  EXPECT_EQ(content_margins.width() + kContentSize.width(), frame_size.width());

  // Set the title preferred size to 0. The bubble frame makes fewer assumptions
  // about custom title views, so there should still be margins for it while the
  // WidgetDelegate says it should be shown, even if its preferred size is zero.
  title_view->SetPreferredSize(gfx::Size());

  // SetPreferredSize() will trigger an asynchronous autosize task.
  views::test::RunScheduledLayout(bubble_widget);

  frame_size = bubble_frame->GetContentsBounds();
  EXPECT_EQ(
      content_margins.height() + kContentSize.height() + title_margins.height(),
      frame_size.height());
  EXPECT_EQ(content_margins.width() + kContentSize.width(), frame_size.width());

  // Now hide the title properly. The margins should also disappear.
  bubble_delegate->set_should_show_window_title(false);
  bubble_widget->UpdateWindowTitle();

  // UpdateWindowTitle() will trigger an asynchronous autosize task.
  views::test::RunScheduledLayout(bubble_widget);
  frame_size = bubble_frame->GetContentsBounds();
  EXPECT_EQ(content_margins.height() + kContentSize.height(),
            frame_size.height());
  EXPECT_EQ(content_margins.width() + kContentSize.width(), frame_size.width());
}

// Ensure the BubbleFrameView correctly resizes when the title is provided by a
// StyledLabel.
TEST_F(BubbleDialogDelegateViewTest, StyledLabelTitle) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  StyledLabel* title_view =
      bubble_delegate->SetTitleView(std::make_unique<StyledLabel>());
  title_view->SetText(u"123");

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  const gfx::Size size_before_new_title =
      bubble_widget->GetWindowBoundsInScreen().size();
  title_view->SetText(u"12");

  // SetText() will trigger an asynchronous autosize task.
  views::test::RunScheduledLayout(bubble_widget);
  // A shorter title should change nothing, since both will be within the
  // minimum dialog width.
  EXPECT_EQ(size_before_new_title,
            bubble_widget->GetWindowBoundsInScreen().size());

  title_view->SetText(base::UTF8ToUTF16(std::string(200, '0')));

  // SetText() will trigger an asynchronous autosize task.
  views::test::RunScheduledLayout(bubble_widget);
  // A (much) longer title should increase the height, but not the width.
  EXPECT_EQ(size_before_new_title.width(),
            bubble_widget->GetWindowBoundsInScreen().width());
  EXPECT_LT(size_before_new_title.height(),
            bubble_widget->GetWindowBoundsInScreen().height());
}

// Ensure associated buttons are highlighted or unhighlighted when the bubble
// widget is shown or hidden respectively.
TEST_F(BubbleDialogDelegateViewTest, AttachedWidgetShowsInkDropWhenVisible) {
    std::unique_ptr<Widget> anchor_widget =
        CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                         Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    LabelButton* button =
        anchor_widget->SetContentsView(std::make_unique<LabelButton>(
            Button::PressedCallback(), std::u16string()));
    TestInkDrop* ink_drop = new TestInkDrop();
    test::InkDropHostTestApi(InkDrop::Get(button))
        .SetInkDrop(base::WrapUnique(ink_drop));
    TestBubbleDialogDelegateView* bubble_delegate =
        new TestBubbleDialogDelegateView(nullptr);
    bubble_delegate->set_parent_window(anchor_widget->GetNativeView());

    Widget* bubble_widget =
        BubbleDialogDelegateView::CreateBubble(bubble_delegate);
      button->SetProperty(kElementIdentifierKey,
                          ui::ElementTracker::kTemporaryIdentifier);
      bubble_delegate->SetHighlightedElement(
          ui::ElementTracker::kTemporaryIdentifier);
    bubble_widget->Show();
    // Explicitly calling OnWidgetVisibilityChanging to test functionality for
    // OS_WIN. Outside of the test environment this happens automatically by way
    // of HWNDMessageHandler.
    bubble_delegate->OnBubbleWidgetVisibilityChanged(true);
    EXPECT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

    bubble_widget->Close();
    bubble_delegate->OnBubbleWidgetVisibilityChanged(false);
    EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop->GetTargetInkDropState());
}

// Ensures that when anchor is a button it doesn't win out over explicit
// highlight.
TEST_F(BubbleDialogDelegateViewTest, HighlightPriority) {
    std::unique_ptr<Widget> anchor_widget =
        CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                         Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    View* main_view = anchor_widget->SetContentsView(std::make_unique<View>());
    LabelButton* button = main_view->AddChildView(std::make_unique<LabelButton>(
        Button::PressedCallback(), std::u16string()));
    LabelButton* anchor_button =
        main_view->AddChildView(std::make_unique<LabelButton>(
            Button::PressedCallback(), std::u16string()));

    TestInkDrop* ink_drop = new TestInkDrop();
    test::InkDropHostTestApi(InkDrop::Get(button))
        .SetInkDrop(base::WrapUnique(ink_drop));
    TestBubbleDialogDelegateView* bubble_delegate =
        new TestBubbleDialogDelegateView(nullptr);
    bubble_delegate->set_parent_window(anchor_widget->GetNativeView());
    bubble_delegate->SetAnchorView(anchor_button);

    Widget* bubble_widget =
        BubbleDialogDelegateView::CreateBubble(bubble_delegate);
      button->SetProperty(kElementIdentifierKey,
                          ui::ElementTracker::kTemporaryIdentifier);
      bubble_delegate->SetHighlightedElement(
          ui::ElementTracker::kTemporaryIdentifier);

    bubble_widget->Show();
    // Explicitly calling OnWidgetVisibilityChanging to test functionality for
    // OS_WIN. Outside of the test environment this happens automatically by way
    // of HWNDMessageHandler.
    bubble_delegate->OnBubbleWidgetVisibilityChanged(true);
    EXPECT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

    bubble_widget->Close();
    bubble_delegate->OnBubbleWidgetVisibilityChanged(false);
    EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop->GetTargetInkDropState());
}

// Ensures that when associated button is set by element and is not visible
// initially, it gets highlighted when finally shown, and that gets updated as
// it gets shown/hidden.
TEST_F(BubbleDialogDelegateViewTest, DelayedHighlightByElement) {
  std::unique_ptr<Widget> anchor_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  LabelButton* button =
      anchor_widget->SetContentsView(std::make_unique<LabelButton>(
          Button::PressedCallback(), std::u16string()));
  button->SetProperty(kElementIdentifierKey,
                      ui::ElementTracker::kTemporaryIdentifier);
  button->SetVisible(false);

  TestInkDrop* ink_drop = new TestInkDrop();
  test::InkDropHostTestApi(InkDrop::Get(button))
      .SetInkDrop(base::WrapUnique(ink_drop));
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(nullptr);
  bubble_delegate->set_parent_window(anchor_widget->GetNativeView());

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_delegate->SetHighlightedElement(
      ui::ElementTracker::kTemporaryIdentifier);
  bubble_widget->Show();
  // Explicitly calling OnWidgetVisibilityChanging to test functionality for
  // OS_WIN. Outside of the test environment this happens automatically by way
  // of HWNDMessageHandler.
  bubble_delegate->OnBubbleWidgetVisibilityChanged(true);
  EXPECT_EQ(InkDropState::HIDDEN, ink_drop->GetTargetInkDropState());

  button->SetVisible(true);
  EXPECT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

  button->SetVisible(false);
  EXPECT_EQ(InkDropState::HIDDEN, ink_drop->GetTargetInkDropState());

  button->SetVisible(true);
  EXPECT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());
}

// Ensures that an element highlighted with an explicit context is looked up in
// that context rather than the one based on the anchor widget.
TEST_F(BubbleDialogDelegateViewTest, HighlightByElementInExplicitContext) {
  std::unique_ptr<Widget> anchor_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  LabelButton* anchor_widget_button =
      anchor_widget->SetContentsView(std::make_unique<LabelButton>(
          Button::PressedCallback(), std::u16string()));
  anchor_widget_button->SetProperty(kElementIdentifierKey,
                                    ui::ElementTracker::kTemporaryIdentifier);
  TestInkDrop* anchor_widget_ink_drop = new TestInkDrop();
  test::InkDropHostTestApi(InkDrop::Get(anchor_widget_button))
      .SetInkDrop(base::WrapUnique(anchor_widget_ink_drop));

  std::unique_ptr<Widget> other_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  LabelButton* other_widget_button =
      other_widget->SetContentsView(std::make_unique<LabelButton>(
          Button::PressedCallback(), std::u16string()));
  other_widget_button->SetProperty(kElementIdentifierKey,
                                   ui::ElementTracker::kTemporaryIdentifier);
  TestInkDrop* other_widget_ink_drop = new TestInkDrop();
  test::InkDropHostTestApi(InkDrop::Get(other_widget_button))
      .SetInkDrop(base::WrapUnique(other_widget_ink_drop));

  const ui::ElementContext other_context =
      ElementTrackerViews::GetContextForWidget(other_widget.get());
  ASSERT_NE(ElementTrackerViews::GetContextForWidget(anchor_widget.get()),
            other_context);

  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(nullptr);
  bubble_delegate->set_parent_window(anchor_widget->GetNativeView());

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_delegate->SetHighlightedElement(
      ui::ElementTracker::kTemporaryIdentifier, other_context);
  bubble_widget->Show();
  // Explicitly calling OnWidgetVisibilityChanging to test functionality for
  // OS_WIN. Outside of the test environment this happens automatically by way
  // of HWNDMessageHandler.
  bubble_delegate->OnBubbleWidgetVisibilityChanged(true);
  EXPECT_EQ(InkDropState::ACTIVATED,
            other_widget_ink_drop->GetTargetInkDropState());
  EXPECT_EQ(InkDropState::HIDDEN,
            anchor_widget_ink_drop->GetTargetInkDropState());

  bubble_widget->Close();
  bubble_delegate->OnBubbleWidgetVisibilityChanged(false);
  EXPECT_EQ(InkDropState::DEACTIVATED,
            other_widget_ink_drop->GetTargetInkDropState());
  EXPECT_EQ(InkDropState::HIDDEN,
            anchor_widget_ink_drop->GetTargetInkDropState());
}

// Test that moving an anchor between two buttons in the same widget properly
// updates the highlight.
TEST_F(BubbleDialogDelegateViewTest, AnchorChangeChangesHighlight) {
  std::unique_ptr<Widget> anchor_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  BoxLayoutView* box =
      anchor_widget->SetContentsView(std::make_unique<BoxLayoutView>());

  LabelButton* button1 = box->AddChildView(std::make_unique<LabelButton>(
      Button::PressedCallback(), std::u16string()));
  button1->SetVisible(true);
  LabelButton* button2 = box->AddChildView(std::make_unique<LabelButton>(
      Button::PressedCallback(), std::u16string()));
  button2->SetVisible(true);
  Label* label = box->AddChildView(std::make_unique<Label>());
  label->SetVisible(true);

  TestInkDrop* ink_drop1 = new TestInkDrop();
  test::InkDropHostTestApi(InkDrop::Get(button1))
      .SetInkDrop(base::WrapUnique(ink_drop1));

  TestInkDrop* ink_drop2 = new TestInkDrop();
  test::InkDropHostTestApi(InkDrop::Get(button2))
      .SetInkDrop(base::WrapUnique(ink_drop2));

  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(nullptr);
  bubble_delegate->set_parent_window(anchor_widget->GetNativeView());
  bubble_delegate->SetAnchorView(button1);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();
  // Explicitly calling OnWidgetVisibilityChanging to test functionality for
  // OS_WIN. Outside of the test environment this happens automatically by way
  // of HWNDMessageHandler.
  bubble_delegate->OnBubbleWidgetVisibilityChanged(true);

  // `button1`'s highlight should be activated.
  EXPECT_EQ(InkDropState::ACTIVATED, ink_drop1->GetTargetInkDropState());
  EXPECT_EQ(InkDropState::HIDDEN, ink_drop2->GetTargetInkDropState());

  // `button2`'s highlight should be activated.
  bubble_delegate->SetAnchorView(button2);
  EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop1->GetTargetInkDropState());
  EXPECT_EQ(InkDropState::ACTIVATED, ink_drop2->GetTargetInkDropState());

  // Switching to `label` should leave both highlights deactivated.
  bubble_delegate->SetAnchorView(label);
  EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop1->GetTargetInkDropState());
  EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop2->GetTargetInkDropState());
}

// Ensure associated buttons are highlighted or unhighlighted when the bubble
// widget is shown or hidden respectively when highlighted button is set after
// widget is shown.
TEST_F(BubbleDialogDelegateViewTest, VisibleWidgetShowsInkDropOnAttaching) {
    std::unique_ptr<Widget> anchor_widget =
        CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                         Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    LabelButton* button =
        anchor_widget->SetContentsView(std::make_unique<LabelButton>(
            Button::PressedCallback(), std::u16string()));
    TestInkDrop* ink_drop = new TestInkDrop();
    test::InkDropHostTestApi(InkDrop::Get(button))
        .SetInkDrop(base::WrapUnique(ink_drop));
    TestBubbleDialogDelegateView* bubble_delegate =
        new TestBubbleDialogDelegateView(nullptr);
    bubble_delegate->set_parent_window(anchor_widget->GetNativeView());

    Widget* bubble_widget =
        BubbleDialogDelegateView::CreateBubble(bubble_delegate);
    bubble_widget->Show();
    // Explicitly calling OnWidgetVisibilityChanged to test functionality for
    // OS_WIN. Outside of the test environment this happens automatically by way
    // of HWNDMessageHandler.
    bubble_delegate->OnBubbleWidgetVisibilityChanged(true);
    EXPECT_EQ(InkDropState::HIDDEN, ink_drop->GetTargetInkDropState());
      button->SetProperty(kElementIdentifierKey,
                          ui::ElementTracker::kTemporaryIdentifier);
      bubble_delegate->SetHighlightedElement(
          ui::ElementTracker::kTemporaryIdentifier);

    EXPECT_EQ(InkDropState::ACTIVATED, ink_drop->GetTargetInkDropState());

    bubble_widget->Close();
    bubble_delegate->OnBubbleWidgetVisibilityChanged(false);
    EXPECT_EQ(InkDropState::DEACTIVATED, ink_drop->GetTargetInkDropState());
}

TEST_F(BubbleDialogDelegateViewTest, VisibleAnchorChanges) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(nullptr);
  bubble_delegate->set_parent_window(anchor_widget->GetNativeView());

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();
  EXPECT_TRUE(anchor_widget->ShouldPaintAsActive());

  bubble_widget->Hide();
}

TEST_F(BubbleDialogDelegateViewTest, GetThemeProvider_FromAnchorWidget) {
  std::unique_ptr<Widget> anchor_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                       Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(nullptr);
  bubble_delegate->set_parent_window(anchor_widget->GetNativeView());

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();
  EXPECT_NE(bubble_widget->GetThemeProvider(),
            anchor_widget->GetThemeProvider());

  bubble_delegate->SetAnchorView(anchor_widget->GetRootView());
  EXPECT_EQ(bubble_widget->GetThemeProvider(),
            anchor_widget->GetThemeProvider());
}

const int kScreenWidth = 1024;
const int kScreenHeight = 768;

struct ArrowTestParameters {
  views::BubbleBorder::Arrow arrow;
  bool adjust_if_offscreen;
  gfx::Rect anchor_rect_in_window;
  views::BubbleBorder::Arrow expected_arrow;

  gfx::Size ExpectedSpace(gfx::Rect anchor_rect_in_screen) const {
    gfx::Rect screen_rect = gfx::Rect(0, 0, kScreenWidth, kScreenHeight);

    return BubbleDialogDelegate::GetAvailableSpaceToPlaceBubble(
        expected_arrow, anchor_rect_in_screen, screen_rect);
  }
};

class BubbleDialogDelegateViewArrowTest
    : public BubbleDialogDelegateViewTest,
      public testing::WithParamInterface<ArrowTestParameters> {
 public:
  BubbleDialogDelegateViewArrowTest() { SetUpTestScreen(); }

  BubbleDialogDelegateViewArrowTest(const BubbleDialogDelegateViewArrowTest&) =
      delete;
  BubbleDialogDelegateViewArrowTest& operator=(
      const BubbleDialogDelegateViewArrowTest&) = delete;

  ~BubbleDialogDelegateViewArrowTest() override {
    display::Screen::SetScreenInstance(nullptr);
  }

 private:
  void SetUpTestScreen() {
    DCHECK(!display::test::TestScreen::Get());
    test_screen_ = std::make_unique<display::test::TestScreen>();
    display::Screen::SetScreenInstance(test_screen_.get());
    const display::Display test_display = test_screen_->GetPrimaryDisplay();
    display::Display display(test_display);
    display.set_id(0x2);
    display.set_bounds(gfx::Rect(0, 0, kScreenWidth, kScreenHeight));
    display.set_work_area(gfx::Rect(0, 0, kScreenWidth, kScreenHeight));
    test_screen_->display_list().RemoveDisplay(test_display.id());
    test_screen_->display_list().AddDisplay(
        display, display::DisplayList::Type::PRIMARY);
  }

  std::unique_ptr<display::test::TestScreen> test_screen_;
};

TEST_P(BubbleDialogDelegateViewArrowTest, AvailableScreenSpaceTest) {
#if BUILDFLAG(IS_OZONE)
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    GTEST_SKIP() << "Global screen coordinates unavailable";
  }
#endif
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  EXPECT_EQ(bubble_delegate->adjust_if_offscreen(),
            PlatformStyle::kAdjustBubbleIfOffscreen);

  const ArrowTestParameters kParam = GetParam();

  bubble_delegate->SetArrow(kParam.arrow);
  bubble_delegate->set_adjust_if_offscreen(kParam.adjust_if_offscreen);
  anchor_widget->GetContentsView()->SetBounds(
      kParam.anchor_rect_in_window.x(),
      kParam.anchor_rect_in_window.y(),
      kParam.anchor_rect_in_window.width(),
      kParam.anchor_rect_in_window.height());
  gfx::Rect anchor_rect_in_screen =
      bubble_delegate->GetAnchorView()->GetBoundsInScreen();
  gfx::Size available_space =
      BubbleDialogDelegate::GetMaxAvailableScreenSpaceToPlaceBubble(
          views::BubbleAnchor(bubble_delegate->GetAnchorView()),
          bubble_delegate->arrow(), bubble_delegate->adjust_if_offscreen(),
          BubbleFrameView::PreferredArrowAdjustment::kMirror);
  EXPECT_EQ(available_space, kParam.ExpectedSpace(anchor_rect_in_screen));

  // Repeat via TrackedElement.
  ui::TrackedElement* as_tracked_element =
      ElementTrackerViews::GetInstance()->GetElementForView(
          bubble_delegate->GetAnchorView(),
          /*assign_temporary_id=*/true);
  available_space =
      BubbleDialogDelegate::GetMaxAvailableScreenSpaceToPlaceBubble(
          views::BubbleAnchor(as_tracked_element), bubble_delegate->arrow(),
          bubble_delegate->adjust_if_offscreen(),
          BubbleFrameView::PreferredArrowAdjustment::kMirror);
  EXPECT_EQ(available_space, kParam.ExpectedSpace(anchor_rect_in_screen));
}

const int kAnchorFarRightX = 840;
const int kAnchorFarLeftX = 75;
const int kAnchorFarTopY = 57;
const int kAnchorFarBottomY = 730;
const int kAnchorLength = 28;

// When the anchor rect is positioned at different places Rect(x, y,
// kAnchorLength, kAnchorLength) with (x,y) set to far corners of the screen,
// available space to position the bubble should vary acc. to
// |adjust_if_offscreen_|.
const ArrowTestParameters kAnchorAtFarScreenCornersParams[] = {
    // Arrow at Top Right, no arrow adjustment needed
    {views::BubbleBorder::Arrow::TOP_RIGHT, true,
     gfx::Rect(kAnchorFarRightX, kAnchorFarTopY, kAnchorLength, kAnchorLength),
     views::BubbleBorder::Arrow::TOP_RIGHT},
    // Max size available when arrow is changed to Bottom Right
    {views::BubbleBorder::Arrow::TOP_RIGHT, true,
     gfx::Rect(kAnchorFarRightX,
               kAnchorFarBottomY,
               kAnchorLength,
               kAnchorLength),
     views::BubbleBorder::Arrow::BOTTOM_RIGHT},
    // Max size available when arrow is changed to Bottom Left
    {views::BubbleBorder::Arrow::TOP_RIGHT, true,
     gfx::Rect(kAnchorFarLeftX,
               kAnchorFarBottomY,
               kAnchorLength,
               kAnchorLength),
     views::BubbleBorder::Arrow::BOTTOM_LEFT},
    // Max size available when arrow is changed to Top Left
    {views::BubbleBorder::Arrow::TOP_RIGHT, true,
     gfx::Rect(kAnchorFarLeftX, kAnchorFarTopY, kAnchorLength, kAnchorLength),
     views::BubbleBorder::Arrow::TOP_LEFT},
    // Offscreen adjustment is off, available size is per Bottom Left
    // arrow
    {views::BubbleBorder::Arrow::BOTTOM_LEFT, false,
     gfx::Rect(kAnchorFarRightX, kAnchorFarTopY, kAnchorLength, kAnchorLength),
     views::BubbleBorder::Arrow::BOTTOM_LEFT},
    // Offscreen adjustment is off, available size is per Top Left arrow
    {views::BubbleBorder::Arrow::TOP_LEFT, false,
     gfx::Rect(kAnchorFarRightX,
               kAnchorFarBottomY,
               kAnchorLength,
               kAnchorLength),
     views::BubbleBorder::Arrow::TOP_LEFT},
    // Offscreen adjustment is off, available size is per Top Right arrow
    {views::BubbleBorder::Arrow::TOP_RIGHT, false,
     gfx::Rect(kAnchorFarLeftX,
               kAnchorFarBottomY,
               kAnchorLength,
               kAnchorLength),
     views::BubbleBorder::Arrow::TOP_RIGHT},
    // Offscreen adjustment is off, available size is per Bottom Right
    // arrow
    {views::BubbleBorder::Arrow::BOTTOM_RIGHT, false,
     gfx::Rect(kAnchorFarLeftX, kAnchorFarTopY, kAnchorLength, kAnchorLength),
     views::BubbleBorder::Arrow::BOTTOM_RIGHT}};

INSTANTIATE_TEST_SUITE_P(AnchorAtFarScreenCorners,
                         BubbleDialogDelegateViewArrowTest,
                         testing::ValuesIn(kAnchorAtFarScreenCornersParams));

// Tests whether the BubbleDialogDelegateView will create a layer backed
// ClientView.
TEST_F(BubbleDialogDelegateViewTest, ClientViewIsPaintedToLayer) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto bubble_delegate = std::make_unique<BubbleDialogDelegateView>(
      BubbleDialogDelegateView::CreatePassKey(), nullptr,
      BubbleBorder::TOP_LEFT);
  bubble_delegate->set_parent_window(anchor_widget->GetNativeView());

  WidgetAutoclosePtr bubble_widget(
      BubbleDialogDelegateView::CreateBubble(std::move(bubble_delegate)));

  auto* client_view_layer = bubble_widget->client_view()->layer();
  EXPECT_TRUE(client_view_layer);
  EXPECT_TRUE(client_view_layer->AsTextured());
}

TEST_F(BubbleDialogDelegateViewTest, AlertAccessibleEvent) {
  views::test::AXEventCounter counter(views::AXUpdateNotifier::Get());
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto bubble_delegate = std::make_unique<TestBubbleDialogDelegateView>(
      anchor_widget->GetContentsView());

  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(std::move(bubble_delegate));
  bubble_widget->Show();
  // Bubbles with kDialog accessible role don't produce this event
  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));

  auto alert_bubble_delegate =
      std::make_unique<TestAlertBubbleDialogDelegateView>(
          anchor_widget->GetContentsView());
  Widget* alert_bubble_widget =
      BubbleDialogDelegateView::CreateBubble(std::move(alert_bubble_delegate));
  alert_bubble_widget->Show();
  EXPECT_EQ(1, counter.GetCount(ax::mojom::Event::kAlert));
}

// Tests that GetAnchorRect() properly updates from a TrackedElement's
// GetScreenBounds() when the element is set as the anchor.
TEST_F(BubbleDialogDelegateViewTest, TrackedElementAnchorUpdates) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementId);

  // Create an anchor widget with a tracked view.
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  View* anchor_view = anchor_widget->GetContentsView();
  anchor_view->SetProperty(kElementIdentifierKey, kTestElementId);

  // Set initial bounds for the anchor view.
  const gfx::Rect initial_bounds(100, 150, 50, 60);
  anchor_view->SetBoundsRect(initial_bounds);
  anchor_widget->Show();

  // Get the TrackedElement for the view.
  ui::TrackedElement* tracked_element =
      ElementTrackerViews::GetInstance()->GetElementForView(anchor_view);
  ASSERT_TRUE(tracked_element);

  // Create a bubble anchored to the tracked element.
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(views::BubbleAnchor(tracked_element));
  bubble_delegate->set_close_on_deactivate(false);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  // Verify the anchor rect matches the tracked element's screen bounds.
  const gfx::Rect initial_screen_bounds = tracked_element->GetScreenBounds();
  EXPECT_EQ(initial_screen_bounds, bubble_delegate->GetAnchorRect());

  // Update the anchor view's bounds.
  const gfx::Rect updated_bounds(200, 250, 70, 80);
  anchor_view->SetBoundsRect(updated_bounds);

  // Verify GetAnchorRect() returns the updated bounds.
  const gfx::Rect updated_screen_bounds = tracked_element->GetScreenBounds();
  EXPECT_EQ(updated_screen_bounds, bubble_delegate->GetAnchorRect());
}

// Tests that when a bubble is anchored to a non-Views TrackedElement (e.g. a
// WebUI element) that is subsequently hidden and destroyed while the bubble is
// still open, BubbleDialogDelegate safely drops its reference without dangling
// pointers or UAFs, and GetAnchorRect() falls back to the last known anchor
// bounds.
TEST_F(BubbleDialogDelegateViewTest,
       NonViewsTrackedElementAnchorDestroyedWhileOpen) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementId);

  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  anchor_widget->Show();
  const ui::ElementContext kTestElementContext =
      ElementTrackerViews::GetContextForWidget(anchor_widget.get());

  const gfx::Rect initial_bounds(100, 150, 50, 60);
  auto tracked_element = std::make_unique<ui::test::TestElement>(
      kTestElementId, kTestElementContext);
  tracked_element->SetScreenBounds(initial_bounds);
  tracked_element->SetNativeView(anchor_widget->GetNativeView());
  tracked_element->Show();

  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(
          views::BubbleAnchor(tracked_element.get()));
  bubble_delegate->set_close_on_deactivate(false);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  EXPECT_EQ(tracked_element.get(), bubble_delegate->GetAnchor().GetIfElement());
  EXPECT_EQ(initial_bounds, bubble_delegate->GetAnchorRect());

  // Update the non-Views tracked element bounds and verify GetAnchorRect()
  // updates.
  const gfx::Rect updated_bounds(200, 250, 70, 80);
  tracked_element->SetScreenBounds(updated_bounds);
  EXPECT_EQ(updated_bounds, bubble_delegate->GetAnchorRect());

  // Hide and destroy the TrackedElement while the bubble remains open.
  tracked_element->Hide();
  tracked_element.reset();

  // The anchor should now be null (SafeElementReference automatically cleared),
  // and GetAnchorRect() should safely return the cached screen bounds.
  EXPECT_TRUE(bubble_delegate->GetAnchor().IsNull());
  EXPECT_EQ(updated_bounds, bubble_delegate->GetAnchorRect());

  // Resizing and closing the bubble should not crash or trigger dangling
  // pointer checks.
  bubble_delegate->SizeToContents();
  bubble_widget->CloseNow();
}

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNonViewsAnchorElementId);

// Fixture for testing bubbles anchored to a non-Views `ui::TrackedElement` when
// anchor screen bounds change.
class BubbleDialogDelegateViewNonViewsAnchorBoundsTest
    : public BubbleDialogDelegateViewTest {
 public:
  BubbleDialogDelegateViewNonViewsAnchorBoundsTest() = default;
  BubbleDialogDelegateViewNonViewsAnchorBoundsTest(
      const BubbleDialogDelegateViewNonViewsAnchorBoundsTest&) = delete;
  BubbleDialogDelegateViewNonViewsAnchorBoundsTest& operator=(
      const BubbleDialogDelegateViewNonViewsAnchorBoundsTest&) = delete;
  ~BubbleDialogDelegateViewNonViewsAnchorBoundsTest() override = default;

  // BubbleDialogDelegateViewTest:
  void SetUp() override {
    BubbleDialogDelegateViewTest::SetUp();
    anchor_widget_ = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                      Widget::InitParams::TYPE_WINDOW);
    anchor_ = std::make_unique<ui::test::TestElement>(
        kNonViewsAnchorElementId,
        ElementTrackerViews::GetContextForWidget(anchor_widget_.get()));
    anchor_->SetScreenBounds(kInitialAnchorBounds);
    anchor_->SetNativeView(anchor_widget_->GetNativeView());
    anchor_->Show();

    bubble_delegate_ =
        new TestBubbleDialogDelegateView(views::BubbleAnchor(anchor_.get()));
    bubble_delegate_->set_close_on_deactivate(/*close=*/false);
    bubble_widget_ = BubbleDialogDelegateView::CreateBubble(bubble_delegate_);
    bubble_widget_->Show();
    initial_bubble_bounds_ = bubble_widget_->GetWindowBoundsInScreen();
  }

  void TearDown() override {
    if (bubble_widget_) {
      Widget* const widget = bubble_widget_.ExtractAsDangling();
      bubble_delegate_ = nullptr;
      widget->CloseNow();
    }
    anchor_.reset();
    anchor_widget_.reset();
    BubbleDialogDelegateViewTest::TearDown();
  }

 protected:
  static constexpr gfx::Rect kInitialAnchorBounds{/*x=*/100, /*y=*/150,
                                                  /*width=*/50, /*height=*/60};
  static constexpr gfx::Vector2d kMoveOffset{/*x=*/40, /*y=*/30};

  // Updates `element` to `bounds` and emits `kAnchorBoundsChangedEvent`.
  void NotifyAnchorBoundsChanged(ui::test::TestElement* element,
                                 const gfx::Rect& bounds) {
    element->SetScreenBounds(bounds);
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
        element, ViewSubregionAnchor::kAnchorBoundsChangedEvent);
  }

  // Hides and destroys `anchor_` while keeping the bubble open.
  void DestroyAnchor() {
    anchor_->Hide();
    anchor_.reset();
  }

  // Returns the non-Views tracked anchor element.
  ui::test::TestElement* anchor() { return anchor_.get(); }

  // Returns the open test bubble delegate.
  TestBubbleDialogDelegateView* bubble_delegate() { return bubble_delegate_; }

  // Returns the open test bubble widget.
  Widget* bubble_widget() { return bubble_widget_; }

  // Returns the bubble widget's screen bounds immediately after `Show()`.
  const gfx::Rect& initial_bubble_bounds() const {
    return initial_bubble_bounds_;
  }

 private:
  // Host widget providing the native view and `ElementContext` for `anchor_`.
  std::unique_ptr<Widget> anchor_widget_;
  // Non-Views tracked element used as the bubble's anchor.
  std::unique_ptr<ui::test::TestElement> anchor_;
  // Delegate owned by `bubble_widget_`.
  raw_ptr<TestBubbleDialogDelegateView> bubble_delegate_ = nullptr;
  // Open bubble widget anchored to `anchor_`.
  raw_ptr<Widget> bubble_widget_ = nullptr;
  // Screen bounds of `bubble_widget_` before any anchor movement.
  gfx::Rect initial_bubble_bounds_;
};

}  // namespace

// Tests that `kAnchorBoundsChangedEvent` on a non-Views `TrackedElement`
// repositions an open bubble to the updated screen bounds.
TEST_F(BubbleDialogDelegateViewNonViewsAnchorBoundsTest,
       AnchorBoundsChangedMovesBubble) {
  // Move the anchor element and notify `ElementTracker`; the bubble widget
  // should reposition by the exact same delta.
  const gfx::Rect moved_bounds = kInitialAnchorBounds + kMoveOffset;
  NotifyAnchorBoundsChanged(anchor(), moved_bounds);

  EXPECT_EQ(moved_bounds, bubble_delegate()->GetAnchorRect());
  EXPECT_EQ(initial_bubble_bounds() + kMoveOffset,
            bubble_widget()->GetWindowBoundsInScreen());
}

// Tests that `kAnchorBoundsChangedEvent` from an unrelated `TrackedElement` in
// the same `ElementContext` is ignored.
TEST_F(BubbleDialogDelegateViewNonViewsAnchorBoundsTest,
       IgnoresAnchorBoundsChangedFromOtherElement) {
  // Events on a different element in the same context should be ignored.
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOtherElementId);
  ui::test::TestElement other_element(kOtherElementId, anchor()->context());
  other_element.SetScreenBounds(
      gfx::Rect(/*x=*/300, /*y=*/300, /*width=*/50, /*height=*/60));
  other_element.Show();

  NotifyAnchorBoundsChanged(
      &other_element,
      gfx::Rect(/*x=*/340, /*y=*/330, /*width=*/50, /*height=*/60));

  EXPECT_EQ(kInitialAnchorBounds, bubble_delegate()->GetAnchorRect());
  EXPECT_EQ(initial_bubble_bounds(),
            bubble_widget()->GetWindowBoundsInScreen());
}

// Tests that `kAnchorBoundsChangedEvent` updates the cached fallback bounds
// even when the element is immediately hidden and destroyed.
TEST_F(BubbleDialogDelegateViewNonViewsAnchorBoundsTest,
       CachesUpdatedBoundsBeforeAnchorDestroyed) {
  // Move, fire `kAnchorBoundsChangedEvent`, and immediately hide/destroy
  // without an intervening `GetAnchorRect()` call; cached bounds must reflect
  // the latest event.
  const gfx::Rect moved_bounds = kInitialAnchorBounds + kMoveOffset;
  NotifyAnchorBoundsChanged(anchor(), moved_bounds);
  DestroyAnchor();

  EXPECT_TRUE(bubble_delegate()->GetAnchor().IsNull());
  EXPECT_EQ(moved_bounds, bubble_delegate()->GetAnchorRect());
  EXPECT_EQ(initial_bubble_bounds() + kMoveOffset,
            bubble_widget()->GetWindowBoundsInScreen());
}

// Anchoring Tests -------------------------------------------------------------

class AnchorTestBubbleDialogDelegateView : public BubbleDialogDelegateView {
 public:
  explicit AnchorTestBubbleDialogDelegateView(BubbleAnchor anchor)
      : BubbleDialogDelegateView(anchor, BubbleBorder::TOP_LEFT) {}
  explicit AnchorTestBubbleDialogDelegateView(View* anchor_view)
      : AnchorTestBubbleDialogDelegateView(BubbleAnchor(anchor_view)) {}

  AnchorTestBubbleDialogDelegateView(
      const AnchorTestBubbleDialogDelegateView&) = delete;
  AnchorTestBubbleDialogDelegateView& operator=(
      const AnchorTestBubbleDialogDelegateView&) = delete;

  ~AnchorTestBubbleDialogDelegateView() override = default;

  // DialogDelegate:
  // Avoid engaging the AX focus system on bubble activation. The AX focus
  // system is not fully initialized for these tests and can cause crashes.
  View* GetInitiallyFocusedView() override { return nullptr; }

  using BubbleDialogDelegateView::SetAnchor;
  using BubbleDialogDelegateView::SetAnchorView;
};

// Provides functionality for testing bubble anchoring logic.
// Deriving from widget test provides some nice out-of-the-box functionality for
// creating and managing widgets.
class BubbleDialogDelegateViewAnchorTest : public test::WidgetTest {
 public:
  BubbleDialogDelegateViewAnchorTest() = default;

  BubbleDialogDelegateViewAnchorTest(
      const BubbleDialogDelegateViewAnchorTest&) = delete;
  BubbleDialogDelegateViewAnchorTest& operator=(
      const BubbleDialogDelegateViewAnchorTest&) = delete;

  ~BubbleDialogDelegateViewAnchorTest() override = default;

  // Anchors a bubble widget to another widget.
  void Anchor(Widget* bubble_widget, Widget* anchor_to) {
    Widget::ReparentNativeView(bubble_widget->GetNativeView(),
                               anchor_to->GetNativeView());
    static_cast<AnchorTestBubbleDialogDelegateView*>(
        bubble_widget->widget_delegate())
        ->SetAnchorView(GetAnchorView(anchor_to));
  }

  // Creates a test bubble dialog widget. If |anchor_to| is not specified, uses
  // dummy_widget().
  Widget* CreateBubble(Widget* anchor_to = nullptr) {
    if (!anchor_to) {
      anchor_to = dummy_widget();
    }
    View* const anchor_view = anchor_to ? GetAnchorView(anchor_to) : nullptr;
    return CreateBubbleForAnchor(BubbleAnchor(anchor_view));
  }

  Widget* CreateBubbleForAnchor(BubbleAnchor anchor) {
    auto* bubble_delegate = new AnchorTestBubbleDialogDelegateView(anchor);
    bubble_delegate->set_close_on_deactivate(false);
    return BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  }

  WidgetAutoclosePtr CreateTopLevelWidget() {
    return WidgetAutoclosePtr(CreateTopLevelPlatformWidget());
  }

  // test::WidgetTest:
  void SetUp() override {
    WidgetTest::SetUp();
    dummy_widget_.reset(CreateTopLevelPlatformWidget());
    dummy_widget_->Show();
  }

  void TearDown() override {
    dummy_widget_.reset();
    WidgetTest::TearDown();
  }

 protected:
  // Provides a widget that can be used to anchor bubbles or take focus away
  // from the widgets actually being used in each test.
  Widget* dummy_widget() const { return dummy_widget_.get(); }

  View* GetAnchorView(Widget* widget) {
    View* const contents_view = widget->GetContentsView();
    DCHECK(contents_view);
    return contents_view;
  }

 private:
  WidgetAutoclosePtr dummy_widget_;
};

TEST_F(BubbleDialogDelegateViewAnchorTest,
       AnchoredToWidgetShouldPaintAsActive) {
  auto widget = CreateTopLevelWidget();
  widget->ShowInactive();
  EXPECT_FALSE(widget->ShouldPaintAsActive());

  auto* bubble = CreateBubble();
  bubble->Show();
  EXPECT_FALSE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  Anchor(bubble, widget.get());
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       AnchoredToWidgetBecomesActiveWhenBubbleIsShown) {
  auto widget = CreateTopLevelWidget();
  widget->ShowInactive();
  EXPECT_FALSE(widget->ShouldPaintAsActive());

  auto* bubble = CreateBubble(widget.get());
  bubble->Show();
  EXPECT_TRUE(bubble->ShouldPaintAsActive());
  EXPECT_TRUE(widget->ShouldPaintAsActive());
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       ActiveStatePersistsAcrossAnchorWidgetAndBubbleActivation) {
  auto widget = CreateTopLevelWidget();
  widget->ShowInactive();
  auto* bubble = CreateBubble(widget.get());
  bubble->ShowInactive();
  EXPECT_FALSE(widget->ShouldPaintAsActive());
  EXPECT_FALSE(bubble->ShouldPaintAsActive());

  // Toggle activation back and forth between widgets.

  bubble->Activate();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  widget->Activate();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  bubble->Activate();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  dummy_widget()->Show();
  EXPECT_FALSE(widget->ShouldPaintAsActive());
  EXPECT_FALSE(bubble->ShouldPaintAsActive());
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       AnchoringAlreadyActiveBubbleChangesAnchorWidgetState) {
  auto widget = CreateTopLevelWidget();
  auto* bubble = CreateBubble();
  widget->Show();
  bubble->ShowInactive();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_FALSE(bubble->ShouldPaintAsActive());

  Anchor(bubble, widget.get());
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  bubble->Close();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       ActivationPassesToRemainingWidgetOnBubbleClose) {
  auto widget = CreateTopLevelWidget();
  auto* bubble = CreateBubble();
  widget->ShowInactive();
  bubble->Show();
  EXPECT_FALSE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  Anchor(bubble, widget.get());
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  widget->Activate();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  bubble->Close();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       ActivationPassesToOtherWidgetOnReanchor) {
  auto widget = CreateTopLevelWidget();
  auto* bubble = CreateBubble();
  widget->Show();
  bubble->ShowInactive();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_FALSE(bubble->ShouldPaintAsActive());

  Anchor(bubble, widget.get());
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  bubble->Activate();
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());

  Anchor(bubble, dummy_widget());
  EXPECT_FALSE(widget->ShouldPaintAsActive());
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       ActivationPassesAcrossChainOfAnchoredBubbles) {
  auto widget = CreateTopLevelWidget();
  auto other_widget = CreateTopLevelWidget();
  auto* bubble = CreateBubble();
  auto* bubble2 = CreateBubble();
  widget->ShowInactive();
  // Initially, both bubbles are parented to dummy_widget().
  bubble->ShowInactive();
  bubble2->Show();
  EXPECT_FALSE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());
  EXPECT_TRUE(bubble2->ShouldPaintAsActive());

  // Change the bubble's parent to |widget|.
  Anchor(bubble, widget.get());
  EXPECT_FALSE(widget->ShouldPaintAsActive());
  EXPECT_FALSE(bubble->ShouldPaintAsActive());
  EXPECT_TRUE(bubble2->ShouldPaintAsActive());

  Anchor(bubble2, bubble);
  EXPECT_TRUE(widget->ShouldPaintAsActive());
  EXPECT_TRUE(bubble->ShouldPaintAsActive());
  EXPECT_TRUE(bubble2->ShouldPaintAsActive());

  other_widget->Show();
  EXPECT_FALSE(widget->ShouldPaintAsActive());
  EXPECT_FALSE(bubble->ShouldPaintAsActive());
  EXPECT_FALSE(bubble2->ShouldPaintAsActive());
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       DestroyingAnchoredToWidgetDoesNotCrash) {
  auto widget = CreateTopLevelWidget();
  auto* bubble = CreateBubble(widget.get());
  widget->Show();
  bubble->Show();
  widget.reset();
}

TEST_F(BubbleDialogDelegateViewAnchorTest,
       DestroyingMiddleWidgetOfAnchorChainDoesNotCrash) {
  auto widget = CreateTopLevelWidget();
  auto* bubble = CreateBubble();
  auto* bubble2 = CreateBubble();
  widget->Show();
  bubble->ShowInactive();
  bubble2->Show();
  Anchor(bubble, widget.get());
  Anchor(bubble2, bubble);
  bubble->Close();
}

TEST_F(BubbleDialogDelegateViewAnchorTest, IsSameAnchor) {
  auto widget = CreateTopLevelWidget();
  auto other_widget = CreateTopLevelWidget();
  auto* bubble = CreateBubble(dummy_widget());
  auto* anchor_view = GetAnchorView(dummy_widget());
  auto* other_view = GetAnchorView(other_widget.get());
  auto* delegate = static_cast<AnchorTestBubbleDialogDelegateView*>(
      bubble->widget_delegate());

  EXPECT_FALSE(delegate->IsSameAnchor(BubbleAnchor()));
  EXPECT_TRUE(delegate->IsSameAnchor(BubbleAnchor(anchor_view)));

  ui::TrackedElement* as_tracked_element =
      ElementTrackerViews::GetInstance()->GetElementForView(
          anchor_view,
          /*assign_temporary_id=*/true);
  EXPECT_TRUE(delegate->IsSameAnchor(BubbleAnchor(as_tracked_element)));

  EXPECT_FALSE(delegate->IsSameAnchor(BubbleAnchor(other_view)));
  ui::TrackedElement* other_tracked_element =
      ElementTrackerViews::GetInstance()->GetElementForView(
          other_view,
          /*assign_temporary_id=*/true);
  EXPECT_FALSE(delegate->IsSameAnchor(BubbleAnchor(other_tracked_element)));
}

TEST_F(BubbleDialogDelegateViewAnchorTest, GetAnchoredDialog) {
  auto other_widget = CreateTopLevelWidget();
  auto* anchor_view = GetAnchorView(dummy_widget());
  auto* other_view = GetAnchorView(other_widget.get());
  ui::TrackedElement* as_tracked_element =
      ElementTrackerViews::GetInstance()->GetElementForView(
          anchor_view,
          /*assign_temporary_id=*/true);
  ui::TrackedElement* other_tracked_element =
      ElementTrackerViews::GetInstance()->GetElementForView(
          other_view,
          /*assign_temporary_id=*/true);

  EXPECT_EQ(nullptr, BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor()));
  EXPECT_EQ(nullptr,
            BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)));
  EXPECT_EQ(nullptr, BubbleDialogDelegate::GetAnchoredDialog(
                         BubbleAnchor(as_tracked_element)));

  // 1. Anchored to a View (queried via View* and TrackedElementViews*).
  auto* view_bubble = CreateBubble(dummy_widget());
  auto* view_delegate =
      view_bubble->widget_delegate()->AsBubbleDialogDelegate();
  EXPECT_EQ(view_delegate,
            BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)));
  EXPECT_EQ(view_delegate, BubbleDialogDelegate::GetAnchoredDialog(
                               BubbleAnchor(as_tracked_element)));
  EXPECT_EQ(nullptr,
            BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(other_view)));
  EXPECT_EQ(nullptr, BubbleDialogDelegate::GetAnchoredDialog(
                         BubbleAnchor(other_tracked_element)));

  view_bubble->CloseNow();
  EXPECT_EQ(nullptr,
            BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)));
  EXPECT_EQ(nullptr, BubbleDialogDelegate::GetAnchoredDialog(
                         BubbleAnchor(as_tracked_element)));

  // 2. Anchored to a non-Views TrackedElement (e.g. WebUI element).
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementId);
  const ui::ElementContext context =
      ElementTrackerViews::GetContextForWidget(dummy_widget());
  auto non_views_element =
      std::make_unique<ui::test::TestElement>(kTestElementId, context);
  non_views_element->SetScreenBounds(gfx::Rect(10, 10, 50, 50));
  non_views_element->SetNativeView(dummy_widget()->GetNativeView());
  non_views_element->Show();

  const BubbleAnchor element_anchor(non_views_element.get());
  EXPECT_EQ(nullptr, BubbleDialogDelegate::GetAnchoredDialog(element_anchor));

  auto* element_bubble1 = CreateBubbleForAnchor(element_anchor);
  auto* element_delegate1 =
      element_bubble1->widget_delegate()->AsBubbleDialogDelegate();
  EXPECT_EQ(element_delegate1,
            BubbleDialogDelegate::GetAnchoredDialog(element_anchor));

  // A second bubble anchored to the same element takes precedence.
  auto* element_bubble2 = CreateBubbleForAnchor(element_anchor);
  auto* element_delegate2 =
      element_bubble2->widget_delegate()->AsBubbleDialogDelegate();
  EXPECT_EQ(element_delegate2,
            BubbleDialogDelegate::GetAnchoredDialog(element_anchor));

  // Closing the second bubble restores the first bubble as the anchored dialog.
  element_bubble2->CloseNow();
  EXPECT_EQ(element_delegate1,
            BubbleDialogDelegate::GetAnchoredDialog(element_anchor));

  // Closing the first bubble clears the anchored dialog completely.
  element_bubble1->CloseNow();
  EXPECT_EQ(nullptr, BubbleDialogDelegate::GetAnchoredDialog(element_anchor));
}

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFocusTestAnchorElementId);

// Records which bubbles are in the focus order of a ui::test::TestElement
// anchor, like the WebUI backend does for TrackedElementWebUI anchors.
class TestAnchoredDialogBackend : public ui::AnchoredDialogRegistry::Backend {
 public:
  TestAnchoredDialogBackend() = default;
  ~TestAnchoredDialogBackend() override = default;

  DECLARE_SAFE_CAST_TARGET()

  // ui::AnchoredDialogRegistry::Backend:
  std::unique_ptr<ui::AnchoredDialogRegistry::Registration> Register(
      ui::TrackedElement& anchor,
      ui::AnchoredDialogRegistry::FocusTarget& target) override {
    if (!anchor.IsA<ui::test::TestElement>()) {
      return nullptr;
    }
    return std::make_unique<TestRegistration>(*this, target);
  }

  bool IsRegistered(BubbleDialogDelegate* bubble) const {
    ui::AnchoredDialogRegistry::FocusTarget* const target = bubble;
    return std::ranges::any_of(registered_, [target](const auto& registered) {
      return registered.get() == target;
    });
  }

  size_t registered_count() const { return registered_.size(); }

 private:
  class TestRegistration : public ui::AnchoredDialogRegistry::Registration {
   public:
    TestRegistration(TestAnchoredDialogBackend& backend,
                     ui::AnchoredDialogRegistry::FocusTarget& target)
        : backend_(backend), target_(target) {
      backend_->registered_.push_back(&target);
    }
    ~TestRegistration() override {
      std::erase(backend_->registered_, &*target_);
    }

   private:
    const raw_ref<TestAnchoredDialogBackend> backend_;
    const raw_ref<ui::AnchoredDialogRegistry::FocusTarget> target_;
  };

  std::vector<raw_ptr<ui::AnchoredDialogRegistry::FocusTarget>> registered_;
};

DEFINE_SAFE_CAST_TARGET(TestAnchoredDialogBackend)

}  // namespace

// Tests bubbles anchored to non-Views TrackedElements taking part in their
// anchor's focus order through ui::AnchoredDialogRegistry.
class BubbleDialogDelegateViewAnchoredFocusTest
    : public BubbleDialogDelegateViewAnchorTest {
 public:
  void SetUp() override {
    BubbleDialogDelegateViewAnchorTest::SetUp();
    auto* const registry = ui::AnchoredDialogRegistry::GetInstance();
    registry->MaybeRegisterBackend<TestAnchoredDialogBackend>();
    backend_ = registry->GetBackend<TestAnchoredDialogBackend>();
    ASSERT_TRUE(backend_);
    ASSERT_EQ(0u, backend_->registered_count());

    anchor_ = std::make_unique<ui::test::TestElement>(
        kFocusTestAnchorElementId,
        ElementTrackerViews::GetContextForWidget(dummy_widget()));
    anchor_->SetScreenBounds(gfx::Rect(10, 10, 50, 50));
    anchor_->SetNativeView(dummy_widget()->GetNativeView());
    anchor_->Show();
  }

  void TearDown() override {
    anchor_.reset();
    backend_ = nullptr;
    BubbleDialogDelegateViewAnchorTest::TearDown();
  }

 protected:
  TestAnchoredDialogBackend* backend() { return backend_; }
  ui::test::TestElement* anchor() { return anchor_.get(); }

 private:
  raw_ptr<TestAnchoredDialogBackend> backend_ = nullptr;
  std::unique_ptr<ui::test::TestElement> anchor_;
};

TEST_F(BubbleDialogDelegateViewAnchoredFocusTest, RegisteredWhileVisible) {
  auto* const delegate =
      new AnchorTestBubbleDialogDelegateView(BubbleAnchor(anchor()));
  delegate->set_close_on_deactivate(false);
  Widget* const bubble_widget =
      BubbleDialogDelegateView::CreateBubble(delegate);

  // A bubble isn't in its anchor's focus order until it is shown.
  EXPECT_FALSE(backend()->IsRegistered(delegate));

  bubble_widget->ShowInactive();
  EXPECT_TRUE(backend()->IsRegistered(delegate));

  bubble_widget->Hide();
  EXPECT_FALSE(backend()->IsRegistered(delegate));

  bubble_widget->ShowInactive();
  EXPECT_TRUE(backend()->IsRegistered(delegate));

  bubble_widget->CloseNow();
  EXPECT_EQ(0u, backend()->registered_count());
}

TEST_F(BubbleDialogDelegateViewAnchoredFocusTest,
       NotRegisteredIfNotFocusTraversable) {
  auto* const delegate =
      new AnchorTestBubbleDialogDelegateView(BubbleAnchor(anchor()));
  delegate->set_close_on_deactivate(false);
  delegate->set_focus_traversable_from_anchor_view(false);
  Widget* const bubble_widget =
      BubbleDialogDelegateView::CreateBubble(delegate);

  bubble_widget->ShowInactive();
  EXPECT_FALSE(backend()->IsRegistered(delegate));

  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewAnchoredFocusTest,
       ChangingFocusTraversableWhileVisible) {
  auto* const delegate =
      new AnchorTestBubbleDialogDelegateView(BubbleAnchor(anchor()));
  delegate->set_close_on_deactivate(false);
  delegate->set_focus_traversable_from_anchor_view(false);
  Widget* const bubble_widget =
      BubbleDialogDelegateView::CreateBubble(delegate);
  bubble_widget->ShowInactive();
  ASSERT_FALSE(backend()->IsRegistered(delegate));

  delegate->set_focus_traversable_from_anchor_view(true);
  EXPECT_TRUE(backend()->IsRegistered(delegate));

  delegate->set_focus_traversable_from_anchor_view(false);
  EXPECT_FALSE(backend()->IsRegistered(delegate));

  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewAnchoredFocusTest, ViewAnchorNotRegistered) {
  // Bubbles anchored to Views use kAnchoredDialogKey instead.
  Widget* const bubble_widget = CreateBubble(dummy_widget());
  bubble_widget->ShowInactive();
  EXPECT_EQ(0u, backend()->registered_count());

  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewAnchoredFocusTest, ChangingAnchor) {
  auto* const delegate =
      new AnchorTestBubbleDialogDelegateView(BubbleAnchor(anchor()));
  delegate->set_close_on_deactivate(false);
  Widget* const bubble_widget =
      BubbleDialogDelegateView::CreateBubble(delegate);
  bubble_widget->ShowInactive();
  ASSERT_TRUE(backend()->IsRegistered(delegate));

  delegate->SetAnchorView(GetAnchorView(dummy_widget()));
  EXPECT_FALSE(backend()->IsRegistered(delegate));
  EXPECT_EQ(delegate, BubbleDialogDelegate::GetAnchoredDialog(
                          BubbleAnchor(GetAnchorView(dummy_widget()))));

  delegate->SetAnchor(BubbleAnchor(anchor()));
  EXPECT_TRUE(backend()->IsRegistered(delegate));

  bubble_widget->CloseNow();
  EXPECT_EQ(0u, backend()->registered_count());
}

TEST_F(BubbleDialogDelegateViewAnchoredFocusTest, FocusFromAnchor) {
  // A bubble whose only focusable views are two contents views.
  auto* const delegate =
      new AnchorTestBubbleDialogDelegateView(BubbleAnchor(anchor()));
  delegate->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  delegate->set_close_on_deactivate(false);
  View* const first = delegate->AddChildView(std::make_unique<View>());
  first->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  View* const last = delegate->AddChildView(std::make_unique<View>());
  last->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  Widget* const bubble_widget =
      BubbleDialogDelegateView::CreateBubble(delegate);
  bubble_widget->ShowInactive();
  ASSERT_FALSE(bubble_widget->IsActive());

  // Forward traversal enters at the first focusable view.
  EXPECT_TRUE(delegate->FocusFromAnchor(/*reverse=*/false));
  test::WaitForWidgetActive(bubble_widget, true);
  EXPECT_TRUE(first->HasFocus());

  // Move activation elsewhere.
  auto other_widget = CreateTopLevelWidget();
  other_widget->Show();
  test::WaitForWidgetActive(bubble_widget, false);

  // Reverse traversal enters at the last focusable view.
  EXPECT_TRUE(delegate->FocusFromAnchor(/*reverse=*/true));
  test::WaitForWidgetActive(bubble_widget, true);
  EXPECT_TRUE(last->HasFocus());

  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewAnchoredFocusTest,
       FocusFromAnchorWithoutFocusableViews) {
  auto* const delegate =
      new AnchorTestBubbleDialogDelegateView(BubbleAnchor(anchor()));
  delegate->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  delegate->set_close_on_deactivate(false);
  Widget* const bubble_widget =
      BubbleDialogDelegateView::CreateBubble(delegate);
  bubble_widget->ShowInactive();

  EXPECT_FALSE(delegate->FocusFromAnchor(/*reverse=*/false));
  EXPECT_FALSE(bubble_widget->IsActive());

  // A hidden bubble can't be focused either.
  bubble_widget->Hide();
  EXPECT_FALSE(delegate->FocusFromAnchor(/*reverse=*/false));

  bubble_widget->CloseNow();
}

// Tests that if the anchor view has kWidgetForAnchoringKey property,
// uses that widget for anchoring.
TEST_F(BubbleDialogDelegateViewAnchorTest, WidgetForAnchoring) {
  auto widget = CreateTopLevelWidget();
  auto widget_for_anchoring = CreateTopLevelWidget();

  GetAnchorView(widget.get())
      ->SetProperty(kWidgetForAnchoringKey, widget_for_anchoring.get());
  auto* bubble = CreateBubble(widget.get());
  EXPECT_EQ(bubble->parent(), widget_for_anchoring.get());
}

TEST_F(BubbleDialogDelegateViewTest, BubbleMetrics) {
  base::HistogramTester histogram;

  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);

  histogram.ExpectTotalCount("Bubble.All.CloseReason", 0);
  histogram.ExpectTotalCount("Bubble.All.CreateToPresentationTime", 0);
  histogram.ExpectTotalCount("Bubble.All.CreateToVisibleTime", 0);
  histogram.ExpectTotalCount("Bubble.All.TimeVisible", 0);

  bubble_widget->Show();

  // Wait until the next frame after CreateToPresentationTime and
  // CreateToVisibleTime is fired.
  base::RunLoop run_loop;
  bubble_delegate->GetWidget()
      ->GetCompositor()
      ->RequestSuccessfulPresentationTimeForNextFrame(base::BindOnce(
          [](base::RunLoop* run_loop,
             const viz::FrameTimingDetails& frame_timing_details) {
            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();

  bubble_widget->CloseNow();

  histogram.ExpectTotalCount("Bubble.All.CloseReason", 1);
  histogram.ExpectTotalCount("Bubble.All.CreateToPresentationTime", 1);
  histogram.ExpectTotalCount("Bubble.All.CreateToVisibleTime", 1);
  histogram.ExpectTotalCount("Bubble.All.TimeVisible", 1);
}

TEST_F(BubbleDialogDelegateViewTest, CloseHandlesAnchorAndMetricsOnceOnClose) {
  base::HistogramTester histogram;
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  View* anchor_view = anchor_widget->GetContentsView();
  auto bubble_delegate_unique =
      std::make_unique<TestBubbleDialogDelegateView>(anchor_view);
  TestBubbleDialogDelegateView* bubble_delegate = bubble_delegate_unique.get();
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(std::move(bubble_delegate_unique));
  bubble_widget->Show();

  EXPECT_EQ(BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)),
            bubble_delegate);

  test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->Close();

  EXPECT_EQ(BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)),
            nullptr);
  histogram.ExpectTotalCount("Bubble.All.CloseReason", 1);
  histogram.ExpectTotalCount("Bubble.All.TimeVisible", 1);

  destroyed_waiter.Wait();

  histogram.ExpectTotalCount("Bubble.All.CloseReason", 1);
  histogram.ExpectTotalCount("Bubble.All.TimeVisible", 1);
}

TEST_F(BubbleDialogDelegateViewTest, CloseNowHandlesAnchorAndMetricsOnce) {
  base::HistogramTester histogram;
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  View* anchor_view = anchor_widget->GetContentsView();
  auto bubble_delegate_unique =
      std::make_unique<TestBubbleDialogDelegateView>(anchor_view);
  TestBubbleDialogDelegateView* bubble_delegate = bubble_delegate_unique.get();
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(std::move(bubble_delegate_unique));
  bubble_widget->Show();

  EXPECT_EQ(BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)),
            bubble_delegate);

  bubble_widget->CloseNow();

  EXPECT_EQ(BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)),
            nullptr);
  histogram.ExpectTotalCount("Bubble.All.CloseReason", 1);
  histogram.ExpectTotalCount("Bubble.All.TimeVisible", 1);
}

TEST_F(BubbleDialogDelegateViewTest,
       CloseNowBackstopRunsWhenSubclassSwallowsWindowClosing) {
  base::HistogramTester histogram;
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  View* anchor_view = anchor_widget->GetContentsView();
  auto bubble_delegate_unique =
      std::make_unique<SwallowsWindowClosingBubbleDelegate>(anchor_view);
  SwallowsWindowClosingBubbleDelegate* bubble_delegate =
      bubble_delegate_unique.get();
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(std::move(bubble_delegate_unique));
  bubble_widget->Show();

  EXPECT_EQ(BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)),
            bubble_delegate);

  bubble_widget->CloseNow();

  EXPECT_EQ(BubbleDialogDelegate::GetAnchoredDialog(BubbleAnchor(anchor_view)),
            nullptr);
  histogram.ExpectTotalCount("Bubble.All.CloseReason", 1);
  histogram.ExpectTotalCount("Bubble.All.TimeVisible", 1);
}

class TestBubbleUmaLogger : public BubbleDialogDelegate::BubbleUmaLogger {};

TEST_F(BubbleUmaLoggerTest, LogMetricFromView) {
  base::HistogramTester histogram;
  auto label = std::make_unique<Label>();
  TestBubbleUmaLogger logger;
  const std::array<const char*, 1> allow_names({"Label"});
  logger.set_allowed_class_names_for_testing(allow_names);
  logger.set_bubble_view(label.get());
  histogram.ExpectTotalCount("Bubble.All.Metric1", 0);
  histogram.ExpectTotalCount("Bubble.Label.Metric1", 0);
  logger.LogMetric(base::UmaHistogramTimes, "Metric1", base::Seconds(1));
  histogram.ExpectTotalCount("Bubble.All.Metric1", 1);
  histogram.ExpectTotalCount("Bubble.Label.Metric1", 1);
}

TEST_F(BubbleUmaLoggerTest, LogMetricFromDelegate) {
  base::HistogramTester histogram;

  auto anchored_view = std::make_unique<View>();
  BubbleDialogDelegate delegate(views::BubbleAnchor(anchored_view.get()),
                                BubbleBorder::Arrow::TOP_LEFT);
  delegate.SetOwnedByWidget(WidgetDelegate::OwnedByWidgetPassKey());
  delegate.SetContentsView(std::make_unique<Label>());

  TestBubbleUmaLogger logger;
  const std::array<const char*, 1> allow_names({"Label"});
  logger.set_allowed_class_names_for_testing(allow_names);
  logger.set_delegate(&delegate);

  histogram.ExpectTotalCount("Bubble.All.Metric1", 0);
  histogram.ExpectTotalCount("Bubble.Label.Metric1", 0);
  logger.LogMetric(base::UmaHistogramTimes, "Metric1", base::Seconds(1));
  histogram.ExpectTotalCount("Bubble.All.Metric1", 1);
  histogram.ExpectTotalCount("Bubble.Label.Metric1", 1);
}

TEST_F(BubbleUmaLoggerTest, DoNotLogMetricNotFromAllowedClasses) {
  base::HistogramTester histogram;
  auto label = std::make_unique<Label>();
  TestBubbleUmaLogger logger;
  logger.set_bubble_view(label.get());

  histogram.ExpectTotalCount("Bubble.All.Metric1", 0);
  histogram.ExpectTotalCount("Bubble.Label.Metric1", 0);
  logger.LogMetric(base::UmaHistogramTimes, "Metric1", base::Seconds(1));
  histogram.ExpectTotalCount("Bubble.All.Metric1", 1);
  histogram.ExpectTotalCount("Bubble.Label.Metric1", 0);
}

namespace {

class SizeToContentsOnDestroyingObserver : public WidgetObserver {
 public:
  explicit SizeToContentsOnDestroyingObserver(BubbleDialogDelegate* delegate)
      : delegate_(delegate) {}
  ~SizeToContentsOnDestroyingObserver() override = default;

  SizeToContentsOnDestroyingObserver(
      const SizeToContentsOnDestroyingObserver&) = delete;
  SizeToContentsOnDestroyingObserver& operator=(
      const SizeToContentsOnDestroyingObserver&) = delete;

  void OnWidgetDestroying(Widget* widget) override {
    delegate_->SizeToContents();
    delegate_ = nullptr;
  }

 private:
  raw_ptr<BubbleDialogDelegate> delegate_;
};

}  // namespace

TEST_F(BubbleDialogDelegateViewTest, SizeToContentsDuringDestruction) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_widget->GetContentsView());

  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  SizeToContentsOnDestroyingObserver observer(bubble_delegate);
  bubble_widget->AddObserver(&observer);

  // This will trigger OnWidgetDestroying synchronously.
  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewTest, AdjustIfOffscreenClampsToWorkArea) {
#if BUILDFLAG(IS_OZONE)
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    GTEST_SKIP();
  }
#endif
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(nullptr);
  bubble_delegate->set_parent_window(anchor_widget->GetNativeView());
  const gfx::Rect work_area{800, 600};
  bubble_delegate->set_available_screen_bounds_callback(base::BindRepeating(
      [](const gfx::Rect& work_area, const gfx::Rect&) { return work_area; },
      work_area));

  bubble_delegate->set_adjust_if_offscreen(true);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  // Set an anchor rect outside the work area; when `adjust_if_offscreen()` is
  // true, the bubble bounds should be clamped to `work_area`.
  bubble_delegate->SetAnchorRect({900, 700, 10, 10});
  EXPECT_TRUE(work_area.Contains(bubble_delegate->GetBubbleBounds()));
  EXPECT_TRUE(work_area.Contains(bubble_widget->GetWindowBoundsInScreen()));

  bubble_widget->CloseNow();

  // When `adjust_if_offscreen()` is false, the bubble bounds should not be
  // clamped to `work_area`.
  auto* unadjusted_delegate = new TestBubbleDialogDelegateView(nullptr);
  unadjusted_delegate->set_parent_window(anchor_widget->GetNativeView());
  unadjusted_delegate->set_available_screen_bounds_callback(base::BindRepeating(
      [](const gfx::Rect& work_area, const gfx::Rect&) { return work_area; },
      work_area));
  unadjusted_delegate->set_adjust_if_offscreen(false);
  Widget* unadjusted_widget =
      BubbleDialogDelegateView::CreateBubble(unadjusted_delegate);
  unadjusted_widget->Show();

  unadjusted_delegate->SetAnchorRect({900, 700, 10, 10});
  EXPECT_FALSE(work_area.Contains(unadjusted_delegate->GetBubbleBounds()));
  EXPECT_FALSE(
      work_area.Contains(unadjusted_widget->GetWindowBoundsInScreen()));

  unadjusted_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewTest, AdjustIfOffscreenFitsAnchorWindowBounds) {
  gfx::Rect work_area = display::Screen::Get()->GetPrimaryDisplay().work_area();
#if BUILDFLAG(IS_OZONE)
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    work_area.set_origin(gfx::Point(0, 0));
  }
#endif
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  anchor_widget->SetBounds(work_area);
  const gfx::Rect anchor_window_bounds =
      anchor_widget->GetWindowBoundsInScreen();
  const gfx::Rect contents_bounds =
      anchor_widget->GetContentsView()->GetLocalBounds();

  View* anchor_view =
      anchor_widget->GetContentsView()->AddChildView(std::make_unique<View>());
  anchor_view->SetBoundsRect({20, 20, 30, 30});

  TestBubbleDialogDelegateView* bubble_delegate =
      new TestBubbleDialogDelegateView(anchor_view);
  bubble_delegate->set_should_show_window_title(false);
  bubble_delegate->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  bubble_delegate->set_adjust_if_offscreen(true);
  Widget* bubble_widget =
      BubbleDialogDelegateView::CreateBubble(bubble_delegate);
  bubble_widget->Show();

  BubbleFrameView* frame_view = bubble_delegate->GetBubbleFrameView();
  EXPECT_EQ(BubbleBorder::TOP_LEFT, frame_view->GetArrow());
  EXPECT_TRUE(
      anchor_window_bounds.Contains(bubble_delegate->GetBubbleBounds()));

  // Moving the anchor near the bottom-left of the anchor window should flip the
  // arrow vertically so the bubble stays inside the anchor window.
  anchor_view->SetBoundsRect({20, contents_bounds.bottom() - 50, 30, 30});
  EXPECT_EQ(BubbleBorder::BOTTOM_LEFT, frame_view->GetArrow());
  EXPECT_TRUE(
      anchor_window_bounds.Contains(bubble_delegate->GetBubbleBounds()));

  // Moving the anchor near the top-right should mirror the arrow horizontally.
  anchor_view->SetBoundsRect({contents_bounds.right() - 50, 20, 30, 30});
  EXPECT_EQ(BubbleBorder::TOP_RIGHT, frame_view->GetArrow());
  EXPECT_TRUE(
      anchor_window_bounds.Contains(bubble_delegate->GetBubbleBounds()));

  // Moving the anchor near the bottom-right should mirror both axes.
  anchor_view->SetBoundsRect(
      {contents_bounds.right() - 50, contents_bounds.bottom() - 50, 30, 30});
  EXPECT_EQ(BubbleBorder::BOTTOM_RIGHT, frame_view->GetArrow());
  EXPECT_TRUE(
      anchor_window_bounds.Contains(bubble_delegate->GetBubbleBounds()));

  // With `PreferredArrowAdjustment::kOffset`, horizontal overflow offsets the
  // arrow instead of mirroring horizontally, while vertical overflow still
  // flips the arrow vertically.
  frame_view->SetPreferredArrowAdjustment(
      BubbleFrameView::PreferredArrowAdjustment::kOffset);
  anchor_view->SetBoundsRect({contents_bounds.right() - 50, 20, 30, 30});
  EXPECT_EQ(BubbleBorder::TOP_LEFT, frame_view->GetArrow());
  EXPECT_NE(0, frame_view->bubble_border()->arrow_offset());
  EXPECT_TRUE(
      anchor_window_bounds.Contains(bubble_delegate->GetBubbleBounds()));

  anchor_view->SetBoundsRect(
      {contents_bounds.right() - 50, contents_bounds.bottom() - 50, 30, 30});
  EXPECT_EQ(BubbleBorder::BOTTOM_LEFT, frame_view->GetArrow());
  EXPECT_NE(0, frame_view->bubble_border()->arrow_offset());
  EXPECT_TRUE(
      anchor_window_bounds.Contains(bubble_delegate->GetBubbleBounds()));

  bubble_widget->CloseNow();
}

TEST_F(BubbleDialogDelegateViewTest, AcceptDragDrop) {
  auto bubble_delegate =
      std::make_unique<TestBubbleDialogDelegateView>(nullptr);
  EXPECT_TRUE(bubble_delegate->accept_drag_drop());
  bubble_delegate->set_accept_drag_drop(false);
  EXPECT_FALSE(bubble_delegate->accept_drag_drop());
}

// The anchor widget is observed as soon as the anchor is set, which is before
// the bubble's own widget is created. A theme change of the anchor widget in
// that window must not be forwarded to a null widget.
TEST_F(BubbleDialogDelegateViewTest,
       AnchorWidgetThemeChangeBeforeBubbleWidgetIsCreated) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  BubbleDialogDelegate delegate(BubbleAnchor(anchor_widget->GetContentsView()),
                                BubbleBorder::Arrow::TOP_LEFT);
  ASSERT_EQ(anchor_widget.get(), delegate.anchor_widget());
  ASSERT_EQ(nullptr, delegate.GetWidget());

  ChangeWidgetTheme(anchor_widget.get());

  EXPECT_EQ(anchor_widget.get(), delegate.anchor_widget());
}

// A delegate that is not owned by its widget outlives it, and keeps observing
// the anchor widget until the delegate itself is destroyed. A theme change of
// the anchor widget in that window must not be forwarded to a null widget.
TEST_F(BubbleDialogDelegateViewTest,
       AnchorWidgetThemeChangeAfterBubbleWidgetIsDestroyed) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto delegate = std::make_unique<BubbleDialogDelegate>(
      BubbleAnchor(anchor_widget->GetContentsView()),
      BubbleBorder::Arrow::TOP_LEFT);
  delegate->SetContentsView(std::make_unique<View>());
  std::unique_ptr<Widget> bubble_widget =
      BubbleDialogDelegate::CreateBubble(delegate.get());
  ASSERT_EQ(bubble_widget.get(), delegate->GetWidget());

  bubble_widget.reset();
  ASSERT_EQ(nullptr, delegate->GetWidget());
  ASSERT_EQ(anchor_widget.get(), delegate->anchor_widget());

  ChangeWidgetTheme(anchor_widget.get());

  EXPECT_EQ(anchor_widget.get(), delegate->anchor_widget());
}

TEST_F(BubbleDialogDelegateViewTest, AsViewDistinguishesBubbleDelegateView) {
  BubbleDialogDelegate delegate(BubbleAnchor(), BubbleBorder::Arrow::TOP_LEFT);
  EXPECT_EQ(delegate.AsView(WidgetDelegate::AsViewPassKey()), nullptr);

  auto bubble_view = std::make_unique<TestBubbleDialogDelegateView>(nullptr);
  EXPECT_EQ(bubble_view->AsView(WidgetDelegate::AsViewPassKey()),
            bubble_view.get());
}

TEST_F(BubbleDialogDelegateViewTest, CreateScopedBubbleAcceptsDelegateView) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto bubble_view = std::make_unique<TestBubbleDialogDelegateView>(
      anchor_widget->GetContentsView());
  ViewTracker tracker(bubble_view.get());

  ScopedWidget bubble =
      BubbleDialogDelegate::CreateScopedBubble(std::move(bubble_view));
  ASSERT_TRUE(bubble);
  EXPECT_TRUE(tracker.view());

  bubble->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(bubble);
  EXPECT_FALSE(tracker.view());
}

TEST_F(BubbleDialogDelegateViewTest, FrameSlotViewsSetBeforeAndAfterCreation) {
  std::unique_ptr<Widget> anchor_widget = CreateTestWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto delegate = std::make_unique<BubbleDialogDelegate>(
      BubbleAnchor(anchor_widget->GetContentsView()),
      BubbleBorder::Arrow::TOP_LEFT);
  delegate->SetContentsView(std::make_unique<View>());

  View* title = delegate->SetTitleView(std::make_unique<View>());
  View* header = delegate->SetHeaderView(std::make_unique<View>());
  View* footnote = delegate->SetFootnoteView(std::make_unique<View>());

  std::unique_ptr<Widget> bubble_widget =
      BubbleDialogDelegate::CreateBubble(delegate.get());
  BubbleFrameView* frame = delegate->GetBubbleFrameView();
  ASSERT_NE(frame, nullptr);
  EXPECT_EQ(frame->title(), title);
  EXPECT_EQ(frame->GetHeaderViewForTesting(), header);
  EXPECT_EQ(frame->GetFootnoteView(), footnote);

  View* updated_title = delegate->SetTitleView(std::make_unique<View>());
  EXPECT_EQ(frame->title(), updated_title);
  delegate->SetHeaderView(nullptr);
  EXPECT_EQ(frame->GetHeaderViewForTesting(), nullptr);
  delegate->SetFootnoteView(nullptr);
  EXPECT_EQ(frame->GetFootnoteView(), nullptr);
}

}  // namespace views
