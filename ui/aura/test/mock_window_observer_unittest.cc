// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/aura/test/mock_window_observer.h"

#include <memory>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/test/aura_test_base.h"
#include "ui/aura/test/test_windows.h"
#include "ui/aura/window.h"
#include "ui/compositor/property_change_reason.h"
#include "ui/gfx/geometry/rect.h"

namespace aura::test {
namespace {

using ::testing::_;
using ::testing::InSequence;
using ::testing::StrictMock;

using MockWindowObserverTest = AuraTestBase;

TEST_F(MockWindowObserverTest, ObservesWindowNotifications) {
  std::unique_ptr<Window> window =
      CreateTestWindow({.parent = root_window(), .bounds = {10, 20, 30, 40}});

  StrictMock<MockWindowObserver> observer(window.get());
  EXPECT_TRUE(observer.IsObserving());

  const gfx::Rect old_bounds(10, 20, 30, 40);
  const gfx::Rect new_bounds(15, 25, 35, 45);
  EXPECT_CALL(observer, OnWindowBoundsChanged(
                            window.get(), old_bounds, new_bounds,
                            ui::PropertyChangeReason::NOT_FROM_ANIMATION));
  window->SetBounds(new_bounds);

  observer.Reset();
  EXPECT_FALSE(observer.IsObserving());
  window->SetBounds(old_bounds);
}

TEST_F(MockWindowObserverTest, DestructionExpectationsAndAutoReset) {
  std::unique_ptr<Window> window =
      CreateTestWindow({.parent = root_window(), .bounds = {10, 20, 30, 40}});

  NiceMockWindowObserver observer(window.get());
  Window* window_ptr = window.get();

  {
    InSequence sequence;
    EXPECT_CALL(observer, OnWindowDestroying(window_ptr)).WillOnce([&]() {
      EXPECT_TRUE(observer.IsObserving());
    });
    EXPECT_CALL(observer, OnWindowDestroyed(window_ptr)).WillOnce([&]() {
      EXPECT_FALSE(observer.IsObserving());
    });
  }

  window.reset();
  EXPECT_FALSE(observer.IsObserving());
}

TEST_F(MockWindowObserverTest, ObserverDestroyedBeforeWindow) {
  std::unique_ptr<Window> window =
      CreateTestWindow({.parent = root_window(), .bounds = {10, 20, 30, 40}});

  {
    StrictMock<MockWindowObserver> observer;
    observer.Observe(window.get());
    EXPECT_TRUE(window->HasObserver(&observer));
  }

  EXPECT_NO_FATAL_FAILURE(window.reset());
}

}  // namespace
}  // namespace aura::test
