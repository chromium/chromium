// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/system_web_apps/apps/chrome_demo_mode_app_delegate.h"

#include "base/check_deref.h"
#include "chrome/browser/ash/login/demo_mode/demo_session.h"
#include "chromeos/ash/components/demo_mode/utils/demo_session_utils.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/services/app_service/public/cpp/app_service.h"

namespace ash {

ChromeDemoModeAppDelegate::ChromeDemoModeAppDelegate(
    apps::AppService* app_service)
    : app_service_(CHECK_DEREF(app_service)) {}

void ChromeDemoModeAppDelegate::LaunchApp(const std::string& app_id) {
  if (ash::demo_mode::IsDeviceInDemoMode()) {
    DemoSession::RecordAppLaunchSource(
        DemoSession::AppLaunchSource::kDemoModeApp);
  }
  app_service_->Launch(app_id, 0, apps::LaunchSource::kFromOtherApp);
}

void ChromeDemoModeAppDelegate::RemoveSplashScreen() {
  DemoSession::Get()->RemoveSplashScreen();
}

}  // namespace ash
