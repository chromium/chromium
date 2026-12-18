// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include <string>
#include <utility>
#include <vector>

#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension_id.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {
namespace {

constexpr char kExtensionIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kExtensionIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

GURL GetAllAgentsFlyoutUrl() {
  return GURL(base::StrCat({content::kChromeUIScheme, "://",
                            chrome::kChromeUIAgentsFlyoutHost, "/"}));
}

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

  views::Widget* GetBubbleWidget(AgentFlyoutBubbleController& controller) {
    return controller.bubble_manager_for_testing()->GetBubbleWidget();
  }

  GURL GetLoadedUrl(AgentFlyoutBubbleController& controller) {
    return controller.bubble_manager_for_testing()
        ->GetContentsWrapper()
        ->web_contents()
        ->GetLastCommittedURL();
  }

  std::string GetLoadedExtensionId(AgentFlyoutBubbleController& controller) {
    std::string extension_id;
    net::GetValueForKeyInQuery(GetLoadedUrl(controller), "extension_id",
                               &extension_id);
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
  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdA)));
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_EQ(kExtensionIdA, GetLoadedExtensionId(controller));
  views::BubbleDialogDelegate* bubble_delegate =
      GetBubbleWidget(controller)->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);
  EXPECT_EQ(views::BubbleBorder::TOP_RIGHT, bubble_delegate->arrow());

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
  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdB)));
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_EQ(kExtensionIdB, GetLoadedExtensionId(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllLoadsUrlWithoutExtensionId) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(anchor());
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(GetAllAgentsFlyoutUrl(), GetLoadedUrl(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       IsNotShowingForAllAgentsBeforeShow) {
  AgentFlyoutBubbleController controller(browser());

  EXPECT_FALSE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllIsShowingForAllAgents) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(anchor());

  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllIsNotShowingForSingleAgent) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(anchor());
  ASSERT_TRUE(controller.IsShowing());

  EXPECT_FALSE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdA)));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowingAllAgentsReplacesSingleAgentFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(anchor(), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  controller.ShowAll(anchor());
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(GetAllAgentsFlyoutUrl(), GetLoadedUrl(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowingSingleAgentReplacesAllAgentsFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(anchor());
  ASSERT_TRUE(WaitForVisible(controller));

  controller.Show(anchor(), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(kExtensionIdA, GetLoadedExtensionId(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       AllAgentsFlyoutClosedByDeactivationIsRecentlyClosed) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(anchor());
  ASSERT_TRUE(WaitForVisible(controller));

  GetBubbleWidget(controller)
      ->CloseWithReason(views::Widget::ClosedReason::kLostFocus);

  EXPECT_TRUE(controller.WasRecentlyClosedByDeactivation(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(
    AgentFlyoutBubbleControllerBrowserTest,
    AllAgentsFlyoutClosedByDeactivationIsNotRecentlyClosedForAgent) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(anchor());
  ASSERT_TRUE(WaitForVisible(controller));

  GetBubbleWidget(controller)
      ->CloseWithReason(views::Widget::ClosedReason::kLostFocus);

  EXPECT_FALSE(controller.WasRecentlyClosedByDeactivation(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdA)));
}

// Records the flyout actions that AgentService reports.
class FlyoutActionRecorder : public AgentService::Observer {
 public:
  // AgentService::Observer:
  void OnAgentsChanged() override {}
  void OnFlyoutAction(const extensions::ExtensionId& extension_id,
                      const AgentService::FlyoutAction& action) override {
    extension_ids.push_back(extension_id);
    actions.push_back(action);
  }

  std::vector<extensions::ExtensionId> extension_ids;
  std::vector<AgentService::FlyoutAction> actions;
};

// Clicking a conversation in the flyout reports it to the agent, and closes
// the flyout through its embedder.
IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       OpenConversationReportsConversationAndClosesFlyout) {
  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdA);
  agents.back().title = u"Test Agent";
  Agent::Conversation conversation;
  conversation.id = "conversation";
  conversation.title = u"Conversation";
  agents.back().conversations.push_back(std::move(conversation));
  service->SetAgentsForTesting(std::move(agents));
  FlyoutActionRecorder recorder;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &recorder);
  observation.Observe(service);

  AgentFlyoutBubbleController controller(browser());
  controller.Show(anchor(), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  ASSERT_TRUE(
      content::ExecJs(controller.bubble_manager_for_testing()
                          ->GetContentsWrapper()
                          ->web_contents(),
                      "document.querySelector('agents-flyout-app').shadowRoot"
                      ".querySelector('.conversation').click();"));
  ASSERT_TRUE(base::test::RunUntil([&] { return !recorder.actions.empty(); }));
  ASSERT_EQ(1u, recorder.actions.size());
  EXPECT_EQ(kExtensionIdA, recorder.extension_ids[0]);
  EXPECT_EQ(AgentService::FlyoutAction::Type::kOpenConversation,
            recorder.actions[0].type);
  EXPECT_EQ("conversation", recorder.actions[0].id);

  EXPECT_TRUE(base::test::RunUntil([&] { return !controller.IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowEmptyStateForSingleAgent) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(anchor(), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  content::WebContents* web_contents = controller.bubble_manager_for_testing()
                                           ->GetContentsWrapper()
                                           ->web_contents();
  EXPECT_EQ(true, content::EvalJs(
                      web_contents,
                      "!!document.querySelector('agents-flyout-app').shadowRoot"
                      ".querySelector('#emptyState')"));
  EXPECT_EQ(
      false,
      content::EvalJs(web_contents,
                      "!!document.querySelector('agents-flyout-app').shadowRoot"
                      ".querySelector('#conversations')"));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowEmptyStateForAllAgents) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(anchor());
  ASSERT_TRUE(WaitForVisible(controller));

  content::WebContents* web_contents = controller.bubble_manager_for_testing()
                                           ->GetContentsWrapper()
                                           ->web_contents();
  EXPECT_EQ(true, content::EvalJs(
                      web_contents,
                      "!!document.querySelector('agents-flyout-app').shadowRoot"
                      ".querySelector('#emptyState')"));
  EXPECT_EQ(
      false,
      content::EvalJs(web_contents,
                      "!!document.querySelector('agents-flyout-app').shadowRoot"
                      ".querySelector('#conversations')"));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ActivatingShowCanActivate) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(anchor(), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_TRUE(GetBubbleWidget(controller)->CanActivate());
}

}  // namespace
}  // namespace agents
