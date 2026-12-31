// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include <memory>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"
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
#include "chrome/test/base/interactive_test_utils.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/test/ui_controls.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/view_subregion_anchor.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

namespace agents {
namespace {

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kSecondExtensionId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestAnchorElementId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTestAnchorElementId);

GURL GetAllAgentsFlyoutUrl() {
  return GURL(base::StrCat({content::kChromeUIScheme, "://",
                            chrome::kChromeUIAgentsFlyoutHost, "/"}));
}

// Tests the hover flyout with real pointer input and window activation, which
// browser_tests can't control.
class AgentFlyoutBubbleControllerInteractiveTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  }

  BrowserView* browser_view() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

  views::View* anchor() { return browser_view()->GetViewByID(VIEW_ID_TOOLBAR); }

  // Returns the buttons of type `T` in `container`.
  template <typename T = AgentToolbarButton>
  std::vector<T*> GetAgentButtons(AgentToolbarButtonsContainer* container) {
    std::vector<T*> buttons;
    for (views::View* child : container->children()) {
      if (auto* button = views::AsViewClass<T>(child)) {
        buttons.push_back(button);
      }
    }
    return buttons;
  }

  // Enables the notification center button preference, adds an agent with a
  // notification that has `type`, and returns the toolbar notification
  // center button.
  AgentNotificationCenterToolbarButton* SetUpAgentWithNotification(
      AgentNotificationIndicatorType type) {
    AgentService* service =
        AgentServiceFactory::GetForProfile(browser()->GetProfile());
    Agent agent(kExtensionId);
    agent.title = u"Test Agent";
    agent.icon = Agent::GetPlaceholderIcon();
    service->SetAgentsForTesting({std::move(agent)});
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        prefs::kAgentsShowNotificationCenterButton, true);
    SetNotificationStatus(type);
    views::test::RunScheduledLayout(browser_view());
    std::vector<AgentNotificationCenterToolbarButton*> buttons =
        GetAgentButtons<AgentNotificationCenterToolbarButton>(container());
    CHECK_EQ(1u, buttons.size());
    return buttons[0];
  }

  // Delivers or updates the agent's notification with `type` and waits for the
  // notification center button to reflect it.
  void SetNotificationStatus(AgentNotificationIndicatorType type) {
    AgentNotificationContent content;
    content.id = "n1";
    content.title = u"Research";
    content.type = type;
    AgentService* service =
        AgentServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(service->GetNotificationManager()
                    ->Deliver(kExtensionId, std::move(content))
                    .has_value());
    ASSERT_TRUE(base::test::RunUntil([&] {
      auto buttons =
          GetAgentButtons<AgentNotificationCenterToolbarButton>(container());
      return !buttons.empty() && buttons[0]->GetVisible();
    }));
  }

  AgentToolbarButtonsContainer* container() {
    return browser_view()->toolbar()->agent_buttons_container_for_testing();
  }

  // Shows the all-agents flyout anchored to `button` and waits for it.
  [[nodiscard]] bool ShowAllAndWait(views::View* button) {
    AgentFlyoutBubbleController& flyout = container()->flyout_for_testing();
    flyout.ShowAll(views::BubbleAnchor(button));
    return base::test::RunUntil([&] {
      views::Widget* widget = GetBubbleWidget(flyout);
      return widget && widget->IsVisible();
    });
  }

  // Shows the all-agents flyout for a notification anchored to `button` and
  // waits for it.
  [[nodiscard]] bool ShowAllForNotificationAndWait(views::View* button) {
    AgentFlyoutBubbleController& flyout = container()->flyout_for_testing();
    return flyout.ShowAllForNotification(views::BubbleAnchor(button)) &&
           WaitForVisible(flyout);
  }

  // Moves the pointer away from the flyout area, shows the all-agents flyout
  // for a notification anchored to anchor(), and waits for it.
  [[nodiscard]] bool ShowForNotification(
      AgentFlyoutBubbleController& controller) {
    const gfx::Rect window = browser_view()->GetBoundsInScreen();
    if (!ui_test_utils::SendMouseMoveSync(
            gfx::Point(window.right() - 20, window.bottom() - 20))) {
      return false;
    }
    return controller.ShowAllForNotification(views::BubbleAnchor(anchor())) &&
           WaitForVisible(controller);
  }

  // Waits until the flyout's page has rendered and asked to be shown. Returns
  // false right away if the flyout closes first.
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

  GURL GetLoadedUrl(AgentFlyoutBubbleController& controller) {
    return controller.bubble_manager_for_testing()
        ->GetContentsWrapper()
        ->web_contents()
        ->GetLastCommittedURL();
  }

  // Clicks the center of `view`.
  [[nodiscard]] bool ClickCenterOf(views::View* view) {
    return ui_test_utils::SendMouseMoveSync(
               view->GetBoundsInScreen().CenterPoint()) &&
           ui_test_utils::SendMouseEventsSync(
               ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP);
  }

  views::Widget* GetBubbleWidget(AgentFlyoutBubbleController& controller) {
    WebUIBubbleManager* manager = controller.bubble_manager_for_testing();
    return manager ? manager->GetBubbleWidget() : nullptr;
  }

  std::unique_ptr<ui::test::TestElement> CreateTestAnchorElement(
      const gfx::Rect& bounds,
      ui::ElementIdentifier id = kTestAnchorElementId) {
    views::Widget* widget = browser_view()->GetWidget();
    auto element = std::make_unique<ui::test::TestElement>(
        id, views::ElementTrackerViews::GetContextForWidget(widget));
    element->SetNativeView(widget->GetNativeView());
    element->SetScreenBounds(bounds);
    element->Show();
    return element;
  }

  [[nodiscard]] bool ShowElementForHover(
      AgentFlyoutBubbleController& controller,
      ui::TrackedElement* element,
      const gfx::Point& pointer) {
    if (!ui_test_utils::SendMouseMoveSync(pointer)) {
      return false;
    }
    controller.ShowForHover(views::BubbleAnchor(element), kExtensionId);
    return WaitForVisible(controller);
  }

  // Rests the pointer on the anchor and shows the flyout for a hover, as the
  // agent toolbar buttons do, then waits for the page to render.
  [[nodiscard]] bool ShowForHover(AgentFlyoutBubbleController& controller) {
    if (!ui_test_utils::SendMouseMoveSync(
            anchor()->GetBoundsInScreen().CenterPoint())) {
      return false;
    }
    controller.ShowForHover(views::BubbleAnchor(anchor()), kExtensionId);
    return base::test::RunUntil([&] {
      views::Widget* widget = GetBubbleWidget(controller);
      return widget && widget->IsVisible();
    });
  }

  // Returns a point in the browser window, outside the anchor and the flyout.
  gfx::Point GetPointOutside(AgentFlyoutBubbleController& controller) {
    const gfx::Rect window = browser_view()->GetBoundsInScreen();
    const gfx::Point point(window.right() - 20, window.bottom() - 20);
    EXPECT_FALSE(anchor()->GetBoundsInScreen().Contains(point));
    EXPECT_FALSE(
        GetBubbleWidget(controller)->GetWindowBoundsInScreen().Contains(point));
    return point;
  }

#if !BUILDFLAG(IS_MAC)
  // Moves the pointer outside `button` first and ensures the browser window is
  // active before moving onto `button`, guaranteeing a genuine mouse-enter
  // transition even when a prior test or repeat iteration left the cursor
  // parked on `button`.
  void MovePointerToHover(views::View* button) {
    const gfx::Rect window = browser_view()->GetBoundsInScreen();
    const gfx::Point outside(window.right() - 20, window.bottom() - 20);
    ASSERT_FALSE(button->GetBoundsInScreen().Contains(outside));
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(outside));
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
    ASSERT_TRUE(browser_view()->GetWidget()->IsActive());
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
        button->GetBoundsInScreen().CenterPoint()));
  }
#endif  // !BUILDFLAG(IS_MAC)

  // Loads an agent extension with an action popup, picks the agent flyout
  // content, and shows the flyout for a hover. Returns the popup's widget once
  // it is visible.
  views::Widget* ShowExtensionPopupForHover(
      AgentFlyoutBubbleController& controller) {
    test_extension_dir_.WriteManifest(R"({
                                        "name": "Test Agent",
                                        "manifest_version": 3,
                                        "version": "0.1",
                                        "action": {
                                          "default_popup": "popup.html"
                                        }
                                      })");
    test_extension_dir_.WriteFile(FILE_PATH_LITERAL("popup.html"),
                                  "<html>Agent popup</html>");
    agent_extension_ =
        extensions::ChromeTestExtensionLoader(browser()->GetProfile())
            .LoadExtension(test_extension_dir_.UnpackedPath());
    if (!agent_extension_) {
      return nullptr;
    }
    browser()->GetProfile()->GetPrefs()->SetInteger(
        prefs::kAgentsFlyoutContent,
        static_cast<int>(prefs::FlyoutContent::kAgent));
    if (!ui_test_utils::SendMouseMoveSync(
            anchor()->GetBoundsInScreen().CenterPoint())) {
      return nullptr;
    }
    controller.ShowForHover(views::BubbleAnchor(anchor()),
                            agent_extension_->id());
    ExtensionPopup* popup = ExtensionPopup::last_popup_for_testing();
    if (!popup) {
      return nullptr;
    }
    views::Widget* widget = popup->GetWidget();
    if (!base::test::RunUntil([&] { return widget->IsVisible(); })) {
      return nullptr;
    }
    return widget;
  }

  const extensions::Extension* agent_extension() const {
    return agent_extension_.get();
  }

  void Wait(base::TimeDelta delay) {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), delay);
    run_loop.Run();
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
  extensions::TestExtensionDir test_extension_dir_;
  scoped_refptr<const extensions::Extension> agent_extension_;
};

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       HoverShowDoesNotActivate) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));
  EXPECT_FALSE(GetBubbleWidget(controller)->CanActivate());
  EXPECT_FALSE(GetBubbleWidget(controller)->IsActive());
  EXPECT_TRUE(browser_view()->GetWidget()->IsActive());

  // Reshowing cached contents shows the bubble synchronously, which must not
  // activate it either.
  controller.Close();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !GetBubbleWidget(controller); }));
  ASSERT_TRUE(ShowForHover(controller));
  EXPECT_TRUE(controller.bubble_manager_for_testing()
                  ->bubble_using_cached_web_contents());
  EXPECT_FALSE(GetBubbleWidget(controller)->CanActivate());
  EXPECT_FALSE(GetBubbleWidget(controller)->IsActive());
  EXPECT_TRUE(browser_view()->GetWidget()->IsActive());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       StaysOpenWhilePointerIsOverFlyout) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));

  // Crossing from the anchor into the flyout keeps it open.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      GetBubbleWidget(controller)->GetWindowBoundsInScreen().CenterPoint()));
  Wait(base::Seconds(1));
  EXPECT_TRUE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClosesAfterPointerLeaves) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(GetPointOutside(controller)));
  // The flyout closes after a delay, not right away.
  EXPECT_TRUE(controller.IsShowing());
  EXPECT_TRUE(base::test::RunUntil([&] { return !controller.IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClosesRightAwayOnPressOutside) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(GetPointOutside(controller)));
  ASSERT_TRUE(
      ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::DOWN));
  EXPECT_FALSE(controller.IsShowing());
  ASSERT_TRUE(
      ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::UP));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClickToOpenAndClickToClosePersistentFlyout) {
  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  Agent agent(kExtensionId);
  agent.title = u"Test Agent";
  agent.icon = Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(agent)});
  views::test::RunScheduledLayout(browser_view());

  AgentToolbarButtonsContainer* container =
      browser_view()->toolbar()->agent_buttons_container_for_testing();
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->GetVisible());
  ASSERT_EQ(1u, GetAgentButtons(container).size());
  auto* button = GetAgentButtons(container)[0];
  ASSERT_TRUE(button);

  AgentFlyoutBubbleController& flyout = container->flyout_for_testing();
  ASSERT_FALSE(flyout.IsShowing());

  // First click opens a persistent flyout.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      button->GetBoundsInScreen().CenterPoint()));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible() &&
           widget->IsActive();
  }));
  EXPECT_FALSE(flyout.is_showing_for_hover());
  EXPECT_TRUE(GetBubbleWidget(flyout)->CanActivate());

  // Wait longer than kMinimumTimeBetweenButtonClicks, then click again. Even
  // though mouse-down deactivates and closes the bubble before mouse-up runs
  // NotifyClick, the second click must leave the flyout closed rather than
  // reopening it.
  Wait(base::Milliseconds(150));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  EXPECT_FALSE(flyout.IsShowing());
  ASSERT_TRUE(base::test::RunUntil([&] { return !GetBubbleWidget(flyout); }));
  Wait(base::Milliseconds(150));
  EXPECT_FALSE(flyout.IsShowing());

  // A third click after closing reopens the persistent flyout.
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible();
  }));
  EXPECT_FALSE(flyout.is_showing_for_hover());
  EXPECT_TRUE(GetBubbleWidget(flyout)->CanActivate());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClickSecondAgentSwitchesPersistentFlyout) {
  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  Agent agent_a(kExtensionId);
  agent_a.title = u"Agent A";
  agent_a.icon = Agent::GetPlaceholderIcon();
  Agent agent_b(kSecondExtensionId);
  agent_b.title = u"Agent B";
  agent_b.icon = Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(agent_a), std::move(agent_b)});
  views::test::RunScheduledLayout(browser_view());

  AgentToolbarButtonsContainer* container =
      browser_view()->toolbar()->agent_buttons_container_for_testing();
  ASSERT_TRUE(container);
  ASSERT_EQ(2u, GetAgentButtons(container).size());
  auto* button_a = GetAgentButtons(container)[0];
  auto* button_b = GetAgentButtons(container)[1];
  ASSERT_TRUE(button_a);
  ASSERT_TRUE(button_b);

  AgentFlyoutBubbleController& flyout = container->flyout_for_testing();

  // Open the first agent's persistent flyout.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      button_a->GetBoundsInScreen().CenterPoint()));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible() &&
           widget->IsActive();
  }));
  EXPECT_EQ(button_a, GetBubbleWidget(flyout)
                          ->widget_delegate()
                          ->AsBubbleDialogDelegate()
                          ->GetAnchorView());

  // Clicking the second agent's button while the first agent's persistent
  // flyout is open deactivates the first flyout, but per-extension filtering
  // in WasRecentlyClosedByDeactivation() must allow the second agent's flyout
  // to open immediately.
  Wait(base::Milliseconds(150));
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      button_b->GetBoundsInScreen().CenterPoint()));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible() &&
           widget->widget_delegate()
                   ->AsBubbleDialogDelegate()
                   ->GetAnchorView() == button_b;
  }));
  EXPECT_FALSE(flyout.is_showing_for_hover());
  EXPECT_TRUE(GetBubbleWidget(flyout)->CanActivate());
}

// TODO(crbug.com/503006742): Synthetic mouse moves on macOS do not generate
// mouseEntered: events for subviews (see ui_controls_mac.mm). Mac hover
// behavior is covered by AgentToolbarButtonsContainerTest in unit_tests.
#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       HoverZeroDelayPromotesOnClickAndSetArrowClosesFlyout) {
  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  Agent agent(kExtensionId);
  agent.title = u"Test Agent";
  agent.icon = Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(agent)});
  views::test::RunScheduledLayout(browser_view());

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      prefs::kAgentsHoverBehavior,
      static_cast<int>(prefs::HoverBehavior::kOpenFlyoutNotPersistent));
  prefs->SetInteger(prefs::kAgentsHoverDelayMs, 0);

  AgentToolbarButtonsContainer* container =
      browser_view()->toolbar()->agent_buttons_container_for_testing();
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->GetVisible());
  auto* button = GetAgentButtons(container)[0];
  ASSERT_TRUE(button);

  AgentFlyoutBubbleController& flyout = container->flyout_for_testing();
  ASSERT_NO_FATAL_FAILURE(MovePointerToHover(button));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible();
  }));
  EXPECT_TRUE(flyout.is_showing_for_hover());
  EXPECT_FALSE(GetBubbleWidget(flyout)->CanActivate());

  // Clicking promotes the open hover flyout to persistent instead of closing.
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  EXPECT_TRUE(flyout.IsShowing());
  EXPECT_FALSE(flyout.is_showing_for_hover());
  EXPECT_TRUE(GetBubbleWidget(flyout)->CanActivate());

  // Moving the pointer away keeps the promoted flyout open.
  const gfx::Point outside = GetPointOutside(flyout);
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(outside));
  Wait(base::Milliseconds(500));
  EXPECT_TRUE(flyout.IsShowing());

  // Clicking outside dismisses the promoted persistent flyout.
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  EXPECT_TRUE(base::test::RunUntil([&] { return !flyout.IsShowing(); }));

  // Reopen the flyout, change the arrow (which starts an async close), and
  // immediately reshow before the closing widget finishes destroying to
  // exercise the synchronous CloseNow() path and verify the new arrow.
  flyout.Show(views::BubbleAnchor(button), kExtensionId);
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible();
  }));
  container->SetFlyoutArrow(views::BubbleBorder::TOP_LEFT);
  EXPECT_EQ(views::BubbleBorder::TOP_LEFT, flyout.arrow());
  EXPECT_FALSE(flyout.IsShowing());
  flyout.Show(views::BubbleAnchor(button), kExtensionId);
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible();
  }));
  EXPECT_EQ(views::BubbleBorder::TOP_LEFT, GetBubbleWidget(flyout)
                                               ->widget_delegate()
                                               ->AsBubbleDialogDelegate()
                                               ->arrow());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       HoverPermanentOpensPersistentFlyout) {
  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  Agent agent(kExtensionId);
  agent.title = u"Test Agent";
  agent.icon = Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(agent)});
  views::test::RunScheduledLayout(browser_view());

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      prefs::kAgentsHoverBehavior,
      static_cast<int>(prefs::HoverBehavior::kOpenFlyoutPermanent));
  prefs->SetInteger(prefs::kAgentsHoverDelayMs, 0);

  AgentToolbarButtonsContainer* container =
      browser_view()->toolbar()->agent_buttons_container_for_testing();
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->GetVisible());
  auto* button = GetAgentButtons(container)[0];
  ASSERT_TRUE(button);

  AgentFlyoutBubbleController& flyout = container->flyout_for_testing();
  ASSERT_NO_FATAL_FAILURE(MovePointerToHover(button));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowing() && widget && widget->IsVisible();
  }));
  EXPECT_FALSE(flyout.is_showing_for_hover());
  EXPECT_TRUE(GetBubbleWidget(flyout)->CanActivate());

  // Moving the pointer outside keeps the permanent hover flyout open.
  const gfx::Rect window = browser_view()->GetBoundsInScreen();
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      gfx::Point(window.right() - 20, window.bottom() - 20)));
  Wait(base::Milliseconds(500));
  EXPECT_TRUE(flyout.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       DelayedHoverSkipsShiftedButtonAndOpensStationaryButton) {
  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  Agent agent_a(kExtensionId);
  agent_a.title = u"Test Agent A";
  agent_a.icon = Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({agent_a});
  views::test::RunScheduledLayout(browser_view());

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      prefs::kAgentsHoverBehavior,
      static_cast<int>(prefs::HoverBehavior::kOpenFlyoutNotPersistent));
  prefs->SetInteger(prefs::kAgentsHoverDelayMs, 500);

  AgentToolbarButtonsContainer* buttons_container = container();
  ASSERT_TRUE(buttons_container);
  AgentToolbarButton* button_a = GetAgentButtons(buttons_container)[0];
  const gfx::Point hover_point = button_a->GetBoundsInScreen().CenterPoint();
  ASSERT_NO_FATAL_FAILURE(MovePointerToHover(button_a));
  ASSERT_TRUE(button_a->IsShowFlyoutTimerRunningForTesting());

  // Appending B in the default right-of-omnibox layout shifts A left out from
  // under the stationary cursor; expiring the timer must not open A's flyout.
  Agent agent_b(kSecondExtensionId);
  agent_b.title = u"Test Agent B";
  agent_b.icon = Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({agent_a, agent_b});
  views::test::RunScheduledLayout(browser_view());
  ASSERT_FALSE(button_a->GetBoundsInScreen().Contains(hover_point));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !button_a->IsShowFlyoutTimerRunningForTesting(); }));
  AgentFlyoutBubbleController& flyout = buttons_container->flyout_for_testing();
  EXPECT_FALSE(flyout.IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kExtensionId)));

  // Hovering a stationary button with a positive delay still opens its flyout.
  prefs->SetInteger(prefs::kAgentsHoverDelayMs, 50);
  AgentToolbarButton* button_b = GetAgentButtons(buttons_container)[1];
  ASSERT_NO_FATAL_FAILURE(MovePointerToHover(button_b));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return flyout.IsShowingFor(AgentFlyoutBubbleController::Target::ForAgent(
               kSecondExtensionId)) &&
           widget && widget->IsVisible();
  }));
}
#endif  // !BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClickNotificationCenterButtonOpensAllAgentsFlyout) {
  AgentNotificationCenterToolbarButton* button =
      SetUpAgentWithNotification(AgentNotificationIndicatorType::kWorking);
  AgentFlyoutBubbleController& flyout = container()->flyout_for_testing();

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      button->GetBoundsInScreen().CenterPoint()));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return widget && widget->IsVisible();
  }));
  EXPECT_TRUE(
      flyout.IsShowingFor(AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClickNotificationCenterButtonClosesAllAgentsFlyout) {
  AgentNotificationCenterToolbarButton* button =
      SetUpAgentWithNotification(AgentNotificationIndicatorType::kWorking);
  AgentFlyoutBubbleController& flyout = container()->flyout_for_testing();
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      button->GetBoundsInScreen().CenterPoint()));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* widget = GetBubbleWidget(flyout);
    return widget && widget->IsVisible() && widget->IsActive();
  }));

  Wait(base::Milliseconds(150));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&] { return !GetBubbleWidget(flyout); }));
  Wait(base::Milliseconds(150));
  EXPECT_FALSE(flyout.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       AllAgentsFlyoutStaysOpenWhenConversationsChange) {
  AgentNotificationCenterToolbarButton* button =
      SetUpAgentWithNotification(AgentNotificationIndicatorType::kWorking);
  ASSERT_TRUE(ShowAllAndWait(button));

  SetNotificationStatus(AgentNotificationIndicatorType::kNeedsAttention);
  EXPECT_TRUE(container()->flyout_for_testing().IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       AllAgentsFlyoutStaysOpenWhenAgentsChange) {
  AgentNotificationCenterToolbarButton* button =
      SetUpAgentWithNotification(AgentNotificationIndicatorType::kWorking);
  ASSERT_TRUE(ShowAllAndWait(button));

  AgentService* service =
      AgentServiceFactory::GetForProfile(browser()->GetProfile());
  std::vector<Agent> agents = service->agents();
  agents.emplace_back(kSecondExtensionId);
  agents.back().title = u"Agent B";
  agents.back().icon = Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting(std::move(agents));
  EXPECT_TRUE(container()->flyout_for_testing().IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       AllAgentsFlyoutClosesWhenNothingToReport) {
  AgentNotificationCenterToolbarButton* button =
      SetUpAgentWithNotification(AgentNotificationIndicatorType::kWorking);
  ASSERT_TRUE(ShowAllAndWait(button));

  AgentServiceFactory::GetForProfile(browser()->GetProfile())
      ->GetNotificationManager()
      ->RemoveAllDelivered(kExtensionId);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !container()->flyout_for_testing().IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       AllAgentsFlyoutClosesWhenNotificationCenterTurnedOff) {
  AgentNotificationCenterToolbarButton* button =
      SetUpAgentWithNotification(AgentNotificationIndicatorType::kWorking);
  ASSERT_TRUE(ShowAllAndWait(button));

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kAgentsShowNotificationCenterButton, false);
  EXPECT_FALSE(container()->flyout_for_testing().IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       HoverShowsExtensionPopupWithoutActivating) {
  AgentFlyoutBubbleController controller(browser());
  views::Widget* widget = ShowExtensionPopupForHover(controller);
  ASSERT_TRUE(widget);

  EXPECT_FALSE(widget->IsActive());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClickPromotesHoverExtensionPopup) {
  AgentFlyoutBubbleController controller(browser());
  views::Widget* widget = ShowExtensionPopupForHover(controller);
  ASSERT_TRUE(widget);

  controller.Show(views::BubbleAnchor(anchor()), agent_extension()->id());
  views::test::WaitForWidgetActive(widget, true);

  EXPECT_TRUE(widget->IsActive());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClickPromotesNotificationFlyout) {
  AgentNotificationCenterToolbarButton* button = SetUpAgentWithNotification(
      AgentNotificationIndicatorType::kNeedsAttention);
  AgentFlyoutBubbleController& flyout = container()->flyout_for_testing();
  ASSERT_TRUE(ShowAllForNotificationAndWait(button));

  ASSERT_TRUE(ClickCenterOf(button));

  EXPECT_TRUE(base::test::RunUntil(
      [&] { return GetBubbleWidget(flyout)->IsActive(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       SecondClickClosesPromotedNotificationFlyout) {
  AgentNotificationCenterToolbarButton* button = SetUpAgentWithNotification(
      AgentNotificationIndicatorType::kNeedsAttention);
  AgentFlyoutBubbleController& flyout = container()->flyout_for_testing();
  ASSERT_TRUE(ShowAllForNotificationAndWait(button));
  ASSERT_TRUE(ClickCenterOf(button));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return GetBubbleWidget(flyout)->IsActive(); }));

  ASSERT_TRUE(ClickCenterOf(button));

  EXPECT_TRUE(base::test::RunUntil([&] { return !flyout.IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ShowAllForNotificationLoadsUrlWithoutExtensionId) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(controller.ShowAllForNotification(views::BubbleAnchor(anchor())));
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_EQ(GetAllAgentsFlyoutUrl(), GetLoadedUrl(controller));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ShowAllForNotificationDoesNotActivate) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(controller.ShowAllForNotification(views::BubbleAnchor(anchor())));
  ASSERT_TRUE(WaitForVisible(controller));

  EXPECT_FALSE(GetBubbleWidget(controller)->CanActivate());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ShowAllPromotesNotificationFlyout) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(controller.ShowAllForNotification(views::BubbleAnchor(anchor())));
  ASSERT_TRUE(WaitForVisible(controller));

  controller.ShowAll(views::BubbleAnchor(anchor()));

  EXPECT_TRUE(GetBubbleWidget(controller)->CanActivate());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       NotificationFlyoutClosesAfterDelay) {
  AgentFlyoutBubbleController controller(browser());
  base::OneShotTimer* timer =
      controller.GetNotificationDismissTimerForTesting();
  ASSERT_TRUE(ShowForNotification(controller));
  ASSERT_TRUE(timer->IsRunning());

  timer->FireNow();

  EXPECT_FALSE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       NotificationRestartsDismissDelay) {
  AgentFlyoutBubbleController controller(browser());
  base::OneShotTimer* timer =
      controller.GetNotificationDismissTimerForTesting();
  ASSERT_TRUE(ShowForNotification(controller));
  ASSERT_TRUE(timer->IsRunning());
  timer->Start(FROM_HERE, base::Hours(1), base::DoNothing());

  ASSERT_TRUE(controller.ShowAllForNotification(views::BubbleAnchor(anchor())));
  ASSERT_TRUE(timer->IsRunning());
  timer->FireNow();

  EXPECT_FALSE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       PromotedNotificationFlyoutStaysOpenAfterDelay) {
  AgentFlyoutBubbleController controller(browser());
  base::OneShotTimer* timer =
      controller.GetNotificationDismissTimerForTesting();
  ASSERT_TRUE(ShowForNotification(controller));
  ASSERT_TRUE(timer->IsRunning());

  controller.ShowAll(views::BubbleAnchor(anchor()));
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      anchor()->GetBoundsInScreen().CenterPoint()));

  EXPECT_FALSE(timer->IsRunning());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       NotificationFlyoutStaysOpenWithScreenReader) {
  content::ScopedAccessibilityModeOverride screen_reader(
      ui::AXMode::kScreenReader);
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForNotification(controller));

  EXPECT_FALSE(controller.GetNotificationDismissTimerForTesting()->IsRunning());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       PointerOverNotificationFlyoutPausesDismissDelay) {
  AgentFlyoutBubbleController controller(browser());
  base::OneShotTimer* timer =
      controller.GetNotificationDismissTimerForTesting();
  ASSERT_TRUE(ShowForNotification(controller));
  ASSERT_TRUE(timer->IsRunning());

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      GetBubbleWidget(controller)->GetWindowBoundsInScreen().CenterPoint()));

  EXPECT_TRUE(base::test::RunUntil([&] { return !timer->IsRunning(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       PointerLeavingNotificationFlyoutResumesDismissDelay) {
  AgentFlyoutBubbleController controller(browser());
  base::OneShotTimer* timer =
      controller.GetNotificationDismissTimerForTesting();
  ASSERT_TRUE(ShowForNotification(controller));
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      GetBubbleWidget(controller)->GetWindowBoundsInScreen().CenterPoint()));
  ASSERT_TRUE(base::test::RunUntil([&] { return !timer->IsRunning(); }));

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(GetPointOutside(controller)));
  ASSERT_TRUE(base::test::RunUntil([&] { return timer->IsRunning(); }));
  timer->FireNow();

  EXPECT_FALSE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       TrackedElementHoverStaysOpenInsideAndClosesOutside) {
  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 80, toolbar_bounds.y() + 4,
                              34, 34);
  auto element = CreateTestAnchorElement(anchor_rect);
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowElementForHover(controller, element.get(),
                                  anchor_rect.CenterPoint()));
  EXPECT_TRUE(controller.is_showing_for_hover());

  // Moving within the tracked element keeps the hover flyout open.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      gfx::Point(anchor_rect.x() + 4, anchor_rect.y() + 4)));
  Wait(base::Milliseconds(500));
  EXPECT_TRUE(controller.IsShowing());

  // Moving outside both the tracked element and the flyout dismisses it.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(GetPointOutside(controller)));
  EXPECT_TRUE(base::test::RunUntil([&] { return !controller.IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       PromoteWithSameTrackedElementReusesWidget) {
  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 80, toolbar_bounds.y() + 4,
                              34, 34);
  auto element = CreateTestAnchorElement(anchor_rect);
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowElementForHover(controller, element.get(),
                                  anchor_rect.CenterPoint()));
  EXPECT_TRUE(controller.is_showing_for_hover());
  EXPECT_FALSE(GetBubbleWidget(controller)->CanActivate());
  views::BubbleDialogDelegate* bubble_delegate =
      GetBubbleWidget(controller)->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);
  EXPECT_EQ(element.get(), bubble_delegate->GetAnchor().GetIfElement());
  EXPECT_EQ(anchor_rect, bubble_delegate->GetAnchorRect());

  views::Widget* hover_widget = GetBubbleWidget(controller);
  controller.Show(views::BubbleAnchor(element.get()), kExtensionId);
  ASSERT_EQ(hover_widget, GetBubbleWidget(controller));
  EXPECT_TRUE(controller.IsShowing());
  EXPECT_FALSE(controller.is_showing_for_hover());
  EXPECT_TRUE(hover_widget->CanActivate());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       PromoteToDifferentTrackedElementReopens) {
  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 80, toolbar_bounds.y() + 4,
                              34, 34);
  const gfx::Rect updated_rect(anchor_rect.x() + 20, anchor_rect.y(), 34, 34);
  const gfx::Point shared_hover_point(updated_rect.x() + 4,
                                      anchor_rect.CenterPoint().y());
  ASSERT_TRUE(anchor_rect.Contains(shared_hover_point));
  ASSERT_TRUE(updated_rect.Contains(shared_hover_point));

  auto element_a = CreateTestAnchorElement(anchor_rect, kTestAnchorElementId);
  auto element_b =
      CreateTestAnchorElement(updated_rect, kSecondTestAnchorElementId);
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(
      ShowElementForHover(controller, element_a.get(), shared_hover_point));
  ASSERT_TRUE(controller.is_showing_for_hover());

  controller.Show(views::BubbleAnchor(element_b.get()), kExtensionId);
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_FALSE(controller.is_showing_for_hover());
  EXPECT_TRUE(GetBubbleWidget(controller)->CanActivate());
  views::BubbleDialogDelegate* reopened_delegate =
      GetBubbleWidget(controller)->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(reopened_delegate);
  EXPECT_EQ(element_b.get(), reopened_delegate->GetAnchor().GetIfElement());
  EXPECT_EQ(updated_rect, reopened_delegate->GetAnchorRect());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       TrackedElementBoundsChangeUpdatesBubbleAndHoverArea) {
  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 80, toolbar_bounds.y() + 4,
                              34, 34);
  const gfx::Rect updated_rect(anchor_rect.x() + 20, anchor_rect.y(), 34, 34);
  const gfx::Point shared_hover_point(updated_rect.x() + 4,
                                      anchor_rect.CenterPoint().y());
  const gfx::Point updated_only_point(updated_rect.right() - 4,
                                      anchor_rect.CenterPoint().y());
  const gfx::Point old_only_point(anchor_rect.x() + 4,
                                  anchor_rect.CenterPoint().y());
  ASSERT_TRUE(anchor_rect.Contains(shared_hover_point));
  ASSERT_TRUE(updated_rect.Contains(shared_hover_point));
  ASSERT_FALSE(anchor_rect.Contains(updated_only_point));
  ASSERT_TRUE(updated_rect.Contains(updated_only_point));
  ASSERT_TRUE(anchor_rect.Contains(old_only_point));
  ASSERT_FALSE(updated_rect.Contains(old_only_point));

  auto element = CreateTestAnchorElement(anchor_rect);
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(
      ShowElementForHover(controller, element.get(), shared_hover_point));
  views::Widget* hover_widget = GetBubbleWidget(controller);

  element->SetScreenBounds(updated_rect);
  element->SendCustomEvent(
      views::ViewSubregionAnchor::kAnchorBoundsChangedEvent);
  ASSERT_EQ(hover_widget, GetBubbleWidget(controller));
  EXPECT_TRUE(controller.is_showing_for_hover());
  EXPECT_FALSE(hover_widget->CanActivate());
  views::BubbleDialogDelegate* delegate =
      hover_widget->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(delegate);
  EXPECT_EQ(updated_rect, delegate->GetAnchorRect());

  // Moving to a point only inside `updated_rect` keeps the hover flyout open.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(updated_only_point));
  Wait(base::Milliseconds(500));
  EXPECT_TRUE(controller.IsShowing());

  // Moving to a point only inside the old rect (outside the flyout) dismisses
  // it, confirming the hover hit-test area shifted to `updated_rect`.
  ASSERT_FALSE(
      hover_widget->GetWindowBoundsInScreen().Contains(old_only_point));
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(old_only_point));
  EXPECT_TRUE(base::test::RunUntil([&] { return !controller.IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       PromoteTrackedElementHoverToViewAnchorReopens) {
  const gfx::Rect toolbar_bounds = anchor()->GetBoundsInScreen();
  const gfx::Rect anchor_rect(toolbar_bounds.x() + 80, toolbar_bounds.y() + 4,
                              34, 34);
  auto element = CreateTestAnchorElement(anchor_rect);
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowElementForHover(controller, element.get(),
                                  anchor_rect.CenterPoint()));
  ASSERT_TRUE(controller.is_showing_for_hover());

  controller.Show(views::BubbleAnchor(anchor()), kExtensionId);
  ASSERT_TRUE(WaitForVisible(controller));
  EXPECT_FALSE(controller.is_showing_for_hover());
  EXPECT_TRUE(GetBubbleWidget(controller)->CanActivate());
  views::BubbleDialogDelegate* view_delegate =
      GetBubbleWidget(controller)->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(view_delegate);
  EXPECT_EQ(anchor(), view_delegate->GetAnchorView());
}
}  // namespace
}  // namespace agents
