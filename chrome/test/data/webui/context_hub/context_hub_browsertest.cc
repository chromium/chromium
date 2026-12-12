// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_process.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/test/browser_test.h"

class ContextHubBrowserTest : public WebUIMochaBrowserTest {
 protected:
  ContextHubBrowserTest() {
    set_test_loader_host(chrome::kChromeUIContextHubHost);
  }

  void SetUpOnMainThread() override {
    WebUIMochaBrowserTest::SetUpOnMainThread();
    // chrome://context-hub is an internal-only WebUI.
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }
};

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, App) {
  RunTest("context_hub/app_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, AiTaskbox) {
  RunTestWithoutTestLoader("context_hub/ai_taskbox_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, TodoItem) {
  RunTestWithoutTestLoader("context_hub/todo_item_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, Topics) {
  RunTestWithoutTestLoader("context_hub/topics_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, TabGroups) {
  RunTestWithoutTestLoader("context_hub/tab_groups_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, MemoryBanksPaletteSettings) {
  RunTestWithoutTestLoader("context_hub/memory_banks_palette_settings_test.js",
                           "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, MemoryBanksPalette) {
  RunTestWithoutTestLoader("context_hub/memory_banks_palette_test.js",
                           "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, MemoryBanks) {
  RunTestWithoutTestLoader("context_hub/memory_banks_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, ProjectResume) {
  RunTestWithoutTestLoader("context_hub/project_resume_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, RecordReplay) {
  RunTestWithoutTestLoader("context_hub/record_replay_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ContextHubBrowserTest, RecordReplaySidePanel) {
  RunTestWithoutTestLoader("context_hub/record_replay_side_panel_test.js",
                           "mocha.run()");
}
