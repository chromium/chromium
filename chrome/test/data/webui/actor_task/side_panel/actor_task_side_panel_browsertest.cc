// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "content/public/test/browser_test.h"

namespace {

class ActorTaskSidePanelMochaTest : public WebUIMochaBrowserTest {
 protected:
  ActorTaskSidePanelMochaTest() {
    feature_list_.InitAndEnableFeature(features::kActorTaskUi);
    set_test_loader_host(chrome::kChromeUIActorTaskSidePanelHost);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelMochaTest, App) {
  RunTest("actor_task/side_panel/app_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelMochaTest, PromptCard) {
  RunTest("actor_task/side_panel/prompt_card_test.js", "mocha.run()");
}

}  // namespace
