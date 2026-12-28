// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/notification_example.h"

#include <memory>
#include <utility>

#include "base/test/run_until.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/views/notification_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace views::examples {

class NotificationExampleTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
    example_ = std::make_unique<NotificationExample>();
    auto container = std::make_unique<View>();
    example_->CreateExampleView(container.get());
    // The example shows the notification once the container is in a widget.
    widget_->SetContentsView(std::move(container));
  }

  void TearDown() override {
    example_.reset();
    widget_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  bool IsNotificationInMessageCenter() {
    return message_center::MessageCenter::Get()->FindNotificationById("id");
  }

  message_center::NotificationView* notification_view() {
    return example_->notification_view_;
  }
  View* removed_row() { return example_->removed_row_; }

  // Clicks the button that shows the notification again.
  void ClickShowNotification() {
    for (View* child : removed_row()->children()) {
      if (auto* button = AsViewClass<Button>(child)) {
        test::ButtonTestApi(button).NotifyDefaultMouseClick();
        return;
      }
    }
    FAIL() << "No button in the removed row";
  }

 private:
  std::unique_ptr<Widget> widget_;
  std::unique_ptr<NotificationExample> example_;
};

// Blocking the notification removes it from the message center, so the example
// replaces its view, which would otherwise call into the message center for a
// notification that no longer exists. The notification can then be shown
// again.
TEST_F(NotificationExampleTest, RemovesViewWhenNotificationIsBlocked) {
  ASSERT_TRUE(IsNotificationInMessageCenter());
  ASSERT_TRUE(notification_view());
  EXPECT_FALSE(removed_row()->GetVisible());

  // What the notification's "Block all notifications" setting does.
  message_center::MessageCenter::Get()->DisableNotification("id");
  ASSERT_TRUE(base::test::RunUntil([&] { return !notification_view(); }));

  EXPECT_FALSE(IsNotificationInMessageCenter());
  EXPECT_FALSE(notification_view());
  EXPECT_TRUE(removed_row()->GetVisible());

  ClickShowNotification();

  EXPECT_TRUE(IsNotificationInMessageCenter());
  EXPECT_TRUE(notification_view());
  EXPECT_FALSE(removed_row()->GetVisible());
}

}  // namespace views::examples
