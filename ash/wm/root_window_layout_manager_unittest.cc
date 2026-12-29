// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/public/cpp/shell_window_ids.h"
#include "ash/shell.h"
#include "ash/test/ash_test_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/test/mock_window_observer.h"
#include "ui/aura/test/test_windows.h"

namespace ash {

using RootWindowLayoutManagerTest = AshTestBase;

TEST_F(RootWindowLayoutManagerTest, DeleteChildDuringResize) {
  aura::Window* parent = Shell::GetPrimaryRootWindow()->GetChildById(
      kShellWindowId_WallpaperContainer);
  aura::Window* w1 =
      aura::test::CreateTestWindow(
          {.parent = parent, .bounds = {100, 100}, .window_id = 1})
          .release();
  aura::Window* w2 =
      aura::test::CreateTestWindow(
          {.parent = parent, .bounds = {100, 100}, .window_id = 2})
          .release();
  aura::test::NiceMockWindowObserver observer(w2);
  EXPECT_CALL(observer, OnWindowBoundsChanged).WillOnce([&]() {
    // Only the first bounds change matters.
    observer.Reset();
    delete w1;
  });
  UpdateDisplay("600x500");
}

}  // namespace ash
