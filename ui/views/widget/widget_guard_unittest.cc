// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/widget_guard.h"

#include <memory>

#include "base/not_fatal_until.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_not_fatal_until_severity_override.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget.h"

namespace views {

namespace {

using WidgetGuardTest = ViewsTestBase;
using WidgetGuardDeathTest = ViewsTestBase;

TEST_F(WidgetGuardTest, NoCrashIfGuardDeletedFirst) {
  std::unique_ptr<Widget> widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);

  WidgetGuard guard(*widget);
}

TEST_F(WidgetGuardDeathTest, CrashIfWidgetDestroyedFirst) {
  std::unique_ptr<Widget> widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);

  WidgetGuard guard(*widget);

  EXPECT_NOTREACHED_DEATH(widget.reset());
}

TEST_F(WidgetGuardTest, NotFatalUntilDoesNotDangleWhenNonFatal) {
  // TODO(crbug.com/578997426): Update milestone when M165 is reached.
  if (base::internal::ScopedNotFatalUntilSeverityOverride::IsMilestoneReached(
          base::NotFatalUntil::M165)) {
    GTEST_SKIP() << "M165 reached.";
  }

  base::internal::ScopedNotFatalUntilSeverityOverride non_fatal_override(
      base::NotFatalUntil::M165, /*is_fatal=*/false);
  std::unique_ptr<Widget> widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);

  WidgetGuard guard(*widget, base::NotFatalUntil::M165);
  widget.reset();
}

}  // namespace

}  // namespace views
