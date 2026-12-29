// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_side_panel_coordinator.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_scope.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_bubble_view.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_chip.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {
namespace {

constexpr char kAgentIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kAgentIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

bool IsAgentSidePanelShowing(BrowserWindowInterface* browser) {
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  return side_panel_ui && side_panel_ui->IsSidePanelEntryShowing(
                              SidePanelEntryKey(SidePanelEntryId::kAgentPane));
}

BrowserWindowInterface* FindWindowBySessionId(
    std::optional<SessionID> session_id) {
  if (!session_id) {
    return nullptr;
  }
  BrowserWindowInterface* found = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetSessionID() == *session_id) {
          found = browser;
          return false;
        }
        return true;
      });
  return found;
}

struct RecordingPaneObserver : public AgentPaneManager::Observer {
  void OnPanePresentationChanged(
      const AgentPanePresentationChange& change) override {
    changes.push_back(change);
  }

  std::vector<AgentPanePresentationChange> changes;
};

class AgentSidePanelCoordinatorBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    InProcessBrowserTest::SetUpOnMainThread();
    SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
    ASSERT_NE(nullptr, side_panel_ui);
    side_panel_ui->SetNoDelaysForTesting(true);
    if (ShouldDisableAnimations()) {
      side_panel_ui->DisableAnimationsForTesting();
    }

    AgentService* service =
        AgentServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_NE(nullptr, service);
    Agent agent_a(kAgentIdA);
    agent_a.title = u"Agent A";
    agent_a.website_url = GURL("https://agent-a.example/");
    Agent::Conversation conv1;
    conv1.id = "conv-1";
    Agent::Conversation conv2;
    conv2.id = "conv-2";
    agent_a.conversations = {std::move(conv1), std::move(conv2)};

    Agent agent_b(kAgentIdB);
    agent_b.title = u"Agent B";
    agent_b.website_url = GURL("https://agent-b.example/");
    service->SetAgentsForTesting({std::move(agent_a), std::move(agent_b)});
  }

  AgentService* agent_service() {
    return AgentServiceFactory::GetForProfile(browser()->GetProfile());
  }

  AgentPaneManager* pane_manager() {
    AgentService* service = agent_service();
    return service ? service->GetPaneManager() : nullptr;
  }

  tabs::TabInterface* AppendBackgroundTab() {
    TabStripModel* tab_strip = browser()->GetTabStripModel();
    const int index = tab_strip->count();
    tab_strip->AppendWebContents(
        content::WebContents::Create(
            content::WebContents::CreateParams(browser()->GetProfile())),
        /*foreground=*/false);
    return tab_strip->GetTabAtIndex(index);
  }

  virtual bool ShouldDisableAnimations() const { return true; }

  AgentSidePanelCoordinator* coordinator() {
    return AgentSidePanelCoordinator::From(browser());
  }

  views::FocusManager* focus_manager() {
    return BrowserView::GetBrowserViewForBrowser(browser())->GetFocusManager();
  }

  void ExpectStoredFocusWebContents(content::WebContents* expected_wc) {
    auto* focused_web_view = views::AsViewClass<views::WebView>(
        focus_manager()->GetStoredFocusView());
    ASSERT_NE(nullptr, focused_web_view);
    EXPECT_EQ(expected_wc, focused_web_view->web_contents());
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
};

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       TabSwitchShowsHidesAndSwapsPanesWithoutReload) {
  ASSERT_NE(nullptr, coordinator());
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();
  ASSERT_NE(nullptr, tab1);

  AppendBackgroundTab();
  tabs::TabInterface* tab3 = AppendBackgroundTab();

  // Creating a cobrowse pane bound to active `tab1` opens the side panel and
  // attaches the pane's `WebContents`.
  CreatePaneOptions opts_a;
  opts_a.url = GURL("https://agent-a.example/chat");
  opts_a.mode = AgentPaneMode::kCobrowse;
  opts_a.target_tabs = {tab1->GetHandle()};
  auto pane_a = pane_manager()->CreatePane(kAgentIdA, std::move(opts_a));
  ASSERT_TRUE(pane_a.has_value()) << pane_a.error();
  content::WebContents* wc_a = pane_manager()->GetWebContents(pane_a->pane_id);
  ASSERT_NE(nullptr, wc_a);

  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc_a, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(content::Visibility::VISIBLE, wc_a->GetVisibility());
  ASSERT_TRUE(coordinator()->displayed_pane().has_value());
  EXPECT_EQ(pane_a->pane_id, coordinator()->displayed_pane()->pane_id);
  if (auto* provider = ToolbarButtonProvider::From(browser());
      provider && provider->GetAgentToolbarButtonsContainer()) {
    EXPECT_EQ(kAgentIdA, provider->GetAgentToolbarButtonsContainer()
                             ->GetActiveSidePanelExtensionId());
  }

  // Switching to unbound `tab2` hides the side panel without closing `pane_a`.
  tab_strip->ActivateTabAt(1);
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(content::Visibility::HIDDEN, wc_a->GetVisibility());
  EXPECT_EQ(std::nullopt, coordinator()->displayed_pane());
  if (auto* provider = ToolbarButtonProvider::From(browser());
      provider && provider->GetAgentToolbarButtonsContainer()) {
    EXPECT_EQ(std::nullopt, provider->GetAgentToolbarButtonsContainer()
                                ->GetActiveSidePanelExtensionId());
  }
  ASSERT_TRUE(pane_manager()->GetPane(pane_a->pane_id).has_value());
  EXPECT_EQ(wc_a, pane_manager()->GetWebContents(pane_a->pane_id));

  // Switching back to `tab1` reopens the side panel with the exact same
  // `WebContents`.
  tab_strip->ActivateTabAt(0);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc_a, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(content::Visibility::VISIBLE, wc_a->GetVisibility());

  // Creating a second pane bound to `tab3` and switching to `tab3` swaps the
  // `WebContents` in-place while keeping the side panel open.
  CreatePaneOptions opts_b;
  opts_b.url = GURL("https://agent-b.example/chat");
  opts_b.mode = AgentPaneMode::kCobrowse;
  opts_b.target_tabs = {tab3->GetHandle()};
  auto pane_b = pane_manager()->CreatePane(kAgentIdB, std::move(opts_b));
  ASSERT_TRUE(pane_b.has_value()) << pane_b.error();
  content::WebContents* wc_b = pane_manager()->GetWebContents(pane_b->pane_id);
  ASSERT_NE(nullptr, wc_b);

  tab_strip->ActivateTabAt(2);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc_b, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(content::Visibility::HIDDEN, wc_a->GetVisibility());
  EXPECT_EQ(content::Visibility::VISIBLE, wc_b->GetVisibility());
  ASSERT_TRUE(coordinator()->displayed_pane().has_value());
  EXPECT_EQ(pane_b->pane_id, coordinator()->displayed_pane()->pane_id);
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       OpenInTabAndDockBackPreservesWebContents) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* target_tab = tab_strip->GetActiveTab();

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/thread");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {target_tab->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = pane_manager()->GetWebContents(pane->pane_id);
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc, coordinator()->GetDisplayedWebContentsForTesting());

  // Clicking "Open in tab" promotes the exact `WebContents` to a tab with
  // `kUserAction` reason and closes the side panel.
  class RecordingPaneObserver : public AgentPaneManager::Observer {
   public:
    void OnPanePresentationChanged(
        const AgentPanePresentationChange& change) override {
      changes.push_back(change);
    }
    std::vector<AgentPanePresentationChange> changes;
  };
  RecordingPaneObserver observer;
  base::ScopedObservation<AgentPaneManager, AgentPaneManager::Observer>
      observation(&observer);
  observation.Observe(pane_manager());

  coordinator()->TriggerOpenInTabForTesting();
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(std::nullopt, coordinator()->displayed_pane());
  EXPECT_EQ(2, tab_strip->count());
  EXPECT_EQ(wc, tab_strip->GetActiveWebContents());
  EXPECT_EQ(AgentPaneMode::kTab, pane_manager()->GetPane(pane->pane_id)->mode);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !observer.changes.empty(); }));
  ASSERT_EQ(1u, observer.changes.size());
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer.changes[0].reason);

  // Docking back to `target_tab` removes the tab and re-shows the exact same
  // `WebContents` in the side panel.
  tab_strip->ActivateTabAt(0);
  auto docked = pane_manager()->BindToTabs(kAgentIdA, pane->pane_id,
                                           {target_tab->GetHandle()});
  ASSERT_TRUE(docked.has_value()) << docked.error();
  EXPECT_EQ(1, tab_strip->count());
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc, coordinator()->GetDisplayedWebContentsForTesting());
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       OpenInPipButtonPopsOutToFloatingWindowAndDocksBack) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* target_tab = tab_strip->GetActiveTab();

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/thread");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {target_tab->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = pane_manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc, coordinator()->GetDisplayedWebContentsForTesting());

  RecordingPaneObserver observer;
  base::ScopedObservation<AgentPaneManager, AgentPaneManager::Observer>
      observation{&observer};
  observation.Observe(pane_manager());

  // Click the real "Pop out" header button in the side panel view.
  views::Widget* browser_widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  ASSERT_NE(nullptr, browser_widget);
  auto* pip_button =
      views::ElementTrackerViews::GetInstance()
          ->GetUniqueViewAs<views::ImageButton>(
              AgentSidePanelCoordinator::kOpenInPipButtonElementId,
              views::ElementTrackerViews::GetContextForWidget(browser_widget));
  ASSERT_NE(nullptr, pip_button);

  // Verify the header stays pinned at the top and does not swallow the WebView.
  views::View* header = pip_button->parent();
  ASSERT_NE(nullptr, header);
  views::View* panel_view = header->parent();
  ASSERT_NE(nullptr, panel_view);
  ASSERT_EQ(2u, panel_view->children().size());
  views::View* web_view = panel_view->children()[1];
  views::test::RunScheduledLayout(panel_view);
  EXPECT_EQ(0, header->y());
  EXPECT_GT(header->height(), 0);
  EXPECT_GT(web_view->height(), header->height());

  views::test::ButtonTestApi(pip_button).NotifyClick(ui::test::TestEvent());

  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(std::nullopt, coordinator()->displayed_pane());

  std::optional<AgentPaneInfo> pip_pane =
      pane_manager()->GetPane(pane->pane_id);
  ASSERT_TRUE(pip_pane.has_value());
  EXPECT_EQ(AgentPaneMode::kPip, pip_pane->mode);
  BrowserWindowInterface* floating_window =
      FindWindowBySessionId(pip_pane->window_id);
  ASSERT_NE(nullptr, floating_window);
  EXPECT_EQ(BrowserWindowInterface::TYPE_FLOATING, floating_window->GetType());
  EXPECT_EQ(wc, floating_window->GetTabStripModel()->GetActiveWebContents());

  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  ASSERT_EQ(1u, observer.changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer.changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kPip, observer.changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer.changes[0].reason);

  // Re-docking back into `target_tab` closes the emptied floating window and
  // re-shows the exact same `WebContents` in the side panel.
  const std::optional<SessionID> floating_window_id = pip_pane->window_id;
  auto docked = pane_manager()->BindToTabs(kAgentIdA, pane->pane_id,
                                           {target_tab->GetHandle()});
  ASSERT_TRUE(docked.has_value()) << docked.error();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return FindWindowBySessionId(floating_window_id) == nullptr; }));
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc, coordinator()->GetDisplayedWebContentsForTesting());
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       CloseButtonClosesPaneAndLeavesOtherSidePanelsAlone) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();
  AppendBackgroundTab();

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));

  // Clicking Close closes the pane and hides the side panel.
  coordinator()->TriggerCloseForTesting();
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(std::nullopt, pane_manager()->GetPane(pane->pane_id));
  EXPECT_EQ(std::nullopt, coordinator()->displayed_pane());

  // Switching tabs when another side panel (Reading List) is showing does not
  // disturb it.
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  const SidePanelEntryKey reading_list_key(SidePanelEntryId::kReadingList);
  side_panel_ui->Show(SidePanelEntryId::kReadingList);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(reading_list_key);
  }));
  tab_strip->ActivateTabAt(1);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(reading_list_key));
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       DisplayedPaneTracksConversationUpdatesAndPruning) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  opts.conversation_id = "conv-1";
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  ASSERT_TRUE(coordinator()->displayed_pane().has_value());
  EXPECT_EQ(kAgentIdA, coordinator()->displayed_pane()->agent_id);
  EXPECT_EQ("conv-1", coordinator()->displayed_pane()->conversation_id);

  // Switching the pane's conversation synchronously updates `displayed_pane()`.
  auto switched =
      pane_manager()->SetPaneConversation(kAgentIdA, pane->pane_id, "conv-2");
  ASSERT_TRUE(switched.has_value()) << switched.error();
  ASSERT_TRUE(coordinator()->displayed_pane().has_value());
  EXPECT_EQ("conv-2", coordinator()->displayed_pane()->conversation_id);

  // Dropping `conv-2` via `SetConversations()` prunes `displayed_pane()` while
  // keeping the side panel open.
  Agent::Conversation remaining;
  remaining.id = "conv-1";
  ASSERT_TRUE(agent_service()->SetConversations(kAgentIdA, {remaining}));
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  ASSERT_TRUE(coordinator()->displayed_pane().has_value());
  EXPECT_EQ(std::nullopt, coordinator()->displayed_pane()->conversation_id);
}

IN_PROC_BROWSER_TEST_F(
    AgentSidePanelCoordinatorBrowserTest,
    ReplacingWithSameAgentExtensionPreservesToolbarHighlight) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));

  auto* provider = ToolbarButtonProvider::From(browser());
  ASSERT_NE(nullptr, provider);
  auto* container = provider->GetAgentToolbarButtonsContainer();
  ASSERT_NE(nullptr, container);
  EXPECT_EQ(kAgentIdA, container->GetActiveSidePanelExtensionId());

  // Register a `kExtension` side panel entry for the same agent (along with
  // its required `BrowserActions` item) and switch to it. `OnEntryWillHide()`
  // clears the previous highlight before the incoming entry activates, so
  // `OnEntryHidden()` must not clobber the new highlight.
  SidePanelRegistry* registry = SidePanelRegistry::From(browser());
  ASSERT_NE(nullptr, registry);
  BrowserActions* browser_actions = BrowserActions::From(browser());
  ASSERT_NE(nullptr, browser_actions);
  const SidePanelEntryKey ext_key(SidePanelEntryId::kExtension, kAgentIdA);
  const actions::ActionId ext_action_id =
      actions::ActionIdMap::CreateActionId(ext_key.ToString()).first;
  browser_actions->root_action_item()->AddChild(actions::ActionItem::Builder()
                                                    .SetActionId(ext_action_id)
                                                    .SetText(u"Agent A")
                                                    .Build());
  registry->Register(std::make_unique<SidePanelEntry>(
      ext_key, base::BindRepeating([](SidePanelEntryScope&) {
        return std::make_unique<views::View>();
      }),
      /*default_content_width_callback=*/base::NullCallback()));

  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(ext_key);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_ui->IsSidePanelEntryShowing(ext_key); }));
  EXPECT_EQ(kAgentIdA, container->GetActiveSidePanelExtensionId());
}

class AgentSidePanelCoordinatorAnimatedBrowserTest
    : public AgentSidePanelCoordinatorBrowserTest {
 protected:
  bool ShouldDisableAnimations() const override { return false; }

 private:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_resetter_ =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
};

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorAnimatedBrowserTest,
                       TabSwitchDuringAnimatedCloseClosesOriginalPaneOnly) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();
  tabs::TabInterface* tab2 = AppendBackgroundTab();
  AppendBackgroundTab();

  CreatePaneOptions opts_a;
  opts_a.url = GURL("https://agent-a.example/chat");
  opts_a.mode = AgentPaneMode::kCobrowse;
  opts_a.target_tabs = {tab1->GetHandle()};
  auto pane_a = pane_manager()->CreatePane(kAgentIdA, std::move(opts_a));
  ASSERT_TRUE(pane_a.has_value()) << pane_a.error();

  CreatePaneOptions opts_b;
  opts_b.url = GURL("https://agent-b.example/chat");
  opts_b.mode = AgentPaneMode::kCobrowse;
  opts_b.target_tabs = {tab2->GetHandle()};
  auto pane_b = pane_manager()->CreatePane(kAgentIdB, std::move(opts_b));
  ASSERT_TRUE(pane_b.has_value()) << pane_b.error();
  content::WebContents* wc_b = pane_manager()->GetWebContents(pane_b->pane_id);
  ASSERT_NE(nullptr, wc_b);

  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));

  // Start an animated user close on `pane_a`, then immediately switch to `tab2`
  // before the close animation finishes. `pane_a` must close while `pane_b`
  // cancels the close animation and stays open.
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  tab_strip->ActivateTabAt(1);

  EXPECT_EQ(std::nullopt, pane_manager()->GetPane(pane_a->pane_id));
  ASSERT_TRUE(pane_manager()->GetPane(pane_b->pane_id).has_value());
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc_b, coordinator()->GetDisplayedWebContentsForTesting());
  ASSERT_TRUE(coordinator()->displayed_pane().has_value());
  EXPECT_EQ(pane_b->pane_id, coordinator()->displayed_pane()->pane_id);

  // Start an animated user close on `pane_b`, then immediately switch to
  // unbound `tab3` before the animation finishes. `pane_b` must still close
  // rather than being stranded by the programmatic `kBackgrounded` close.
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  tab_strip->ActivateTabAt(2);

  EXPECT_EQ(std::nullopt, pane_manager()->GetPane(pane_b->pane_id));
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorAnimatedBrowserTest,
                       DisplacingClosingMultiTabPaneFocusesReplacement) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();
  tabs::TabInterface* tab2 = AppendBackgroundTab();

  CreatePaneOptions opts_a;
  opts_a.url = GURL("https://agent-a.example/chat");
  opts_a.mode = AgentPaneMode::kCobrowse;
  opts_a.target_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  auto pane_a = pane_manager()->CreatePane(kAgentIdA, std::move(opts_a));
  ASSERT_TRUE(pane_a.has_value()) << pane_a.error();
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));

  // Start an animated user close on the two-tab pane and verify it stays in
  // flight.
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  ASSERT_TRUE(pane_manager()->GetPane(pane_a->pane_id).has_value());
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  views::View* contents_web_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetActiveContentsWebView();
  ASSERT_TRUE(contents_web_view);
  contents_web_view->RequestFocus();
  ASSERT_EQ(focus_manager()->GetStoredFocusView(), contents_web_view);

  // Displace only the active tab while `pane_a` remains bound to `tab2`.
  // Closing `pane_a` re-syncs with `kPreserve`, so the replacement must still
  // receive focus.
  CreatePaneOptions opts_b;
  opts_b.url = GURL("https://agent-b.example/chat");
  opts_b.mode = AgentPaneMode::kCobrowse;
  opts_b.target_tabs = {tab1->GetHandle()};
  auto pane_b = pane_manager()->CreatePane(kAgentIdB, std::move(opts_b));
  ASSERT_TRUE(pane_b.has_value()) << pane_b.error();
  content::WebContents* wc_b = pane_manager()->GetWebContents(pane_b->pane_id);
  ASSERT_NE(nullptr, wc_b);

  EXPECT_EQ(std::nullopt, pane_manager()->GetPane(pane_a->pane_id));
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc_b, coordinator()->GetDisplayedWebContentsForTesting());
  ExpectStoredFocusWebContents(wc_b);
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorAnimatedBrowserTest,
                       DisplacingClosingSingleTabPaneFocusesReplacement) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  CreatePaneOptions opts_a;
  opts_a.url = GURL("https://agent-a.example/chat");
  opts_a.mode = AgentPaneMode::kCobrowse;
  opts_a.target_tabs = {tab->GetHandle()};
  auto pane_a = pane_manager()->CreatePane(kAgentIdA, std::move(opts_a));
  ASSERT_TRUE(pane_a.has_value()) << pane_a.error();
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));

  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  ASSERT_TRUE(pane_manager()->GetPane(pane_a->pane_id).has_value());
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  views::View* contents_web_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetActiveContentsWebView();
  ASSERT_TRUE(contents_web_view);
  contents_web_view->RequestFocus();
  ASSERT_EQ(focus_manager()->GetStoredFocusView(), contents_web_view);

  // Displacing the only bound tab calls `DetachPaneWebContents()`, which clears
  // `pending_user_close_pane_id_` and transitions `pane_a` to `kHidden`. The
  // replacement must still cancel the close animation and take focus.
  CreatePaneOptions opts_b;
  opts_b.url = GURL("https://agent-b.example/chat");
  opts_b.mode = AgentPaneMode::kCobrowse;
  opts_b.target_tabs = {tab->GetHandle()};
  auto pane_b = pane_manager()->CreatePane(kAgentIdB, std::move(opts_b));
  ASSERT_TRUE(pane_b.has_value()) << pane_b.error();
  content::WebContents* wc_b = pane_manager()->GetWebContents(pane_b->pane_id);
  ASSERT_NE(nullptr, wc_b);

  std::optional<AgentPaneInfo> displaced =
      pane_manager()->GetPane(pane_a->pane_id);
  ASSERT_TRUE(displaced.has_value());
  EXPECT_EQ(AgentPaneMode::kHidden, displaced->mode);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc_b, coordinator()->GetDisplayedWebContentsForTesting());
  ExpectStoredFocusWebContents(wc_b);
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       BindToTabsIdenticalTabsResurfacesAndFocuses) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = pane_manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  ExpectStoredFocusWebContents(wc);

  views::View* contents_web_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetActiveContentsWebView();
  contents_web_view->RequestFocus();
  ASSERT_EQ(focus_manager()->GetStoredFocusView(), contents_web_view);

  ASSERT_TRUE(pane_manager()
                  ->BindToTabs(kAgentIdA, pane->pane_id, {tab->GetHandle()})
                  .has_value());
  ExpectStoredFocusWebContents(wc);

  // Shadow with Bookmarks, then re-bind identical tabs to un-shadow and focus.
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(SidePanelEntryId::kBookmarks);
  ASSERT_TRUE(base::test::RunUntil([side_panel_ui]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kBookmarks));
  }));
  contents_web_view->RequestFocus();
  ASSERT_EQ(focus_manager()->GetStoredFocusView(), contents_web_view);

  ASSERT_TRUE(pane_manager()
                  ->BindToTabs(kAgentIdA, pane->pane_id, {tab->GetHandle()})
                  .has_value());
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  ExpectStoredFocusWebContents(wc);
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       TabSwitchAndConversationUpdatePreserveFocus) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab2 = AppendBackgroundTab();

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab2->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = pane_manager()->GetWebContents(pane->pane_id);

  // Switching to `tab2` shows its bound pane without moving stored focus to it.
  // (In parallel `browser_tests` the window may be inactive, so
  // `RestoreFocus()` leaves stored focus null or on the tab rather than
  // `wc`.)
  tab_strip->ActivateTabAt(1);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc, coordinator()->GetDisplayedWebContentsForTesting());
  auto* stored_web_view =
      views::AsViewClass<views::WebView>(focus_manager()->GetStoredFocusView());
  EXPECT_TRUE(!stored_web_view || stored_web_view->web_contents() != wc);

  // Conversation metadata updates also preserve focus on the active tab.
  views::View* contents_web_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetActiveContentsWebView();
  ASSERT_TRUE(contents_web_view);
  contents_web_view->RequestFocus();
  ASSERT_EQ(focus_manager()->GetStoredFocusView(), contents_web_view);
  ASSERT_TRUE(pane_manager()
                  ->SetPaneConversation(kAgentIdA, pane->pane_id, "conv-1")
                  .has_value());
  ExpectStoredFocusWebContents(tab2->GetContents());
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorBrowserTest,
                       ExternalLinksInDockedPaneOpenNewTabAndKeepPaneDocked) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL agent_url =
      embedded_test_server()->GetURL("agent.test", "/title1.html");
  const GURL external_url =
      embedded_test_server()->GetURL("external.test", "/title2.html");

  AgentService* service = agent_service();
  ASSERT_NE(nullptr, service);
  Agent agent_a(kAgentIdA);
  agent_a.title = u"Agent A";
  agent_a.website_url = agent_url;
  service->SetAgentsForTesting({agent_a});

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* target_tab = tab_strip->GetActiveTab();

  CreatePaneOptions opts;
  opts.url = agent_url;
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {target_tab->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* pane_wc = pane_manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, pane_wc);
  ASSERT_TRUE(content::WaitForLoadStop(pane_wc));
  ASSERT_EQ(agent_url, pane_wc->GetLastCommittedURL());

  // 1) Same-frame cross-origin link click opens a new foreground tab and keeps
  // the docked pane on `agent_url`.
  {
    content::TestNavigationObserver nav_observer(external_url);
    nav_observer.StartWatchingNewWebContents();
    ASSERT_TRUE(
        content::ExecJs(pane_wc, content::JsReplace(R"(
          const a = document.createElement('a');
          a.href = $1;
          a.textContent = 'External';
          document.body.appendChild(a);
          a.click();
        )",
                                                    external_url.spec())));
    nav_observer.Wait();
    EXPECT_EQ(2, tab_strip->count());
    EXPECT_EQ(external_url,
              tab_strip->GetActiveWebContents()->GetLastCommittedURL());
    EXPECT_EQ(agent_url, pane_wc->GetLastCommittedURL());
    ASSERT_TRUE(pane_manager()->GetPane(pane->pane_id).has_value());
    EXPECT_EQ(AgentPaneMode::kCobrowse,
              pane_manager()->GetPane(pane->pane_id)->mode);
  }

  // Switch back to `target_tab` and verify the docked pane re-appears intact.
  tab_strip->ActivateTabAt(0);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(pane_wc, coordinator()->GetDisplayedWebContentsForTesting());

  // 2) `target="_blank"` link click opens a new tab via `WebContentsDelegate`
  // while keeping the docked pane intact.
  {
    content::TestNavigationObserver nav_observer(external_url);
    nav_observer.StartWatchingNewWebContents();
    ASSERT_TRUE(
        content::ExecJs(pane_wc, content::JsReplace(R"(
          const a = document.createElement('a');
          a.href = $1;
          a.target = '_blank';
          a.rel = 'noopener';
          a.textContent = 'External Blank';
          document.body.appendChild(a);
          a.click();
        )",
                                                    external_url.spec())));
    nav_observer.Wait();
    EXPECT_EQ(3, tab_strip->count());
    EXPECT_EQ(external_url,
              tab_strip->GetActiveWebContents()->GetLastCommittedURL());
    EXPECT_EQ(agent_url, pane_wc->GetLastCommittedURL());
    ASSERT_TRUE(pane_manager()->GetPane(pane->pane_id).has_value());
    EXPECT_EQ(AgentPaneMode::kCobrowse,
              pane_manager()->GetPane(pane->pane_id)->mode);
  }

  // 3) User-gestured `window.open()` exercises `AddNewContents()` and opens a
  // new foreground tab while keeping the docked pane intact.
  tab_strip->ActivateTabAt(0);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(pane_wc, coordinator()->GetDisplayedWebContentsForTesting());
  {
    content::TestNavigationObserver nav_observer(external_url);
    nav_observer.StartWatchingNewWebContents();
    ASSERT_TRUE(content::ExecJs(
        pane_wc,
        content::JsReplace("window.open($1, '_blank');", external_url.spec())));
    nav_observer.Wait();
    EXPECT_EQ(4, tab_strip->count());
    EXPECT_EQ(external_url,
              tab_strip->GetActiveWebContents()->GetLastCommittedURL());
    EXPECT_EQ(agent_url, pane_wc->GetLastCommittedURL());
    ASSERT_TRUE(pane_manager()->GetPane(pane->pane_id).has_value());
    EXPECT_EQ(AgentPaneMode::kCobrowse,
              pane_manager()->GetPane(pane->pane_id)->mode);
  }

  // 4) Non-gestured `window.open()` is rejected by `AddNewContents()` and does
  // not open a new tab.
  tab_strip->ActivateTabAt(0);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(pane_wc, coordinator()->GetDisplayedWebContentsForTesting());
  {
    ASSERT_TRUE(content::ExecJs(
        pane_wc,
        content::JsReplace("window.__blockedPopup = window.open($1, '_blank');",
                           external_url.spec()),
        content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(
                 pane_wc,
                 "!window.__blockedPopup || window.__blockedPopup.closed",
                 content::EXECUTE_SCRIPT_NO_USER_GESTURE)
          .ExtractBool();
    }));
    EXPECT_EQ(4, tab_strip->count());
    EXPECT_EQ(target_tab->GetContents(), tab_strip->GetActiveWebContents());
    EXPECT_EQ(agent_url, pane_wc->GetLastCommittedURL());
  }
}

class AgentSidePanelCoordinatorSharedTabsDisabledBrowserTest
    : public AgentSidePanelCoordinatorBrowserTest {
 public:
  AgentSidePanelCoordinatorSharedTabsDisabledBrowserTest() {
    shared_tabs_feature_list_.InitAndDisableFeature(
        features::kAgentsSharedTabsIndicator);
  }

 private:
  base::test::ScopedFeatureList shared_tabs_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorSharedTabsDisabledBrowserTest,
                       SharedTabsChipHiddenWhenFeatureDisabled) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, coordinator()->GetSharedTabsChipForTesting());
  EXPECT_EQ(nullptr, coordinator()->GetSharedTabsControllerForTesting());
}

class AgentSidePanelCoordinatorSharedTabsBrowserTest
    : public AgentSidePanelCoordinatorBrowserTest {
 private:
  base::test::ScopedFeatureList shared_tabs_feature_list_{
      features::kAgentsSharedTabsIndicator};
};

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorSharedTabsBrowserTest,
                       SharedTabsChipTracksPaneConversationUpdatesAndSwaps) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();
  tabs::TabInterface* tab2 = AppendBackgroundTab();
  AppendBackgroundTab();

  Agent::Conversation::Task task1;
  task1.title = u"Task 1";
  task1.permissions.allowed_read_tabs.insert(tab1->GetHandle());
  ASSERT_TRUE(
      agent_service()->StartTask(kAgentIdA, "conv-1", std::move(task1)));

  Agent::Conversation::Task task2;
  task2.title = u"Task 2";
  task2.permissions.allowed_write_tabs.insert(tab1->GetHandle());
  task2.permissions.allowed_read_tabs.insert(tab2->GetHandle());
  ASSERT_TRUE(
      agent_service()->StartTask(kAgentIdA, "conv-2", std::move(task2)));

  CreatePaneOptions opts_a;
  opts_a.url = GURL("https://agent-a.example/chat");
  opts_a.mode = AgentPaneMode::kCobrowse;
  opts_a.target_tabs = {tab1->GetHandle()};
  opts_a.conversation_id = "conv-1";
  auto pane_a = pane_manager()->CreatePane(kAgentIdA, std::move(opts_a));
  ASSERT_TRUE(pane_a.has_value()) << pane_a.error();
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));

  AgentSharedTabsChip* chip = coordinator()->GetSharedTabsChipForTesting();
  AgentSharedTabsController* controller =
      coordinator()->GetSharedTabsControllerForTesting();
  ASSERT_NE(nullptr, chip);
  ASSERT_NE(nullptr, controller);
  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"1 tab", chip->GetText());

  // Opening the bubble shows conv-1's single shared tab. Disable
  // close-on-deactivate in this parallel browser_test so unrelated window focus
  // changes cannot flake bubble assertions.
  static_cast<views::MenuButtonController*>(chip->button_controller())
      ->Activate(nullptr);
  AgentSharedTabsBubbleView* bubble = controller->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  bubble->set_close_on_deactivate(false);
  EXPECT_EQ(1u, bubble->tab_list_container_for_testing()->children().size());

  // Switching the pane's conversation updates both the chip and open bubble in
  // place.
  auto switched =
      pane_manager()->SetPaneConversation(kAgentIdA, pane_a->pane_id, "conv-2");
  ASSERT_TRUE(switched.has_value()) << switched.error();
  EXPECT_EQ(u"2 tabs", chip->GetText());
  EXPECT_EQ(bubble, controller->bubble_for_testing());
  EXPECT_EQ(2u, bubble->tab_list_container_for_testing()->children().size());

  // Dropping conv-2 prunes the pane's conversation back to std::nullopt,
  // falling back to the union of remaining tasks (conv-1's preserved 1 tab).
  Agent::Conversation remaining;
  remaining.id = "conv-1";
  ASSERT_TRUE(agent_service()->SetConversations(kAgentIdA, {remaining}));
  EXPECT_EQ(u"1 tab", chip->GetText());
  EXPECT_EQ(bubble, controller->bubble_for_testing());
  EXPECT_EQ(1u, bubble->tab_list_container_for_testing()->children().size());

  // Switching to an unbound tab hides the side panel and closes the bubble.
  ASSERT_NE(nullptr, controller->bubble_widget_for_testing());
  base::WeakPtr<views::Widget> bubble_widget =
      controller->bubble_widget_for_testing()->GetWeakPtr();
  tab_strip->ActivateTabAt(2);
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, coordinator()->GetSharedTabsChipForTesting());
  EXPECT_EQ(nullptr, coordinator()->GetSharedTabsControllerForTesting());
  EXPECT_TRUE(!bubble_widget || bubble_widget->IsClosed());

  // Returning to tab1, reopening the bubble, and switching to a tab bound to a
  // different agent closes the bubble and updates the chip for the new agent.
  tab_strip->ActivateTabAt(0);
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  chip = coordinator()->GetSharedTabsChipForTesting();
  controller = coordinator()->GetSharedTabsControllerForTesting();
  ASSERT_NE(nullptr, chip);
  ASSERT_NE(nullptr, controller);
  static_cast<views::MenuButtonController*>(chip->button_controller())
      ->Activate(nullptr);
  ASSERT_NE(nullptr, controller->bubble_for_testing());
  controller->bubble_for_testing()->set_close_on_deactivate(false);
  ASSERT_NE(nullptr, controller->bubble_widget_for_testing());
  base::WeakPtr<views::Widget> reopened_bubble_widget =
      controller->bubble_widget_for_testing()->GetWeakPtr();

  CreatePaneOptions opts_b;
  opts_b.url = GURL("https://agent-b.example/chat");
  opts_b.mode = AgentPaneMode::kCobrowse;
  opts_b.target_tabs = {tab2->GetHandle()};
  auto pane_b = pane_manager()->CreatePane(kAgentIdB, std::move(opts_b));
  ASSERT_TRUE(pane_b.has_value()) << pane_b.error();

  tab_strip->ActivateTabAt(1);
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  chip = coordinator()->GetSharedTabsChipForTesting();
  controller = coordinator()->GetSharedTabsControllerForTesting();
  ASSERT_NE(nullptr, chip);
  ASSERT_NE(nullptr, controller);
  EXPECT_EQ(nullptr, controller->bubble_widget_for_testing());
  EXPECT_TRUE(!reopened_bubble_widget || reopened_bubble_widget->IsClosed());
  EXPECT_EQ(u"0 tabs", chip->GetText());

  // Switching directly between two bound tabs swaps panes in place and updates
  // the chip back to agent A's shared tab without hiding the side panel.
  tab_strip->ActivateTabAt(0);
  ASSERT_TRUE(IsAgentSidePanelShowing(browser()));
  chip = coordinator()->GetSharedTabsChipForTesting();
  ASSERT_NE(nullptr, chip);
  EXPECT_EQ(u"1 tab", chip->GetText());
}

// Tests docked panes hosted in a `pwc::PrivilegedWebContents`.
class AgentSidePanelCoordinatorPwcBrowserTest
    : public AgentSidePanelCoordinatorBrowserTest {
 protected:
  AgentSidePanelCoordinatorPwcBrowserTest() {
    pwc_feature_list_.InitWithFeatures(
        {features::kAgentsPwcPanes, extensions_features::kApiAgent}, {});
  }

  void SetUpOnMainThread() override {
    AgentSidePanelCoordinatorBrowserTest::SetUpOnMainThread();
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(https_server_.Start());
  }

  GURL agent_url() const {
    return https_server_.GetURL("a.test", "/title1.html");
  }
  GURL external_url() const {
    return https_server_.GetURL("b.test", "/title2.html");
  }

  // Docks a pane showing `agent_url()` to the active tab, waits for it to load,
  // and returns its ID.
  std::string DockPane() {
    Agent agent(kAgentIdA);
    agent.title = u"Agent A";
    agent.website_url = agent_url();
    agent_service()->SetAgentsForTesting({agent});
    return DockPane(kAgentIdA, agent_url());
  }

  // Same as above, for an existing agent and `url`.
  std::string DockPane(const extensions::ExtensionId& agent_id,
                       const GURL& url) {
    CreatePaneOptions opts;
    opts.url = url;
    opts.mode = AgentPaneMode::kCobrowse;
    opts.target_tabs = {
        browser()->GetTabStripModel()->GetActiveTab()->GetHandle()};
    auto pane = pane_manager()->CreatePane(agent_id, std::move(opts));
    CHECK(pane.has_value()) << pane.error();
    content::WebContents* web_contents =
        pane_manager()->GetWebContents(pane->pane_id);
    EXPECT_TRUE(content::WaitForLoadStop(web_contents));
    EXPECT_EQ(url, web_contents->GetLastCommittedURL());
    return pane->pane_id;
  }

 private:
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
  base::test::ScopedFeatureList pwc_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       SidePanelIsEmbedderDelegateWhileShowingPane) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  AppendBackgroundTab();
  const std::string pane_id = DockPane();
  content::WebContents* pane_wc = pane_manager()->GetWebContents(pane_id);
  auto* pwc = pwc::PrivilegedWebContents::FromWebContents(pane_wc);
  ASSERT_NE(nullptr, pwc);

  EXPECT_EQ(pane_wc, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(pwc, pane_wc->GetDelegate());
  EXPECT_NE(nullptr, pwc->embedder_delegate());

  // Hiding the pane detaches the side panel, but the `PrivilegedWebContents`
  // stays its own `WebContentsDelegate`.
  tab_strip->ActivateTabAt(1);
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(pwc, pane_wc->GetDelegate());
  EXPECT_EQ(nullptr, pwc->embedder_delegate());

  tab_strip->ActivateTabAt(0);
  EXPECT_EQ(pane_wc, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(pwc, pane_wc->GetDelegate());
  EXPECT_NE(nullptr, pwc->embedder_delegate());

  // Opening the pane in a tab hands it over to the browser without reloading,
  // and docking it again takes it back.
  ASSERT_TRUE(content::ExecJs(pane_wc, "window.marker = 'kept'"));
  coordinator()->TriggerOpenInTabForTesting();
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(3, tab_strip->count());
  EXPECT_EQ(pane_wc, tab_strip->GetActiveWebContents());
  EXPECT_EQ(pwc, pwc::PrivilegedWebContents::FromWebContents(pane_wc));
  EXPECT_NE(pwc, pane_wc->GetDelegate());
  EXPECT_EQ(nullptr, pwc->embedder_delegate());
  EXPECT_EQ("kept", content::EvalJs(pane_wc, "window.marker"));

  auto docked = pane_manager()->BindToTabs(
      kAgentIdA, pane_id, {tab_strip->GetTabAtIndex(0)->GetHandle()});
  ASSERT_TRUE(docked.has_value()) << docked.error();
  EXPECT_EQ(2, tab_strip->count());
  tab_strip->ActivateTabAt(0);
  EXPECT_EQ(pane_wc, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(pwc, pane_wc->GetDelegate());
  EXPECT_NE(nullptr, pwc->embedder_delegate());
  EXPECT_EQ("kept", content::EvalJs(pane_wc, "window.marker"));

  coordinator()->TriggerCloseForTesting();
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, pane_manager()->GetWebContents(pane_id));
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       ExternalLinksOpenInTabs) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  content::WebContents* pane_wc = pane_manager()->GetWebContents(DockPane());
  auto* pwc = pwc::PrivilegedWebContents::FromWebContents(pane_wc);
  ASSERT_NE(nullptr, pwc);

  static constexpr struct {
    const char* script;
    // Whether the new tab knows which frame opened it. `AgentPaneLinkThrottle`,
    // which handles same-frame links in all docked panes, only keeps its
    // origin.
    bool has_initiator_frame;
  } kTestCases[] = {
      // A link that would navigate the pane away.
      {R"(const a = document.createElement('a');
         a.href = $1;
         document.body.appendChild(a);
         a.click();)",
       false},
      // A link that opens a new tab.
      {R"(const b = document.createElement('a');
         b.href = $1;
         b.target = '_blank';
         document.body.appendChild(b);
         b.click();)",
       true},
      // A script that opens a new tab. It doesn't get a reference to it.
      {"if (window.open($1, '_blank')) throw new Error('has a reference');",
       true},
  };
  int expected_tab_count = tab_strip->count();
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.script);
    tab_strip->ActivateTabAt(0);
    ASSERT_EQ(pane_wc, coordinator()->GetDisplayedWebContentsForTesting());

    content::TestNavigationObserver nav_observer(external_url());
    nav_observer.StartWatchingNewWebContents();
    ASSERT_TRUE(content::ExecJs(
        pane_wc, content::JsReplace(test_case.script, external_url().spec())));
    nav_observer.Wait();

    EXPECT_EQ(++expected_tab_count, tab_strip->count());
    content::WebContents* new_tab = tab_strip->GetActiveWebContents();
    EXPECT_EQ(external_url(), new_tab->GetLastCommittedURL());
    EXPECT_FALSE(new_tab->IsPrivileged());
    EXPECT_EQ(false, content::EvalJs(new_tab, "!!window.opener"));
    EXPECT_EQ(agent_url(), pane_wc->GetLastCommittedURL());

    content::RenderFrameHost* pane_frame = pane_wc->GetPrimaryMainFrame();
    EXPECT_EQ(pane_frame->GetLastCommittedOrigin(),
              nav_observer.last_initiator_origin());
    if (test_case.has_initiator_frame) {
      EXPECT_EQ(pane_frame->GetFrameToken(),
                nav_observer.last_initiator_frame_token());
      EXPECT_EQ(pane_frame->GetProcess()->GetID(),
                nav_observer.last_initiator_process_id());
    }
  }

  // Scripts can't open tabs without a user gesture.
  tab_strip->ActivateTabAt(0);
  EXPECT_EQ(true, content::EvalJs(
                      pane_wc,
                      content::JsReplace("window.open($1, '_blank') === null",
                                         external_url().spec()),
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(expected_tab_count, tab_strip->count());

  // They also can't while the pane is hidden. Call the delegate directly,
  // because the side panel may still be laying out, which would show the pane
  // again before a script runs.
  ASSERT_NE(nullptr, pwc->embedder_delegate());
  content::RenderFrameHost* pane_frame = pane_wc->GetPrimaryMainFrame();
  pane_wc->WasHidden();
  EXPECT_FALSE(pwc->embedder_delegate()->HandleWindowCreation(
      pane_frame, external_url(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      blink::mojom::WindowFeatures(), /*user_gesture=*/true,
      pane_frame->GetLastCommittedOrigin()));
  EXPECT_EQ(expected_tab_count, tab_strip->count());
}

// Same as above, for a pane in a tab or in a floating window.
IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       ExternalLinksOpenInTabsWhenNotDocked) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  const std::string pane_id = DockPane();
  content::WebContents* pane_wc = pane_manager()->GetWebContents(pane_id);

  static constexpr const char* kScripts[] = {
      R"(const a = document.createElement('a');
         a.href = $1;
         document.body.appendChild(a);
         a.click();)",
      "if (window.open($1, '_blank')) throw new Error('has a reference');",
  };
  for (const AgentPaneMode mode : {AgentPaneMode::kTab, AgentPaneMode::kPip}) {
    SCOPED_TRACE(static_cast<int>(mode));
    auto moved =
        mode == AgentPaneMode::kTab
            ? pane_manager()->ShowAsTab(kAgentIdA, pane_id, ShowAsTabOptions())
            : pane_manager()->ShowAsPip(kAgentIdA, pane_id);
    ASSERT_TRUE(moved.has_value()) << moved.error();
    for (const char* script : kScripts) {
      SCOPED_TRACE(script);
      const int tab_count = tab_strip->count();
      content::TestNavigationObserver nav_observer(external_url());
      nav_observer.StartWatchingNewWebContents();
      ASSERT_TRUE(content::ExecJs(
          pane_wc, content::JsReplace(script, external_url().spec())));
      nav_observer.Wait();

      ASSERT_EQ(tab_count + 1, tab_strip->count());
      content::WebContents* new_tab = tab_strip->GetActiveWebContents();
      EXPECT_EQ(external_url(), new_tab->GetLastCommittedURL());
      EXPECT_FALSE(new_tab->IsPrivileged());
      EXPECT_EQ(false, content::EvalJs(new_tab, "!!window.opener"));
      EXPECT_EQ(agent_url(), pane_wc->GetLastCommittedURL());
      EXPECT_EQ(mode, pane_manager()->GetPane(pane_id)->mode);
    }
  }
}

// The tab of a pane closes when its agent goes away, even if the page asks the
// user to stay.
IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       TabClosesWithAgentDespiteBeforeUnload) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  const int tab_count = tab_strip->count();
  const std::string pane_id = DockPane();
  content::WebContents* pane_wc = pane_manager()->GetWebContents(pane_id);
  auto moved =
      pane_manager()->ShowAsTab(kAgentIdA, pane_id, ShowAsTabOptions());
  ASSERT_TRUE(moved.has_value()) << moved.error();
  ASSERT_EQ(tab_count + 1, tab_strip->count());
  ASSERT_TRUE(content::ExecJs(
      pane_wc, "window.onbeforeunload = (e) => e.preventDefault()"));
  ASSERT_TRUE(pane_wc->NeedToFireBeforeUnloadOrUnloadEvents());

  content::WebContentsDestroyedWatcher destroyed_watcher(pane_wc);
  pane_manager()->RemovePanesForAgent(kAgentIdA);
  EXPECT_TRUE(destroyed_watcher.IsDestroyed());
  EXPECT_EQ(tab_count, tab_strip->count());
}

// The source of the agent's website isn't an agent pane, so opening it in the
// pane's own tab closes the pane and its tab.
IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       TabClosesWhenPageIsNoLongerPane) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  const int tab_count = tab_strip->count();
  const std::string pane_id = DockPane();
  content::WebContents* pane_wc = pane_manager()->GetWebContents(pane_id);
  auto moved =
      pane_manager()->ShowAsTab(kAgentIdA, pane_id, ShowAsTabOptions());
  ASSERT_TRUE(moved.has_value()) << moved.error();

  content::WebContentsDestroyedWatcher destroyed_watcher(pane_wc);
  pane_wc->GetController().LoadURL(
      GURL("view-source:" + agent_url().spec()), content::Referrer(),
      ui::PAGE_TRANSITION_TYPED, /*extra_headers=*/std::string());
  destroyed_watcher.Wait();
  EXPECT_EQ(nullptr, pane_manager()->GetWebContents(pane_id));
  EXPECT_EQ(tab_count, tab_strip->count());
}

// Screen capture is denied without showing a picker.
IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       ScreenCaptureIsDenied) {
  content::WebContents* pane_wc = pane_manager()->GetWebContents(DockPane());
  EXPECT_EQ("NotSupportedError",
            content::EvalJs(pane_wc,
                            "navigator.mediaDevices.getDisplayMedia().then("
                            "    () => 'allowed', (e) => e.name)"));
}

// An unpacked extension can use an HTTP server on localhost as its website.
IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       UnpackedExtensionCanUseLocalhost) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("localhost", "/title2.html");
  extensions::TestExtensionDir extension_dir;
  extension_dir.WriteManifest(base::StringPrintf(
      R"({
        "name": "Local agent",
        "version": "1",
        "manifest_version": 3,
        "agent": {"homepage_url": "%s"}
      })",
      url.spec().c_str()));
  scoped_refptr<const extensions::Extension> extension =
      extensions::ChromeTestExtensionLoader(browser()->GetProfile())
          .LoadExtension(extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  content::WebContents* pane_wc =
      pane_manager()->GetWebContents(DockPane(extension->id(), url));
  EXPECT_NE(nullptr, pwc::PrivilegedWebContents::FromWebContents(pane_wc));
  EXPECT_EQ("Title Of Awesomeness", content::EvalJs(pane_wc, "document.title"));
}

// An extension that can inject into every page injects into an ordinary tab at
// the agent's URL, but not into the docked pane.
IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorPwcBrowserTest,
                       OtherExtensionsCannotInjectIntoPane) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ChromeTestExtensionLoader(browser()->GetProfile())
          .LoadExtension(base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
                             .AppendASCII("extensions/api_test/content_scripts/"
                                          "privileged_web_contents"));
  ASSERT_TRUE(extension);

  content::WebContents* tab_wc =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_wc, agent_url()));
  EXPECT_EQ("INJECTED", content::EvalJs(tab_wc, "document.title"));

  content::WebContents* pane_wc = pane_manager()->GetWebContents(DockPane());
  EXPECT_EQ("", content::EvalJs(pane_wc, "document.title"));
  EXPECT_NE(tab_wc->GetPrimaryMainFrame()->GetProcess(),
            pane_wc->GetPrimaryMainFrame()->GetProcess());
}

IN_PROC_BROWSER_TEST_F(
    AgentSidePanelCoordinatorBrowserTest,
    UnpinnedAgentPopsOutAndHighlightsOnShowThenHidesOnClose) {
  AgentToolbarButtonsContainer* container =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar()
          ->agent_buttons_container_for_testing();
  ASSERT_NE(nullptr, container);

  auto find_button =
      [container](const extensions::ExtensionId& id) -> AgentToolbarButton* {
    for (views::View* child : container->children()) {
      auto* button = views::AsViewClass<AgentToolbarButton>(child);
      if (button && button->extension_id() == id) {
        return button;
      }
    }
    return nullptr;
  };

  // Clear fixture conversations so the notification center button stays hidden
  // and container visibility reflects only the agent buttons.
  ASSERT_TRUE(agent_service()->SetConversations(kAgentIdA, {}));

  prefs::SetAgentPinned(browser()->GetProfile()->GetPrefs(), kAgentIdA, false);
  prefs::SetAgentPinned(browser()->GetProfile()->GetPrefs(), kAgentIdB, false);
  AgentToolbarButton* button_a = find_button(kAgentIdA);
  AgentToolbarButton* button_b = find_button(kAgentIdB);
  ASSERT_NE(nullptr, button_a);
  ASSERT_NE(nullptr, button_b);
  EXPECT_FALSE(button_a->GetVisible());
  EXPECT_FALSE(button_b->GetVisible());
  EXPECT_FALSE(container->GetVisible());

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 = tab_strip->GetActiveTab();
  ASSERT_NE(nullptr, tab1);
  tabs::TabInterface* tab2 = AppendBackgroundTab();
  ASSERT_NE(nullptr, tab2);

  CreatePaneOptions opts_a;
  opts_a.url = GURL("https://agent-a.example/chat");
  opts_a.mode = AgentPaneMode::kCobrowse;
  opts_a.target_tabs = {tab1->GetHandle()};
  auto pane_a = pane_manager()->CreatePane(kAgentIdA, std::move(opts_a));
  ASSERT_TRUE(pane_a.has_value()) << pane_a.error();

  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(kAgentIdA, container->GetActiveSidePanelExtensionId());
  EXPECT_TRUE(container->GetVisible());
  EXPECT_TRUE(button_a->GetVisible());
  EXPECT_TRUE(button_a->is_side_panel_active());
  EXPECT_FALSE(button_b->GetVisible());

  // Switching directly from unpinned agent A to unpinned agent B updates the
  // active button in one step without briefly hiding the container.
  CreatePaneOptions opts_b;
  opts_b.url = GURL("https://agent-b.example/chat");
  opts_b.mode = AgentPaneMode::kCobrowse;
  opts_b.target_tabs = {tab2->GetHandle()};
  auto pane_b = pane_manager()->CreatePane(kAgentIdB, std::move(opts_b));
  ASSERT_TRUE(pane_b.has_value()) << pane_b.error();

  bool container_became_hidden = false;
  auto visible_subscription =
      container->AddVisibleChangedCallback(base::BindRepeating(
          [](AgentToolbarButtonsContainer* c, bool* became_hidden) {
            if (!c->GetVisible()) {
              *became_hidden = true;
            }
          },
          base::Unretained(container),
          base::Unretained(&container_became_hidden)));

  tab_strip->ActivateTabAt(1);
  EXPECT_FALSE(container_became_hidden);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(kAgentIdB, container->GetActiveSidePanelExtensionId());
  EXPECT_TRUE(container->GetVisible());
  EXPECT_FALSE(button_a->GetVisible());
  EXPECT_FALSE(button_a->is_side_panel_active());
  EXPECT_TRUE(button_b->GetVisible());
  EXPECT_TRUE(button_b->is_side_panel_active());

  coordinator()->TriggerCloseForTesting();
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(std::nullopt, container->GetActiveSidePanelExtensionId());
  EXPECT_FALSE(button_b->GetVisible());
  EXPECT_FALSE(button_b->is_side_panel_active());
  EXPECT_FALSE(container->GetVisible());

  // Re-pin both agents and verify unpinning A preserves B's open flyout while
  // unpinning B closes its own open flyout.
  prefs::SetAgentPinned(browser()->GetProfile()->GetPrefs(), kAgentIdA, true);
  prefs::SetAgentPinned(browser()->GetProfile()->GetPrefs(), kAgentIdB, true);
  container->ShowFlyout(button_b, /*persistent=*/true);
  ASSERT_TRUE(container->flyout_for_testing().IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kAgentIdB)));

  prefs::SetAgentPinned(browser()->GetProfile()->GetPrefs(), kAgentIdA, false);
  EXPECT_FALSE(button_a->GetVisible());
  EXPECT_TRUE(button_b->GetVisible());
  EXPECT_TRUE(container->flyout_for_testing().IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kAgentIdB)));

  prefs::SetAgentPinned(browser()->GetProfile()->GetPrefs(), kAgentIdB, false);
  EXPECT_FALSE(button_b->GetVisible());
  EXPECT_FALSE(container->flyout_for_testing().IsShowingFor(
      AgentFlyoutBubbleController::Target::ForAgent(kAgentIdB)));
}

}  // namespace
}  // namespace agents
