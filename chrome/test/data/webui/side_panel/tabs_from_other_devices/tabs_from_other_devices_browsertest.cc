// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "content/public/test/browser_test.h"

class SidePanelTabsFromOtherDevicesTest : public WebUIMochaBrowserTest {
 protected:
  SidePanelTabsFromOtherDevicesTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kTabsFromOtherDevicesSidePanel);
    set_test_loader_host(chrome::kChromeUITabsFromOtherDevicesSidePanelHost);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SidePanelTabsFromOtherDevicesTest, App) {
  RunTest(
      "side_panel/tabs_from_other_devices/tabs_from_other_devices_app_test.js",
      "mocha.run()");
}
