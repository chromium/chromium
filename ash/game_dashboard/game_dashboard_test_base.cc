// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/game_dashboard/game_dashboard_test_base.h"

#include "ash/constants/ash_features.h"
#include "ash/game_dashboard/game_dashboard_controller.h"
#include "ash/game_dashboard/test_game_dashboard_delegate.h"
#include "ash/public/cpp/window_properties.h"
#include "base/check_deref.h"
#include "base/strings/stringprintf.h"
#include "chromeos/ui/base/app_types.h"
#include "chromeos/ui/base/window_properties.h"
#include "chromeos/ui/wm/window_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/test/mock_window_observer.h"
#include "ui/aura/window.h"

namespace ash {

using chromeos::AppType;

GameDashboardTestBase::GameDashboardTestBase()
    : AshTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
  scoped_feature_list_.InitWithFeatures(
      {features::kFeatureManagementGameDashboardRecordGame}, {});
}

void GameDashboardTestBase::SetUp() {
  AshTestBase::SetUp();
  UpdateDisplay(base::StringPrintf("%d+%d-%dx%d", kScreenBounds.x(),
                                   kScreenBounds.y(), kScreenBounds.width(),
                                   kScreenBounds.height()));
}

void GameDashboardTestBase::AdvanceClock(base::TimeDelta delta) {
  task_environment()->AdvanceClock(delta);
  // Run timers that became due at the advanced mock time without moving past
  // the long recording intervals used by callers.
  task_environment()->FastForwardBy(base::TimeDelta());
}

bool GameDashboardTestBase::IsControllerObservingWindow(
    aura::Window* window) const {
  return GameDashboardController::Get()->window_observations_.IsObservingSource(
      window);
}

TestGameDashboardDelegate& GameDashboardTestBase::GetGameDashboardDelegate() {
  return CHECK_DEREF(static_cast<TestGameDashboardDelegate*>(
      GameDashboardController::Get()->delegate_.get()));
}

std::unique_ptr<aura::Window> GameDashboardTestBase::CreateAppWindow(
    const std::string& app_id,
    AppType app_type,
    const gfx::Rect& bounds_in_screen) {
  std::unique_ptr<aura::Window> window =
      CreateWindowWithAppType(app_type, bounds_in_screen);
  EXPECT_TRUE(IsControllerObservingWindow(window.get()));
  aura::test::NiceMockWindowObserver observer(window.get());
  EXPECT_CALL(observer, OnWindowPropertyChanged).Times(testing::AnyNumber());
  EXPECT_CALL(observer, OnWindowPropertyChanged(
                            window.get(), chromeos::kIsGameKey, testing::_))
      .Times(testing::AtLeast(1));
  window->SetProperty(kAppIDKey, app_id);
  return window;
}

}  // namespace ash
