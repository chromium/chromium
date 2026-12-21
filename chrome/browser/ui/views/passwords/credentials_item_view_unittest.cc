// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/credentials_item_view.h"

#include <memory>
#include <utility>

#include "chrome/test/views/chrome_views_test_base.h"
#include "components/password_manager/core/browser/password_form.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"

namespace {

class TestCredentialsItemView : public CredentialsItemView {
 public:
  explicit TestCredentialsItemView(const password_manager::PasswordForm* form)
      : CredentialsItemView(PressedCallback(), u"Account", u"", form) {}

  bool TakePaintScheduled() { return std::exchange(paint_scheduled_, false); }

 private:
  // views::View:
  void OnDidSchedulePaint(const gfx::Rect& rect) override {
    paint_scheduled_ = true;
  }

  bool paint_scheduled_ = false;
};

using CredentialsItemViewTest = ChromeViewsTestBase;

TEST_F(CredentialsItemViewTest, RepaintsOnKeyboardFocusAndBlurWithoutRing) {
  password_manager::PasswordForm form;
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* item =
      widget->SetContentsView(std::make_unique<TestCredentialsItemView>(&form));
  widget->SetBounds(gfx::Rect(100, 100, 200, 48));
  widget->Show();
  widget->GetFocusManager()->ClearFocus();
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(item->GetInstallFocusRingOnFocus());
  item->TakePaintScheduled();

  widget->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
  ASSERT_TRUE(item->HasFocus());
  EXPECT_TRUE(item->TakePaintScheduled());

  widget->GetFocusManager()->ClearFocus();
  EXPECT_FALSE(item->HasFocus());
  EXPECT_TRUE(item->TakePaintScheduled());
}

}  // namespace
