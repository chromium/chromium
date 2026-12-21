// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/command_line.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/actor/core/actor_features.h"
#include "components/prefs/pref_service.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/test/browser_test.h"
#include "ui/accessibility/accessibility_switches.h"

class ActorInternalsTasksViewerBrowserTest : public WebUIMochaBrowserTest {
 protected:
  ActorInternalsTasksViewerBrowserTest() {
    set_test_loader_host(chrome::kChromeUIActorInternalsHost);
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{actor::kActorTaskViewerDebugUI,
                              features::kGlicActor},
        /*disabled_features=*/{});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIMochaBrowserTest::SetUpCommandLine(command_line);
    // Enable renderer accessibility so Blink's chrome:// accessibility DCHECKs
    // (such as prohibited accessible names) run in CQ.
    command_line->AppendSwitch(switches::kForceRendererAccessibility);
  }

  void SetUpOnMainThread() override {
    WebUIMochaBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorInternalsTasksViewerBrowserTest, App) {
  RunTest("actor_internals/tasks_viewer/tasks_viewer_app_test.js",
          "runMochaSuite('ActorTaskViewerAppTest')");
}
