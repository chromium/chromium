// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/scoped_widget.h"

#include <optional>

#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget.h"

namespace views {

class ScopedWidgetTest : public ViewsTestBase {
 protected:
  static ScopedWidget::AdoptPassKey AdoptPassKey() { return {}; }
};

TEST_F(ScopedWidgetTest, CoreLifecycleAndAutoReap) {
  std::optional<Widget::ClosedReason> reason;
  ScopedWidget widget = ScopedWidget::AdoptWithUnownedDelegate(
      AdoptPassKey(), CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET),
      base::BindLambdaForTesting([&](Widget::ClosedReason r) { reason = r; }));

  widget->CloseWithReason(Widget::ClosedReason::kCancelButtonClicked);
  EXPECT_EQ(reason, Widget::ClosedReason::kCancelButtonClicked);
  EXPECT_EQ(widget, nullptr);
}

}  // namespace views
