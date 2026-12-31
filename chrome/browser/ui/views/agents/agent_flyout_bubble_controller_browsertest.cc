// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_view_host.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/extensions/extension_popup.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_utils.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace agents {
namespace {

constexpr char kExtensionIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kExtensionIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestAnchorElementId);

std::unique_ptr<ui::test::TestElement> CreateTestAnchorElement(
    views::Widget* widget,
    const gfx::Rect& bounds) {
  auto element = std::make_unique<ui::test::TestElement>(
      kTestAnchorElementId,
      views::ElementTrackerViews::GetContextForWidget(widget));
  element->SetNativeView(widget->GetNativeView());
  element->SetScreenBounds(bounds);
  element->Show();
  return element;
}

GURL GetAllAgentsFlyoutUrl() {
  return GURL(base::StrCat({content::kChromeUIScheme, "://",
                            chrome::kChromeUIAgentsFlyoutHost, "/"}));
}

class AgentFlyoutBubbleControllerBrowserTest : public InProcessBrowserTest {
 protected:
  views::View* anchor() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

  // Waits until the page has rendered and asked to be shown. Returns false
  // right away if the flyout closes first.
  [[nodiscard]] bool WaitForVisible(AgentFlyoutBubbleController& controller) {
    return base::test::RunUntil([&] {
             return !controller.IsShowing() || IsVisible(controller);
           }) &&
           IsVisible(controller);
  }

  bool IsVisible(AgentFlyoutBubbleController& controller) {
    views::Widget* widget = GetBubbleWidget(controller);
    return widget && widget->IsVisible();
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

  void SetFlyoutContent(prefs::FlyoutContent content) {
    browser()->GetProfile()->GetPrefs()->SetInteger(prefs::kAgentsFlyoutContent,
                                                    static_cast<int>(content));
  }

  // Loads an extension whose action has a popup if `with_popup` is true.
  scoped_refptr<const extensions::Extension> LoadAgentExtension(
      bool with_popup) {
    extensions::TestExtensionDir& test_extension_dir =
        *test_extension_dirs_.emplace_back(
            std::make_unique<extensions::TestExtensionDir>());
    test_extension_dir.WriteManifest(with_popup ? R"({
                       "name": "Test Agent",
                       "manifest_version": 3,
                       "version": "0.1",
                       "action": { "default_popup": "popup.html" }
                     })"
                                                : R"({
                       "name": "Test Agent",
                       "manifest_version": 3,
                       "version": "0.1",
                       "action": {}
                     })");
    test_extension_dir.WriteFile(FILE_PATH_LITERAL("popup.html"),
                                 "<html>Agent popup</html>");
    return extensions::ChromeTestExtensionLoader(browser()->GetProfile())
        .LoadExtension(test_extension_dir.UnpackedPath());
  }

  std::string GetLoadedExtensionId(AgentFlyoutBubbleController& controller) {
    std::string extension_id;
    net::GetValueForKeyInQuery(GetLoadedUrl(controller), "extension_id",
                               &extension_id);
    return extension_id;
  }

  std::vector<std::unique_ptr<extensions::TestExtensionDir>>
      test_extension_dirs_;

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
};

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest, ShowAndClose) {
  AgentFlyoutBubbleController controller(browser());
  EXPECT_FALSE(controller.IsShowing());

  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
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
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  controller.Close();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !controller.bubble_manager_for_testing()->GetBubbleWidget();
  }));

  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  EXPECT_TRUE(controller.bubble_manager_for_testing()
                  ->bubble_using_cached_web_contents());
  EXPECT_TRUE(WaitForVisible(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowingAnotherAgentReplacesFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdB);
  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdB)));
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_EQ(kExtensionIdB, GetLoadedExtensionId(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllLoadsUrlWithoutExtensionId) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(views::BubbleAnchor(anchor()));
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
  controller.ShowAll(views::BubbleAnchor(anchor()));

  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllIsNotShowingForSingleAgent) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(views::BubbleAnchor(anchor()));
  ASSERT_TRUE(controller.IsShowing());

  EXPECT_FALSE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdA)));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowingAllAgentsReplacesSingleAgentFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  controller.ShowAll(views::BubbleAnchor(anchor()));
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(GetAllAgentsFlyoutUrl(), GetLoadedUrl(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowingSingleAgentReplacesAllAgentsFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(views::BubbleAnchor(anchor()));
  ASSERT_TRUE(WaitForVisible(controller));

  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(kExtensionIdA, GetLoadedExtensionId(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       AllAgentsFlyoutClosedByDeactivationIsRecentlyClosed) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(views::BubbleAnchor(anchor()));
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
  controller.ShowAll(views::BubbleAnchor(anchor()));
  ASSERT_TRUE(WaitForVisible(controller));

  GetBubbleWidget(controller)
      ->CloseWithReason(views::Widget::ClosedReason::kLostFocus);

  EXPECT_FALSE(controller.WasRecentlyClosedByDeactivation(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdA)));
}

// Records delivered notification clicks dispatched by AgentNotificationManager.
class NotificationClickRecorder : public AgentNotificationManager::Observer {
 public:
  void OnNotificationClicked(const extensions::ExtensionId& extension_id,
                             const std::string& notification_id) override {
    clicked.emplace_back(extension_id, notification_id);
  }

  std::vector<std::pair<extensions::ExtensionId, std::string>> clicked;
};

// Clicking a notification in the flyout reports it to the agent, and closes
// the flyout through its embedder.
IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ClickNotificationReportsClickAndClosesFlyout) {
  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdA);
  agents.back().title = u"Test Agent";
  service->SetAgentsForTesting(std::move(agents));

  AgentNotificationManager* manager = service->GetNotificationManager();
  ASSERT_NE(nullptr, manager);
  AgentNotificationContent content;
  content.id = "notification";
  content.title = u"Notification";
  ASSERT_TRUE(manager->Deliver(kExtensionIdA, std::move(content)).has_value());

  NotificationClickRecorder recorder;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&recorder);
  observation.Observe(manager);

  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  ASSERT_TRUE(
      content::ExecJs(controller.bubble_manager_for_testing()
                          ->GetContentsWrapper()
                          ->web_contents(),
                      "document.querySelector('agents-flyout-app').shadowRoot"
                      ".querySelector('.conversation').click();"));
  ASSERT_TRUE(base::test::RunUntil([&] { return !recorder.clicked.empty(); }));
  ASSERT_EQ(1u, recorder.clicked.size());
  EXPECT_EQ(kExtensionIdA, recorder.clicked[0].first);
  EXPECT_EQ("notification", recorder.clicked[0].second);

  EXPECT_TRUE(base::test::RunUntil([&] { return !controller.IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowEmptyStateForSingleAgent) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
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
  controller.ShowAll(views::BubbleAnchor(anchor()));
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
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_TRUE(GetBubbleWidget(controller)->CanActivate());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       AgentContentShowsExtensionPopup) {
  scoped_refptr<const extensions::Extension> extension =
      LoadAgentExtension(/*with_popup=*/true);
  ASSERT_TRUE(extension);
  SetFlyoutContent(prefs::FlyoutContent::kAgent);

  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), extension->id());

  ASSERT_TRUE(ExtensionPopup::last_popup_for_testing());
  EXPECT_EQ(extension->id(),
            ExtensionPopup::last_popup_for_testing()->host()->extension_id());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       AgentContentWithoutPopupFallsBackToWebUI) {
  scoped_refptr<const extensions::Extension> extension =
      LoadAgentExtension(/*with_popup=*/false);
  ASSERT_TRUE(extension);
  SetFlyoutContent(prefs::FlyoutContent::kAgent);

  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), extension->id());
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(extension->id(), GetLoadedExtensionId(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ChromeContentShowsWebUI) {
  scoped_refptr<const extensions::Extension> extension =
      LoadAgentExtension(/*with_popup=*/true);
  ASSERT_TRUE(extension);
  SetFlyoutContent(prefs::FlyoutContent::kChrome);

  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), extension->id());
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(extension->id(), GetLoadedExtensionId(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       AgentContentShowsWebUIForAllAgents) {
  ASSERT_TRUE(LoadAgentExtension(/*with_popup=*/true));
  SetFlyoutContent(prefs::FlyoutContent::kAgent);

  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(views::BubbleAnchor(anchor()));
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(GetAllAgentsFlyoutUrl(), GetLoadedUrl(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ChangingFlyoutContentClosesFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);
  ASSERT_TRUE(WaitForVisible(controller));

  SetFlyoutContent(prefs::FlyoutContent::kAgent);

  EXPECT_FALSE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowingAnotherAgentDestroysPreviousExtensionPopup) {
  scoped_refptr<const extensions::Extension> extension_a =
      LoadAgentExtension(/*with_popup=*/true);
  ASSERT_TRUE(extension_a);
  scoped_refptr<const extensions::Extension> extension_b =
      LoadAgentExtension(/*with_popup=*/true);
  ASSERT_TRUE(extension_b);
  SetFlyoutContent(prefs::FlyoutContent::kAgent);
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), extension_a->id());
  ASSERT_TRUE(ExtensionPopup::last_popup_for_testing());
  base::WeakPtr<views::Widget> popup_a_widget =
      ExtensionPopup::last_popup_for_testing()->GetWidget()->GetWeakPtr();

  controller.Show(views::BubbleAnchor(anchor()), extension_b->id());

  EXPECT_TRUE(base::test::RunUntil([&] { return !popup_a_widget; }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllWithTrackedElementAnchor) {
  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 60, toolbar_bounds.y() + 8,
                              96, 34);
  auto element = CreateTestAnchorElement(anchor()->GetWidget(), anchor_rect);
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(views::BubbleAnchor(element.get()));
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
  EXPECT_EQ(GetAllAgentsFlyoutUrl(), GetLoadedUrl(controller));
  views::BubbleDialogDelegate* bubble =
      GetBubbleWidget(controller)->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble);
  EXPECT_EQ(element.get(), bubble->GetAnchor().GetIfElement());
  EXPECT_EQ(anchor_rect, bubble->GetAnchorRect());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       TrackedElementAnchorShowsAndPromotesExtensionPopup) {
  scoped_refptr<const extensions::Extension> extension =
      LoadAgentExtension(/*with_popup=*/true);
  ASSERT_TRUE(extension);
  SetFlyoutContent(prefs::FlyoutContent::kAgent);

  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 80, toolbar_bounds.y() + 8,
                              34, 34);
  auto element = CreateTestAnchorElement(anchor()->GetWidget(), anchor_rect);
  AgentFlyoutBubbleController controller(browser());
  controller.ShowForHover(views::BubbleAnchor(element.get()), extension->id());
  ExtensionPopup* popup = ExtensionPopup::last_popup_for_testing();
  ASSERT_TRUE(popup);
  EXPECT_EQ(extension->id(), popup->host()->extension_id());
  EXPECT_EQ(element.get(), popup->GetAnchor().GetIfElement());
  EXPECT_EQ(anchor_rect, popup->GetAnchorRect());
  EXPECT_FALSE(popup->CanActivate());
  EXPECT_TRUE(controller.is_showing_for_hover());

  controller.Show(views::BubbleAnchor(element.get()), extension->id());
  EXPECT_EQ(popup, ExtensionPopup::last_popup_for_testing());
  EXPECT_TRUE(popup->CanActivate());
  EXPECT_FALSE(controller.is_showing_for_hover());
}

class TestEntryPointActionObserver : public AgentService::Observer {
 public:
  void OnAgentsChanged() override {}
  void OnEntryPointAction(
      const extensions::ExtensionId& extension_id,
      const AgentService::EntryPointAction& action) override {
    actions_.emplace_back(extension_id, action);
  }

  const std::vector<
      std::pair<extensions::ExtensionId, AgentService::EntryPointAction>>&
  actions() const {
    return actions_;
  }

 private:
  std::vector<
      std::pair<extensions::ExtensionId, AgentService::EntryPointAction>>
      actions_;
};

class AgentPartnerFlyoutBrowserTest
    : public AgentFlyoutBubbleControllerBrowserTest {
 protected:
  scoped_refptr<const extensions::Extension> LoadPartnerFlyoutExtension(
      const std::string& name) {
    extensions::TestExtensionDir& test_dir = *test_extension_dirs_.emplace_back(
        std::make_unique<extensions::TestExtensionDir>());
    test_dir.WriteManifest(base::StringPrintf(R"({
      "name": "%s",
      "manifest_version": 3,
      "version": "0.1",
      "agent": { "default_flyout": "flyout.html" }
    })",
                                              name.c_str()));
    test_dir.WriteFile(FILE_PATH_LITERAL("flyout.html"),
                       "<html>Default flyout</html>");
    test_dir.WriteFile(FILE_PATH_LITERAL("flyout2.html"),
                       "<html>Updated flyout</html>");
    return extensions::ChromeTestExtensionLoader(browser()->GetProfile())
        .LoadExtension(test_dir.UnpackedPath());
  }

  AgentToolbarButton* FindToolbarButton(
      AgentToolbarButtonsContainer* container,
      const extensions::ExtensionId& extension_id) {
    for (views::View* child : container->children()) {
      if (auto* button = views::AsViewClass<AgentToolbarButton>(child);
          button && button->extension_id() == extension_id) {
        return button;
      }
    }
    return nullptr;
  }

 private:
  base::test::ScopedFeatureList api_agent_feature_{
      extensions_features::kApiAgent};
};

IN_PROC_BROWSER_TEST_F(AgentPartnerFlyoutBrowserTest,
                       DefaultFlyoutManifestShowsExtensionPopup) {
  scoped_refptr<const extensions::Extension> extension =
      LoadPartnerFlyoutExtension("Partner Flyout Agent");
  ASSERT_TRUE(extension);

  // Partner default_flyout shows as an ExtensionPopup even under default
  // FlyoutContent::kChrome pref.
  SetFlyoutContent(prefs::FlyoutContent::kChrome);
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), extension->id());

  ASSERT_TRUE(ExtensionPopup::last_popup_for_testing());
  EXPECT_EQ(extension->id(),
            ExtensionPopup::last_popup_for_testing()->host()->extension_id());
  EXPECT_EQ(extension->GetResourceURL("flyout.html"),
            ExtensionPopup::last_popup_for_testing()->host()->initial_url());
}

IN_PROC_BROWSER_TEST_F(AgentPartnerFlyoutBrowserTest,
                       SetFlyoutOverrideReplacesAndDisablesFlyout) {
  scoped_refptr<const extensions::Extension> extension =
      LoadPartnerFlyoutExtension("Dynamic Flyout Agent");
  ASSERT_TRUE(extension);

  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, service);
  ASSERT_TRUE(service->SetFlyoutUrl(extension->id(),
                                    extension->GetResourceURL("flyout2.html")));

  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), extension->id());
  ASSERT_TRUE(ExtensionPopup::last_popup_for_testing());
  EXPECT_EQ(extension->GetResourceURL("flyout2.html"),
            ExtensionPopup::last_popup_for_testing()->host()->initial_url());
  controller.Close();

  // Clearing flyout_url disables the flyout so Show() does not open a bubble.
  ASSERT_TRUE(service->SetFlyoutUrl(extension->id(), GURL()));
  controller.Show(views::BubbleAnchor(anchor()), extension->id());
  EXPECT_FALSE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentPartnerFlyoutBrowserTest,
                       RejectsCrossExtensionFlyoutUrl) {
  scoped_refptr<const extensions::Extension> extension_a =
      LoadPartnerFlyoutExtension("Partner Flyout A");
  scoped_refptr<const extensions::Extension> extension_b =
      LoadPartnerFlyoutExtension("Partner Flyout B");
  ASSERT_TRUE(extension_a);
  ASSERT_TRUE(extension_b);

  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, service);
  const GURL other_url = extension_b->GetResourceURL("flyout.html");
  EXPECT_FALSE(service->SetFlyoutUrl(extension_a->id(), other_url));

  // Even if `Agent::flyout_url` holds another extension's URL directly,
  // `ShowExtensionPopupForUrl` refuses to host it as an `ExtensionPopup`.
  Agent agent(extension_a->id());
  agent.title = u"Partner Flyout A";
  agent.flyout_url = other_url;
  service->SetAgentsForTesting({std::move(agent)});

  SetFlyoutContent(prefs::FlyoutContent::kChrome);
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), extension_a->id());
  EXPECT_EQ(nullptr, ExtensionPopup::last_popup_for_testing());
}

IN_PROC_BROWSER_TEST_F(AgentPartnerFlyoutBrowserTest,
                       UpdateFromAgentClosesFlyoutAndSuppressesDismissClick) {
  scoped_refptr<const extensions::Extension> extension_a =
      LoadPartnerFlyoutExtension("Container Flyout A");
  scoped_refptr<const extensions::Extension> extension_b =
      LoadPartnerFlyoutExtension("Container Flyout B");
  ASSERT_TRUE(extension_a);
  ASSERT_TRUE(extension_b);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  AgentToolbarButtonsContainer* container =
      browser_view->toolbar()->agent_buttons_container_for_testing();
  ASSERT_TRUE(container);
  views::test::RunScheduledLayout(browser_view);

  AgentToolbarButton* button_a =
      FindToolbarButton(container, extension_a->id());
  ASSERT_TRUE(button_a);

  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, service);

  AgentFlyoutBubbleController& flyout = container->flyout_for_testing();
  flyout.Show(views::BubbleAnchor(button_a), extension_a->id());
  ASSERT_TRUE(flyout.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(extension_a->id())));

  // Updating an unrelated agent's flyout leaves extension A's flyout open.
  ASSERT_TRUE(service->SetFlyoutUrl(
      extension_b->id(), extension_b->GetResourceURL("flyout2.html")));
  EXPECT_TRUE(flyout.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(extension_a->id())));

  // Updating extension A's flyout URL routes through UpdateFromAgent() ->
  // CloseFlyoutForAgent() and closes the open flyout.
  ASSERT_TRUE(service->SetFlyoutUrl(
      extension_a->id(), extension_a->GetResourceURL("flyout2.html")));
  EXPECT_FALSE(flyout.IsShowing());

  // Re-open the persistent flyout, press the button, disable the flyout
  // between press and release, and release: the dismissal must not turn into a
  // `kClick` entry-point action.
  flyout.Show(views::BubbleAnchor(button_a), extension_a->id());
  ASSERT_TRUE(flyout.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(extension_a->id())));

  TestEntryPointActionObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  const gfx::Point center = button_a->GetLocalBounds().CenterPoint();
  ui::MouseEvent press(ui::EventType::kMousePressed, center, center,
                       ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                       ui::EF_LEFT_MOUSE_BUTTON);
  button_a->OnMousePressed(press);

  ASSERT_TRUE(service->SetFlyoutUrl(extension_a->id(), GURL()));
  EXPECT_FALSE(flyout.IsShowing());

  ui::MouseEvent release(ui::EventType::kMouseReleased, center, center,
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(button_a).NotifyClick(release);
  EXPECT_TRUE(observer.actions().empty());

  // A subsequent normal click after the flyout was disabled dispatches kClick.
  button_a->OnMousePressed(press);
  views::test::ButtonTestApi(button_a).NotifyClick(release);
  ASSERT_EQ(1u, observer.actions().size());
  EXPECT_EQ(extension_a->id(), observer.actions()[0].first);
  EXPECT_EQ(AgentService::EntryPointAction::Type::kClick,
            observer.actions()[0].second.type);
  EXPECT_EQ(browser()->GetSessionID().id(),
            observer.actions()[0].second.window_id);
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllForNotificationKeepsSingleAgentFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(anchor()), kExtensionIdA);

  controller.ShowAllForNotification(views::BubbleAnchor(anchor()));

  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionIdA)));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       ShowAllForNotificationKeepsPersistentFlyout) {
  AgentFlyoutBubbleController controller(browser());
  controller.ShowAll(views::BubbleAnchor(anchor()));

  ASSERT_TRUE(controller.ShowAllForNotification(views::BubbleAnchor(anchor())));

  EXPECT_FALSE(controller.is_showing_for_notification());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       NotificationFlyoutClosesOnTabSwitch) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(controller.ShowAllForNotification(views::BubbleAnchor(anchor())));

  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));

  EXPECT_FALSE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerBrowserTest,
                       HoverDoesNotReplaceNotificationFlyout) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(controller.ShowAllForNotification(views::BubbleAnchor(anchor())));

  controller.ShowForHover(views::BubbleAnchor(anchor()), kExtensionIdA);

  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(
    AgentPartnerFlyoutBrowserTest,
    TrackedElementAnchorShowsPartnerFlyoutAndRespectsDisabled) {
  scoped_refptr<const extensions::Extension> extension =
      LoadPartnerFlyoutExtension("Tracked Partner Flyout Agent");
  ASSERT_TRUE(extension);

  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 80, toolbar_bounds.y() + 8,
                              34, 34);
  auto element = CreateTestAnchorElement(anchor()->GetWidget(), anchor_rect);
  AgentFlyoutBubbleController controller(browser());
  controller.Show(views::BubbleAnchor(element.get()), extension->id());
  ExtensionPopup* popup = ExtensionPopup::last_popup_for_testing();
  ASSERT_TRUE(popup);
  EXPECT_EQ(extension->id(), popup->host()->extension_id());
  EXPECT_EQ(extension->GetResourceURL("flyout.html"),
            popup->host()->initial_url());
  EXPECT_EQ(element.get(), popup->GetAnchor().GetIfElement());
  EXPECT_EQ(anchor_rect, popup->GetAnchorRect());
  controller.Close();
  ASSERT_TRUE(base::test::RunUntil(
      [] { return !ExtensionPopup::last_popup_for_testing(); }));

  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, service);
  ASSERT_TRUE(service->SetFlyoutUrl(extension->id(), GURL()));
  controller.Show(views::BubbleAnchor(element.get()), extension->id());
  EXPECT_FALSE(controller.IsShowing());
  EXPECT_EQ(nullptr, ExtensionPopup::last_popup_for_testing());
}

}  // namespace
}  // namespace agents
