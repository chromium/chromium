// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "content/public/test/browser_test.h"

namespace {

class AgentsFlyoutMochaTest : public WebUIMochaBrowserTest {
 protected:
  AgentsFlyoutMochaTest() {
    set_test_loader_host(chrome::kChromeUIAgentsFlyoutHost);
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
};

IN_PROC_BROWSER_TEST_F(AgentsFlyoutMochaTest, App) {
  RunTest("agents_flyout/agents_flyout_test.js", "mocha.run()");
}

}  // namespace
