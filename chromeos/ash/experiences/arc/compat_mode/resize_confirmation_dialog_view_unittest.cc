// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/arc/compat_mode/resize_confirmation_dialog_view.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chromeos/ash/experiences/arc/compat_mode/test/compat_mode_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/test/test_widget_observer.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"

namespace arc {
namespace {

class ResizeConfirmationDialogViewTest : public CompatModeTestBase {
 public:
  // CompatModeTestBase:
  void SetUp() override {
    CompatModeTestBase::SetUp();
    parent_widget_ = CreateArcWidget(/*app_id=*/"123");
    parent_widget_->SetBounds(gfx::Rect(800, 800));
    auto dialog_view = std::make_unique<ResizeConfirmationDialogView>(
        parent_widget_.get(),
        base::BindOnce(&ResizeConfirmationDialogViewTest::OnClicked,
                       base::Unretained(this)));
    dialog_view_tracker_.SetView(dialog_view.get());
    widget_ =
        views::BubbleDialogDelegateView::CreateBubble(std::move(dialog_view))
            ->GetWeakPtr();
    widget_->Show();
  }

  void TearDown() override {
    if (widget_) {
      widget_->CloseNow();
    }

    if (parent_widget_) {
      parent_widget_->CloseNow();
      parent_widget_.reset();
    }

    CompatModeTestBase::TearDown();
  }

 protected:
  void ClickDialogButton(bool accept, bool with_checkbox) {
    auto* dialog_view = views::AsViewClass<ResizeConfirmationDialogView>(
        dialog_view_tracker_.view());
    ResizeConfirmationDialogView::TestApi dialog_view_test(dialog_view);
    if (with_checkbox) {
      dialog_view_test.SelectDoNotAskCheckbox();
    }

    auto* target_button = accept ? dialog_view_test.accept_button()
                                 : dialog_view_test.cancel_button();

    LeftClickOnView(widget_.get(), target_button);
  }

  views::Widget* widget() { return widget_.get(); }
  views::Widget* parent_widget() { return parent_widget_.get(); }
  bool callback_called() { return callback_called_; }
  bool callback_accepted() { return callback_accepted_; }
  bool callback_do_not_ask_again() { return callback_do_not_ask_again_; }

 private:
  void OnClicked(bool accepted, bool do_not_ask_again) {
    callback_called_ = true;
    callback_accepted_ = accepted;
    callback_do_not_ask_again_ = do_not_ask_again;
  }

  // For callback checks.
  bool callback_called_{false};
  bool callback_accepted_{false};
  bool callback_do_not_ask_again_{false};

  // A LayoutProvider must exist in scope in order to set up views.
  views::LayoutProvider layout_provider;

  views::ViewTracker dialog_view_tracker_;
  base::WeakPtr<views::Widget> widget_;
  std::unique_ptr<views::Widget> parent_widget_;
};

TEST_F(ResizeConfirmationDialogViewTest, ClickAcceptWithCheckbox) {
  ClickDialogButton(/*accept=*/true, /*with_checkbox=*/true);
  EXPECT_TRUE(callback_called());
  EXPECT_TRUE(callback_accepted());
  EXPECT_TRUE(callback_do_not_ask_again());
}

TEST_F(ResizeConfirmationDialogViewTest, ClickCancelWithCheckbox) {
  ClickDialogButton(/*accept=*/false, /*with_checkbox=*/true);
  EXPECT_TRUE(callback_called());
  EXPECT_FALSE(callback_accepted());
  EXPECT_TRUE(callback_do_not_ask_again());
}

TEST_F(ResizeConfirmationDialogViewTest, ClickAcceptWithoutCheckbox) {
  ClickDialogButton(/*accept=*/true, /*with_checkbox=*/false);
  EXPECT_TRUE(callback_called());
  EXPECT_TRUE(callback_accepted());
  EXPECT_FALSE(callback_do_not_ask_again());
}

TEST_F(ResizeConfirmationDialogViewTest, ClickCancelWithoutCheckbox) {
  ClickDialogButton(/*accept=*/false, /*with_checkbox=*/false);
  EXPECT_TRUE(callback_called());
  EXPECT_FALSE(callback_accepted());
  EXPECT_FALSE(callback_do_not_ask_again());
}

TEST_F(ResizeConfirmationDialogViewTest, CloseWidget) {
  EXPECT_FALSE(callback_called());
  widget()->CloseNow();
  EXPECT_TRUE(callback_called());
  EXPECT_FALSE(callback_accepted());
  EXPECT_FALSE(callback_do_not_ask_again());
}

TEST_F(ResizeConfirmationDialogViewTest, CloseParentWidget) {
  EXPECT_FALSE(callback_called());
  parent_widget()->CloseNow();
  EXPECT_TRUE(callback_called());
  EXPECT_FALSE(callback_accepted());
  EXPECT_FALSE(callback_do_not_ask_again());
}
}  // namespace
}  // namespace arc
