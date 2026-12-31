// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/wm/scoped_decoration_hider.h"

#include <memory>
#include <optional>
#include <utility>

#include "ash/public/cpp/window_properties.h"
#include "ash/shell.h"
#include "ash/test/ash_test_base.h"
#include "chromeos/ui/base/app_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/test/mock_window_observer.h"
#include "ui/aura/window.h"
#include "ui/compositor/layer.h"
#include "ui/decoration/decoration.h"
#include "ui/wm/core/decoration_controller.h"

namespace ash {

using ScopedDecorationHiderTest = AshTestBase;

// Tests that the decoration is hidden until all the hiders are destroyed.
TEST_F(ScopedDecorationHiderTest, HideDecoration) {
  auto window =
      CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP, {200, 300});
  auto* decoration =
      Shell::Get()->decoration_controller()->GetDecorationForWindow(
          window.get());
  ASSERT_TRUE(decoration);
  EXPECT_TRUE(decoration->layer()->GetTargetVisibility());

  auto hider1 = std::make_unique<ScopedDecorationHider>(window.get());
  EXPECT_FALSE(decoration->layer()->GetTargetVisibility());

  auto hider2 = std::make_unique<ScopedDecorationHider>(window.get());
  EXPECT_FALSE(decoration->layer()->GetTargetVisibility());

  hider1.reset();
  EXPECT_FALSE(decoration->layer()->GetTargetVisibility());

  hider2.reset();
  EXPECT_TRUE(decoration->layer()->GetTargetVisibility());
}

// Tests move construction and move assignment of `ScopedDecorationHider`.
TEST_F(ScopedDecorationHiderTest, Move) {
  auto window1 =
      CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP, {200, 300});
  auto window2 = CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP,
                                         {250, 0, 200, 300});
  auto* decoration_controller = Shell::Get()->decoration_controller();
  auto* decoration1 =
      decoration_controller->GetDecorationForWindow(window1.get());
  auto* decoration2 =
      decoration_controller->GetDecorationForWindow(window2.get());
  ASSERT_TRUE(decoration1);
  ASSERT_TRUE(decoration2);

  {
    ScopedDecorationHider hider1(window1.get());
    EXPECT_FALSE(decoration1->layer()->GetTargetVisibility());

    ScopedDecorationHider moved_hider(std::move(hider1));
    EXPECT_FALSE(decoration1->layer()->GetTargetVisibility());

    // Move-assigning onto `moved_hider` unhides `window1` and keeps `window2`
    // hidden until `moved_hider` goes out of scope.
    moved_hider = ScopedDecorationHider(window2.get());
    EXPECT_TRUE(decoration1->layer()->GetTargetVisibility());
    EXPECT_FALSE(decoration2->layer()->GetTargetVisibility());
  }
  EXPECT_TRUE(decoration2->layer()->GetTargetVisibility());
}

// Tests that the hider can outlive the window or be destroyed during
// `OnWindowDestroying`.
TEST_F(ScopedDecorationHiderTest, WindowDestroyedFirst) {
  auto window1 =
      CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP, {200, 300});
  auto hider = std::make_unique<ScopedDecorationHider>(window1.get());
  window1.reset();
  hider.reset();

  auto window2 =
      CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP, {200, 300});
  std::optional<ScopedDecorationHider> hider2(std::in_place, window2.get());
  aura::test::NiceMockWindowObserver observer(window2.get());
  EXPECT_CALL(observer, OnWindowPropertyChanged).Times(testing::AnyNumber());
  EXPECT_CALL(observer,
              OnWindowPropertyChanged(window2.get(), kDecorationHiderCountKey,
                                      testing::_))
      .Times(0);
  EXPECT_CALL(observer, OnWindowDestroying(window2.get())).WillOnce([&]() {
    hider2.reset();
  });
  window2.reset();
}

}  // namespace ash
