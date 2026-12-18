// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/glic_selection_widget.h"

#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animation_element.h"
#include "ui/compositor/layer_animator.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/decomposed_transform.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/client_view.h"

namespace glic {

class GlicSelectionWidgetTest : public ChromeViewsTestBase {
 public:
  GlicSelectionWidgetTest() = default;
  ~GlicSelectionWidgetTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    animation_resetter_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  }

  void TearDown() override {
    animation_resetter_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  gfx::AnimationTestApi::RenderModeResetter animation_resetter_;
};

class TestWidgetObserver : public views::WidgetObserver {
 public:
  explicit TestWidgetObserver(views::Widget* widget) {
    observation_.Observe(widget);
  }
  ~TestWidgetObserver() override = default;

  void OnWidgetDestroyed(views::Widget* widget) override {
    observation_.Reset();
    widget_destroyed = true;
    if (quit_closure) {
      std::move(quit_closure).Run();
    }
  }

  bool widget_destroyed = false;
  base::OnceClosure quit_closure;

 private:
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

class TestWidgetActionDelegate
    : public GlicSelectionWidgetDelegate::ActionDelegate {
 public:
  void OnAskGemini() override { ask_gemini_called = true; }
  void OnHovered() override {}
  gfx::Rect GetContainerBounds() override { return container_bounds; }
  void OnCopy() override { copy_called = true; }
  void OnHide() override { hide_called = true; }
  void OnSettings() override { settings_called = true; }
  void OnWidgetClose() override { widget_close_called = true; }

  gfx::Rect container_bounds;
  bool widget_close_called = false;
  bool ask_gemini_called = false;
  bool copy_called = false;
  bool hide_called = false;
  bool settings_called = false;
};

TEST_F(GlicSelectionWidgetTest, CopyButtonsHiddenByDefault) {
  gfx::Rect anchor_rect(10, 10, 100, 100);
  std::u16string selected_text = u"selected text";

  auto test_delegate = std::make_unique<TestWidgetActionDelegate>();
  auto widget_delegate = std::make_unique<GlicSelectionWidgetDelegate>(
      *test_delegate, anchor_rect, selected_text,
      GlicSelectionInlineCueFeatureParams{}, /*use_small_chip=*/false,
      GlicSelectionSmallChipFeatureParams{});

  views::View* contents_view = widget_delegate->GetContentsView();
  ASSERT_TRUE(contents_view);

  auto children = contents_view->children();
  ASSERT_EQ(children.size(), 1u);

  auto pill_children = children[0]->children();
  ASSERT_EQ(pill_children.size(), 2u);
  auto* ask_gemini_btn =
      views::AsViewClass<views::MdTextButton>(pill_children[0]);
  ASSERT_TRUE(ask_gemini_btn);
  EXPECT_TRUE(ask_gemini_btn->HasImage(views::Button::STATE_NORMAL));
  EXPECT_FALSE(
      ask_gemini_btn->GetImageModel(views::Button::STATE_HOVERED).has_value());
  EXPECT_FALSE(
      ask_gemini_btn->GetImageModel(views::Button::STATE_PRESSED).has_value());

  auto close_children = pill_children[1]->children();
  ASSERT_EQ(close_children.size(), 1u);
  EXPECT_TRUE(views::AsViewClass<views::ImageButton>(close_children[0]));
}

TEST_F(GlicSelectionWidgetTest, ButtonsTriggerCallbacks) {
  gfx::Rect anchor_rect(10, 10, 100, 100);
  std::u16string selected_text = u"selected text";

  GlicSelectionInlineCueFeatureParams feature_params;
  feature_params.show_copy_buttons = true;
  auto test_delegate = std::make_unique<TestWidgetActionDelegate>();
  auto widget_delegate = std::make_unique<GlicSelectionWidgetDelegate>(
      *test_delegate, anchor_rect, selected_text, feature_params,
      /*use_small_chip=*/false, GlicSelectionSmallChipFeatureParams{});

  views::View* contents_view = widget_delegate->GetContentsView();
  ASSERT_TRUE(contents_view);

  auto children = contents_view->children();
  ASSERT_EQ(children.size(), 1u);

  auto pill_children = children[0]->children();
  ASSERT_EQ(pill_children.size(), 3u);

  auto* ask_gemini_btn =
      views::AsViewClass<views::MdTextButton>(pill_children[0]);
  auto* copy_btn = views::AsViewClass<views::ImageButton>(pill_children[1]);

  views::View* close_pill = pill_children[2];
  auto close_children = close_pill->children();
  ASSERT_EQ(close_children.size(), 1u);
  auto* close_btn = views::AsViewClass<views::ImageButton>(close_children[0]);

  ASSERT_TRUE(ask_gemini_btn);
  ASSERT_TRUE(copy_btn);
  ASSERT_TRUE(close_btn);

  // Manually run callbacks since we don't have a widget to receive events.
  views::test::ButtonTestApi(ask_gemini_btn)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_TRUE(test_delegate->ask_gemini_called);

  views::test::ButtonTestApi(copy_btn).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_TRUE(test_delegate->copy_called);

  EXPECT_EQ(close_btn->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_CLOSE));

  views::test::ButtonTestApi(close_btn).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_TRUE(test_delegate->hide_called);
}

TEST_F(GlicSelectionWidgetTest, ShowAndCloseWidget) {
  gfx::Rect anchor_rect(10, 10, 100, 100);
  std::u16string selected_text = u"selected text";

  auto test_delegate = std::make_unique<TestWidgetActionDelegate>();
  auto widget_delegate = std::make_unique<GlicSelectionWidgetDelegate>(
      *test_delegate, anchor_rect, selected_text,
      GlicSelectionInlineCueFeatureParams{}, /*use_small_chip=*/false,
      GlicSelectionSmallChipFeatureParams{});

  EXPECT_FALSE(widget_delegate->GetWidget());

  std::unique_ptr<views::Widget> anchor_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  anchor_widget->Show();
  widget_delegate->set_parent_window(anchor_widget->GetNativeView());
  widget_delegate->ShowWidget();
  views::Widget* widget = widget_delegate->GetWidget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(widget->client_view()->layer());
  EXPECT_FALSE(widget->client_view()->layer()->fills_bounds_opaquely());
  widget->Show();
  EXPECT_TRUE(widget->IsVisible());

  TestWidgetObserver observer(widget);
  base::RunLoop run_loop;
  observer.quit_closure = run_loop.QuitClosure();

  widget_delegate->CloseWidget();
  run_loop.Run();

  EXPECT_TRUE(observer.widget_destroyed);
  EXPECT_TRUE(test_delegate->widget_close_called);
}

TEST_F(GlicSelectionWidgetTest, SmallChip) {
  gfx::Rect anchor_rect(10, 10, 100, 100);
  std::u16string selected_text = u"selected text";

  auto test_delegate = std::make_unique<TestWidgetActionDelegate>();
  auto widget_delegate = std::make_unique<GlicSelectionWidgetDelegate>(
      *test_delegate, anchor_rect, selected_text,
      GlicSelectionInlineCueFeatureParams{}, /*use_small_chip=*/true,
      GlicSelectionSmallChipFeatureParams{});

  EXPECT_EQ(widget_delegate->arrow(), views::BubbleBorder::BOTTOM_LEFT);

  views::View* contents_view = widget_delegate->GetContentsView();
  ASSERT_TRUE(contents_view);
  ASSERT_EQ(contents_view->children().size(), 1u);

  auto pill_children = contents_view->children()[0]->children();
  ASSERT_EQ(pill_children.size(), 1u);

  auto* ask_gemini_btn =
      views::AsViewClass<views::MdTextButton>(pill_children[0]);
  ASSERT_TRUE(ask_gemini_btn);
  EXPECT_TRUE(ask_gemini_btn->GetText().empty());
  EXPECT_EQ(ask_gemini_btn->GetPreferredSize(), gfx::Size(30, 30));
  EXPECT_EQ(ask_gemini_btn->GetCornerRadii(),
            gfx::RoundedCornersF(15, 15, 15, 0));
  EXPECT_EQ(views::InkDrop::Get(ask_gemini_btn)->GetMode(),
            views::InkDropHost::InkDropMode::ON);
  EXPECT_TRUE(ask_gemini_btn->GetHasInkDropActionOnClick());
  EXPECT_TRUE(ask_gemini_btn->GetShowInkDropWhenHotTracked());
  EXPECT_TRUE(ask_gemini_btn->HasImage(views::Button::STATE_NORMAL));
  EXPECT_FALSE(
      ask_gemini_btn->GetImageModel(views::Button::STATE_HOVERED).has_value());
  EXPECT_FALSE(
      ask_gemini_btn->GetImageModel(views::Button::STATE_PRESSED).has_value());

  std::unique_ptr<views::Widget> anchor_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  anchor_widget->Show();
  widget_delegate->set_parent_window(anchor_widget->GetNativeView());
  widget_delegate->ShowWidget();
  views::Widget* widget = widget_delegate->GetWidget();
  ASSERT_TRUE(widget);
  EXPECT_EQ(
      views::InkDrop::Get(ask_gemini_btn)->GetBaseColor(),
      widget->GetColorProvider()->GetColor(ui::kColorSysStateHoverOnSubtle));

  views::test::ButtonTestApi(ask_gemini_btn)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_TRUE(test_delegate->ask_gemini_called);

  TestWidgetObserver observer(widget);
  base::RunLoop run_loop;
  observer.quit_closure = run_loop.QuitClosure();
  widget_delegate->CloseWidget();
  run_loop.Run();
}

TEST_F(GlicSelectionWidgetTest, SmallChipBottom) {
  gfx::Rect anchor_rect(10, 10, 100, 100);
  std::u16string selected_text = u"selected text";

  auto test_delegate = std::make_unique<TestWidgetActionDelegate>();
  auto widget_delegate = std::make_unique<GlicSelectionWidgetDelegate>(
      *test_delegate, anchor_rect, selected_text,
      GlicSelectionInlineCueFeatureParams{}, /*use_small_chip=*/true,
      GlicSelectionSmallChipFeatureParams{.on_top = false});

  EXPECT_EQ(widget_delegate->arrow(), views::BubbleBorder::TOP_LEFT);

  views::View* contents_view = widget_delegate->GetContentsView();
  ASSERT_TRUE(contents_view);
  ASSERT_EQ(contents_view->children().size(), 1u);
  auto pill_children = contents_view->children()[0]->children();
  ASSERT_EQ(pill_children.size(), 1u);
  auto* ask_gemini_btn =
      views::AsViewClass<views::MdTextButton>(pill_children[0]);
  ASSERT_TRUE(ask_gemini_btn);
  EXPECT_EQ(ask_gemini_btn->GetCornerRadii(),
            gfx::RoundedCornersF(0, 15, 15, 15));
  EXPECT_EQ(views::InkDrop::Get(ask_gemini_btn)->GetMode(),
            views::InkDropHost::InkDropMode::ON);
}

class GlicSelectionWidgetBoundsTest : public GlicSelectionWidgetTest {
 protected:
  static constexpr gfx::Rect kContainerBounds{100, 100, 300, 200};

  std::unique_ptr<GlicSelectionWidgetDelegate> CreateWidgetDelegate(
      const gfx::Rect& selection,
      bool use_small_chip = false) {
    test_delegate_.container_bounds = kContainerBounds;
    return std::make_unique<GlicSelectionWidgetDelegate>(
        test_delegate_, selection, u"selected text",
        GlicSelectionInlineCueFeatureParams{}, use_small_chip,
        GlicSelectionSmallChipFeatureParams{});
  }

  TestWidgetActionDelegate test_delegate_;
};

TEST_F(GlicSelectionWidgetBoundsTest, FlipsBelowWhenOverflowingTop) {
  auto widget_delegate = CreateWidgetDelegate(gfx::Rect(200, 105, 30, 15));
  EXPECT_EQ(widget_delegate->arrow(), views::BubbleBorder::TOP_RIGHT);
}

TEST_F(GlicSelectionWidgetBoundsTest, ShiftsHorizontallyWithoutFlipping) {
  auto widget_delegate = CreateWidgetDelegate(gfx::Rect(380, 250, 15, 15),
                                              /*use_small_chip=*/true);
  EXPECT_EQ(widget_delegate->arrow(), views::BubbleBorder::BOTTOM_LEFT);

  std::unique_ptr<views::Widget> anchor_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  anchor_widget->Show();
  widget_delegate->set_parent_window(anchor_widget->GetNativeView());
  widget_delegate->ShowWidget();
  views::Widget* widget = widget_delegate->GetWidget();
  ASSERT_TRUE(widget);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().right(),
            kContainerBounds.right());

  TestWidgetObserver observer(widget);
  base::RunLoop run_loop;
  observer.quit_closure = run_loop.QuitClosure();
  widget_delegate->CloseWidget();
  run_loop.Run();
}

TEST_F(GlicSelectionWidgetBoundsTest, SmallChipPopsUpOnShow) {
  animation_resetter_.reset();
  animation_resetter_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode non_zero_duration(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  auto widget_delegate = CreateWidgetDelegate(gfx::Rect(200, 250, 15, 15),
                                              /*use_small_chip=*/true);
  std::unique_ptr<views::Widget> anchor_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  anchor_widget->Show();
  widget_delegate->set_parent_window(anchor_widget->GetNativeView());
  widget_delegate->ShowWidget();

  ui::Layer* layer = widget_delegate->GetContentsView()->layer();
  ASSERT_TRUE(layer);
  EXPECT_TRUE(layer->GetAnimator()->IsAnimatingProperty(
      ui::LayerAnimationElement::TRANSFORM));
  EXPECT_FALSE(layer->GetAnimator()->IsAnimatingProperty(
      ui::LayerAnimationElement::OPACITY));
  // Verify the start transform is decomposable so it actually interpolates
  // instead of snapping straight to identity.
  EXPECT_TRUE(layer->transform().Decompose().has_value());
  EXPECT_LT(layer->transform().To2dScale().x(), 0.1f);

  TestWidgetObserver observer(widget_delegate->GetWidget());
  base::RunLoop run_loop;
  observer.quit_closure = run_loop.QuitClosure();
  widget_delegate->CloseWidget();
  run_loop.Run();
}

}  // namespace glic
