// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/password_add_username_view.h"

#include <utility>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "chrome/browser/ui/views/passwords/password_bubble_view_test_base.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/common/password_manager_ui.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

using ::testing::Return;
using ::testing::ReturnRef;

class PasswordAddUsernameViewTest : public PasswordBubbleViewTestBase {
 public:
  PasswordAddUsernameViewTest() {
    ON_CALL(*model_delegate_mock(), GetState)
        .WillByDefault(Return(
            password_manager::ui::GENERATED_PASSWORD_CONFIRMATION_STATE));
    ON_CALL(*model_delegate_mock(), GetPendingPassword)
        .WillByDefault(ReturnRef(pending_password_));
  }

  void TearDown() override {
    if (view_) {
      std::exchange(view_, nullptr)
          ->GetWidget()
          ->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
    }
    PasswordBubbleViewTestBase::TearDown();
  }

  void CreateViewAndShow() {
    CreateAnchorViewAndShow();
    view_ = new PasswordAddUsernameView(
        web_contents(), views::BubbleAnchor(anchor_view()),
        LocationBarBubbleDelegateView::AUTOMATIC);
    views::BubbleDialogDelegateView::CreateBubble(view_)->Show();
  }

 protected:
  password_manager::PasswordForm pending_password_;
  raw_ptr<PasswordAddUsernameView> view_ = nullptr;
};

// Regression test for crbug.com/579574518.
TEST_F(PasswordAddUsernameViewTest, ShowsCrossSiteFrameOriginAsSubtitle) {
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://outer.com"), web_contents()->GetPrimaryMainFrame());
  ON_CALL(*model_delegate_mock(), GetOrigin)
      .WillByDefault(Return(url::Origin::Create(GURL("https://inner.com"))));
  CreateViewAndShow();

  EXPECT_EQ(view_->GetSubtitle(), u"inner.com");
}
