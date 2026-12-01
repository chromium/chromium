// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_SYSTEM_WEB_APPS_APPS_CHROME_DEMO_MODE_APP_DELEGATE_H_
#define CHROME_BROWSER_ASH_SYSTEM_WEB_APPS_APPS_CHROME_DEMO_MODE_APP_DELEGATE_H_

#include "ash/webui/demo_mode_app_ui/demo_mode_app_delegate.h"
#include "base/memory/raw_ref.h"

namespace apps {
class AppService;
}  // namespace apps

namespace ash {

// Implementation of the DemoModeAppDelegate interface that provides //chrome
// functionality to the Demo Mode App living in //ash.
class ChromeDemoModeAppDelegate : public DemoModeAppDelegate {
 public:
  // `app_service` must not be null, and must outlive `this`. It is the
  // AppService for the user of the Demo Mode App's WebUI, which is destroyed
  // on the Profile shutdown, i.e. after the WebUI and `this` are destroyed.
  explicit ChromeDemoModeAppDelegate(apps::AppService* app_service);
  ChromeDemoModeAppDelegate(const ChromeDemoModeAppDelegate&) = delete;
  ChromeDemoModeAppDelegate& operator=(const ChromeDemoModeAppDelegate&) =
      delete;
  ~ChromeDemoModeAppDelegate() override = default;

  // DemoModeAppDelegate
  void LaunchApp(const std::string& app_id) override;

  // DemoModeAppDelegate
  void RemoveSplashScreen() override;

 private:
  // The AppService for the user of the Demo Mode App. Outlives `this`.
  const raw_ref<apps::AppService> app_service_;
};

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_SYSTEM_WEB_APPS_APPS_CHROME_DEMO_MODE_APP_DELEGATE_H_
