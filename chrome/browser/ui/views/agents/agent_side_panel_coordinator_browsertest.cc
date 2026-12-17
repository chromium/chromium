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
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_scope.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/views/view.h"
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

class AgentSidePanelCoordinatorBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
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
  ASSERT_TRUE(coordinator()->displayed_pane().has_value());
  EXPECT_EQ(pane_a->pane_id, coordinator()->displayed_pane()->pane_id);
  if (auto* provider = ToolbarButtonProvider::From(browser());
      provider && provider->GetAgentToolbarButtonsContainer()) {
    EXPECT_EQ(kAgentIdA, provider->GetAgentToolbarButtonsContainer()
                             ->active_side_panel_extension_id());
  }

  // Switching to unbound `tab2` hides the side panel without closing `pane_a`.
  tab_strip->ActivateTabAt(1);
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(std::nullopt, coordinator()->displayed_pane());
  if (auto* provider = ToolbarButtonProvider::From(browser());
      provider && provider->GetAgentToolbarButtonsContainer()) {
    EXPECT_EQ(std::nullopt, provider->GetAgentToolbarButtonsContainer()
                                ->active_side_panel_extension_id());
  }
  ASSERT_TRUE(pane_manager()->GetPane(pane_a->pane_id).has_value());
  EXPECT_EQ(wc_a, pane_manager()->GetWebContents(pane_a->pane_id));

  // Switching back to `tab1` reopens the side panel with the exact same
  // `WebContents`.
  tab_strip->ActivateTabAt(0);
  EXPECT_TRUE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(wc_a, coordinator()->GetDisplayedWebContentsForTesting());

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

  // Clicking "Open in tab" promotes the exact `WebContents` to a tab and
  // closes the side panel.
  coordinator()->TriggerOpenInTabForTesting();
  EXPECT_FALSE(IsAgentSidePanelShowing(browser()));
  EXPECT_EQ(nullptr, coordinator()->GetDisplayedWebContentsForTesting());
  EXPECT_EQ(std::nullopt, coordinator()->displayed_pane());
  EXPECT_EQ(2, tab_strip->count());
  EXPECT_EQ(wc, tab_strip->GetActiveWebContents());
  EXPECT_EQ(AgentPaneMode::kTab, pane_manager()->GetPane(pane->pane_id)->mode);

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
  EXPECT_EQ(kAgentIdA, container->active_side_panel_extension_id());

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
  EXPECT_EQ(kAgentIdA, container->active_side_panel_extension_id());
}

class AgentSidePanelCoordinatorAnimatedBrowserTest
    : public AgentSidePanelCoordinatorBrowserTest {
 protected:
  bool ShouldDisableAnimations() const override { return false; }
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

}  // namespace
}  // namespace agents
