// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include <string>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {
namespace {

constexpr char kExtensionIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kExtensionIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

class AgentFlyoutBubbleControllerBrowserTest : public InProcessBrowserTest {
 protected:
  views::View* anchor() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

  // Waits until the page has rendered and asked to be shown.
  [[nodiscard]] bool WaitForVisible(AgentFlyoutBubbleController& controller) {
    return base::test::RunUntil([&] {
      views::Widget* widget =
          controller.bubble_manager_for_testing()->GetBubbleWidget();
      return widget && widget->IsVisible();
    });
  }

  std::string GetLoadedExtensionId(AgentFlyoutBubbleController& controller) {
    GURL url = controller.bubble_manager_for_testing()
                   ->GetContentsWrapper()
                   ->web_contents()
                   ->GetLastCommittedURL();
    std::string extension_id;
    net::GetValueForKeyInQuery(url, "extension_id", &extension_id);
    return extension_id;
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
};

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest, ShowAndClose) {
  AgentFlyoutBubbleController controller(browser());
  EXPECT_FALSE(controller.IsShowing());

  controller.Show(anchor(), kExtensionIdA);
  EXPECT_TRUE(controller.IsShowing());
  EXPECT_EQ(kExtensionIdA, controller.extension_id());
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_EQ(kExtensionIdA, GetLoadedExtensionId(controller));

  controller.Close();
  EXPECT_FALSE(controller.IsShowing());
}

// The bubble manager caches the WebUI for a while after the bubble closes.
// Reshowing it must not leave the bubble hidden.
IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ReshowWithCachedContents) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(anchor(), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  controller.Close();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !controller.bubble_manager_for_testing()->GetBubbleWidget();
  }));

  controller.Show(anchor(), kExtensionIdA);
  EXPECT_TRUE(controller.bubble_manager_for_testing()
                  ->bubble_using_cached_web_contents());
  EXPECT_TRUE(WaitForVisible(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowingAnotherAgentReplacesFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(anchor(), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  controller.Show(anchor(), kExtensionIdB);
  EXPECT_EQ(kExtensionIdB, controller.extension_id());
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_EQ(kExtensionIdB, GetLoadedExtensionId(controller));
}

}  // namespace
}  // namespace agents
