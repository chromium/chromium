// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/ttc/ttc_confirmation_view.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "chrome/browser/ui/views/ttc/ttc_view_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/metrics.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"

namespace ttc {

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

class FakeTtcViewDelegate : public TtcViewDelegate {
 public:
  const std::vector<bool>& decisions() const { return decisions_; }
  void set_on_answer(base::RepeatingClosure on_answer) {
    on_answer_ = std::move(on_answer);
  }

  // TtcViewDelegate:
  void EndSessionAsync() override {}
  base::CallbackListSubscription RegisterAudioLevelCallback(
      base::RepeatingCallback<void(float)> callback) override {
    return {};
  }
  void ToggleMicMuted() override {}
  bool CanSaveDebugTrace() const override { return false; }
  void SaveDebugTrace() override {}
  void AnswerHotlConfirmationAsync(bool approved) override {
    decisions_.push_back(approved);
    if (on_answer_) {
      on_answer_.Run();
    }
  }

 private:
  std::vector<bool> decisions_;
  base::RepeatingClosure on_answer_;
};

class TtcConfirmationViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    anchor_widget_->SetBounds(gfx::Rect(100, 100, 400, 300));
    auto root = std::make_unique<views::View>();
    parent_container_ = root->AddChildView(std::make_unique<views::View>());
    parent_container_->SetBounds(10, 15, 380, 270);
    anchor_view_ =
        parent_container_->AddChildView(std::make_unique<views::View>());
    anchor_view_->SetBounds(10, 15, 360, 240);
    anchor_widget_->SetContentsView(std::move(root));
    anchor_widget_->Show();
  }

  void TearDown() override {
    view_.reset();
    anchor_view_ = nullptr;
    parent_container_ = nullptr;
    anchor_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  bool ShowPrompt(const gfx::Rect& target_bounds) {
    view_ = std::make_unique<TtcConfirmationView>(*anchor_view_, delegate_,
                                                  target_bounds);
    return view_->Show();
  }

  views::DialogDelegate* bubble_dialog() {
    views::Widget* widget = view_->bubble_widget_for_testing();
    return widget ? widget->widget_delegate()->AsDialogDelegate() : nullptr;
  }

  gfx::Rect highlight_bounds() {
    return view_->highlight_widget_for_testing()->GetWindowBoundsInScreen();
  }

  FakeTtcViewDelegate delegate_;
  std::unique_ptr<views::Widget> anchor_widget_;
  raw_ptr<views::View> parent_container_ = nullptr;
  raw_ptr<views::View> anchor_view_ = nullptr;
  std::unique_ptr<TtcConfirmationView> view_;
};

TEST_F(TtcConfirmationViewTest, ShowsLocalizedLabelsAndSafetyDefaults) {
  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  views::Widget* bubble = view_->bubble_widget_for_testing();
  views::Widget* highlight = view_->highlight_widget_for_testing();
  ASSERT_NE(bubble_dialog(), nullptr);
  ASSERT_NE(highlight, nullptr);

  EXPECT_TRUE(bubble->IsVisible());
  EXPECT_FALSE(bubble->IsActive());
  EXPECT_EQ(bubble->GetPrimaryWindowWidget(), anchor_widget_.get());
  EXPECT_EQ(bubble_dialog()->AsBubbleDialogDelegate()->anchor_widget(),
            anchor_widget_.get());
  EXPECT_TRUE(highlight->IsVisible());
  EXPECT_FALSE(highlight->CanActivate());
  EXPECT_FALSE(
      highlight->GetContentsView()->GetCanProcessEventsWithinSubtree());
  EXPECT_TRUE(
      ui::IsAlert(bubble->widget_delegate()->GetAccessibleWindowRole()));
  EXPECT_FALSE(bubble->widget_delegate()->ShouldShowCloseButton());
  EXPECT_FALSE(bubble_dialog()->ShouldAllowKeyEventsDuringInputProtection());
  EXPECT_FALSE(
      bubble_dialog()->AsBubbleDialogDelegate()->ShouldCloseOnDeactivate());

  EXPECT_EQ(bubble_dialog()->GetOkButton()->GetText(),
            l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES));
  EXPECT_EQ(bubble_dialog()->GetCancelButton()->GetText(),
            l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_NO));
  EXPECT_EQ(
      bubble_dialog()->GetOkButton()->GetProperty(views::kElementIdentifierKey),
      TtcConfirmationView::kYesButtonElementId);
  EXPECT_EQ(bubble_dialog()->GetCancelButton()->GetProperty(
                views::kElementIdentifierKey),
            TtcConfirmationView::kNoButtonElementId);
  EXPECT_FALSE(bubble_dialog()->GetOkButton()->GetIsDefault());
  EXPECT_EQ(bubble_dialog()->GetDefaultDialogButton(),
            static_cast<int>(ui::mojom::DialogButton::kCancel));
  EXPECT_EQ(bubble_dialog()->GetCancelButton()->GetIsDefault(),
            views::PlatformStyle::kDialogDefaultButtonCanBeCancel);
}

TEST_F(TtcConfirmationViewTest, HighlightOutlinesAndCropsTarget) {
  const gfx::Rect target(10, 20, 50, 30);
  ASSERT_TRUE(ShowPrompt(target));

  gfx::Rect expected = target;
  expected.Offset(anchor_view_->GetBoundsInScreen().OffsetFromOrigin());
  expected.Outset(TtcConfirmationView::kHighlightThickness);
  EXPECT_EQ(highlight_bounds(), expected);

  // Partly offscreen targets are cropped to the visible page bounds.
  ASSERT_TRUE(ShowPrompt(gfx::Rect(-20, 10, 50, 20)));
  const gfx::Rect page_bounds = anchor_view_->GetBoundsInScreen();
  EXPECT_TRUE(page_bounds.Contains(highlight_bounds()));
  EXPECT_EQ(highlight_bounds().x(), page_bounds.x());
  EXPECT_EQ(highlight_bounds().right(),
            page_bounds.x() + 30 + TtcConfirmationView::kHighlightThickness);
}

TEST_F(TtcConfirmationViewTest, EmptyOffscreenOrHiddenAnchorFailsClosed) {
  EXPECT_FALSE(ShowPrompt(gfx::Rect()));
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);

  // Just outside `anchor_view_` within `kHighlightThickness` still fails.
  EXPECT_FALSE(ShowPrompt(gfx::Rect(-2, 10, 2, 20)));

  views::View unparented;
  TtcConfirmationView unparented_prompt(unparented, delegate_,
                                        gfx::Rect(10, 10, 50, 20));
  EXPECT_FALSE(unparented_prompt.Show());

  auto deleted_before_show = std::make_unique<views::View>();
  TtcConfirmationView deleted_prompt(*deleted_before_show, delegate_,
                                     gfx::Rect(10, 10, 50, 20));
  deleted_before_show.reset();
  EXPECT_FALSE(deleted_prompt.Show());

  anchor_view_->SetBounds(10, 15, 0, 0);
  EXPECT_FALSE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  anchor_view_->SetBounds(10, 15, 360, 240);

  anchor_widget_->Hide();
  EXPECT_FALSE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  EXPECT_THAT(delegate_.decisions(), IsEmpty());
}

TEST_F(TtcConfirmationViewTest, YesNoAndEscapeResolveOnceAndCloseWidgets) {
  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  // Input protection ignores clicks immediately after Show().
  views::test::ButtonTestApi(bubble_dialog()->GetOkButton())
      .NotifyDefaultMouseClick();
  EXPECT_NE(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_THAT(delegate_.decisions(), IsEmpty());

  task_environment()->AdvanceClock(views::GetDoubleClickInterval());
  views::test::ButtonTestApi(bubble_dialog()->GetOkButton())
      .NotifyDefaultMouseClick();
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);

  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  task_environment()->AdvanceClock(views::GetDoubleClickInterval());
  views::test::ButtonTestApi(bubble_dialog()->GetCancelButton())
      .NotifyDefaultMouseClick();
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);

  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  // Activate the bubble before sending Esc; View::CanHandleAccelerators()
  // requires an active top-level widget on Desktop Aura.
  view_->bubble_widget_for_testing()->Activate();
  EXPECT_TRUE(
      view_->bubble_widget_for_testing()->GetFocusManager()->ProcessAccelerator(
          ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)));
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);
  EXPECT_THAT(delegate_.decisions(), ElementsAre(true, false, false));
}

TEST_F(TtcConfirmationViewTest, DelegateCanDestroyViewSynchronously) {
  delegate_.set_on_answer(base::BindLambdaForTesting([&]() { view_.reset(); }));

  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  task_environment()->AdvanceClock(views::GetDoubleClickInterval());
  views::test::ButtonTestApi(bubble_dialog()->GetOkButton())
      .NotifyDefaultMouseClick();
  EXPECT_EQ(view_, nullptr);

  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  view_->bubble_widget_for_testing()->Activate();
  EXPECT_TRUE(
      view_->bubble_widget_for_testing()->GetFocusManager()->ProcessAccelerator(
          ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)));
  EXPECT_EQ(view_, nullptr);

  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  anchor_view_->SetVisible(false);
  EXPECT_EQ(view_, nullptr);
  anchor_view_->SetVisible(true);
  EXPECT_THAT(delegate_.decisions(), ElementsAre(true, false, false));
}

TEST_F(TtcConfirmationViewTest, DestroyingViewResolvesNothing) {
  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));

  view_.reset();

  EXPECT_THAT(delegate_.decisions(), IsEmpty());
}

TEST_F(TtcConfirmationViewTest, CloseClosesWidgetsAndDeniesOnce) {
  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));

  view_->Close();
  view_->Close();

  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);
  EXPECT_THAT(delegate_.decisions(), ElementsAre(false));
}

TEST_F(TtcConfirmationViewTest, FollowsWindowAncestorAndAnchorBoundsChanges) {
  const gfx::Rect target(60, 40, 50, 30);
  ASSERT_TRUE(ShowPrompt(target));
  gfx::Point prev_bubble =
      view_->bubble_widget_for_testing()->GetWindowBoundsInScreen().origin();

  // Moving the top-level window shifts both the highlight and the bubble.
  anchor_widget_->SetBounds(gfx::Rect(150, 160, 400, 300));
  gfx::Rect expected = target;
  expected.Offset(anchor_view_->GetBoundsInScreen().OffsetFromOrigin());
  expected.Outset(TtcConfirmationView::kHighlightThickness);
  EXPECT_EQ(highlight_bounds(), expected);
  gfx::Point after_window =
      view_->bubble_widget_for_testing()->GetWindowBoundsInScreen().origin();
  EXPECT_EQ(after_window - prev_bubble, gfx::Vector2d(50, 60));

  // Moving an ancestor container while `anchor_view_` stays at (10, 15) inside
  // it also shifts both widgets.
  parent_container_->SetBounds(25, 35, 365, 250);
  expected.Offset(15, 20);
  EXPECT_EQ(highlight_bounds(), expected);
  gfx::Point after_ancestor =
      view_->bubble_widget_for_testing()->GetWindowBoundsInScreen().origin();
  EXPECT_EQ(after_ancestor - after_window, gfx::Vector2d(15, 20));

  // Moving `anchor_view_` inside `parent_container_` shifts both widgets too.
  anchor_view_->SetBounds(20, 25, 340, 220);
  expected.Offset(10, 10);
  EXPECT_EQ(highlight_bounds(), expected);
  EXPECT_EQ(
      view_->bubble_widget_for_testing()->GetWindowBoundsInScreen().origin() -
          after_ancestor,
      gfx::Vector2d(10, 10));

  // Shrinking `anchor_view_` so the target falls outside denies once.
  anchor_view_->SetBounds(20, 25, 40, 40);
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);
  anchor_widget_->SetBounds(gfx::Rect(160, 170, 400, 300));
  EXPECT_THAT(delegate_.decisions(), ElementsAre(false));
}

TEST_F(TtcConfirmationViewTest,
       HidingMinimizingOrDeletingAnchorOrWidgetDeniesOnce) {
  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  anchor_view_->SetVisible(false);
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);
  anchor_view_->SetVisible(true);

#if !BUILDFLAG(IS_MAC)
  // macOS NSWindow miniaturize animates asynchronously via WindowServer.
  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  anchor_widget_->Minimize();
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);
  anchor_widget_->Restore();
#endif

  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  anchor_widget_->Hide();
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);
  anchor_widget_->Show();

  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  std::unique_ptr<views::View> owned_anchor =
      parent_container_->RemoveChildViewT(anchor_view_.ExtractAsDangling());
  anchor_view_ = nullptr;
  owned_anchor.reset();
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);

  anchor_view_ =
      parent_container_->AddChildView(std::make_unique<views::View>());
  anchor_view_->SetBounds(10, 15, 360, 240);
  ASSERT_TRUE(ShowPrompt(gfx::Rect(10, 10, 50, 20)));
  anchor_widget_->CloseNow();
  EXPECT_EQ(view_->bubble_widget_for_testing(), nullptr);
  EXPECT_EQ(view_->highlight_widget_for_testing(), nullptr);
#if BUILDFLAG(IS_MAC)
  EXPECT_THAT(delegate_.decisions(), ElementsAre(false, false, false, false));
#else
  EXPECT_THAT(delegate_.decisions(),
              ElementsAre(false, false, false, false, false));
#endif
}

}  // namespace

}  // namespace ttc
