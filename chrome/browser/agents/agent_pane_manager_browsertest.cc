// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_pane_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_tab_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension_id.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

namespace agents {
namespace {

using PaneResult = base::expected<AgentPaneInfo, std::string>;

struct RecordingPaneObserver : public AgentPaneManager::Observer {
  void OnPanePresentationChanged(
      const AgentPanePresentationChange& change) override {
    changes.push_back(change);
  }

  std::vector<AgentPanePresentationChange> changes;
};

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

class AgentPaneManagerBrowserTest : public InProcessBrowserTest {
 public:
  AgentPaneManagerBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kAgents);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    agent_ = std::make_unique<Agent>(kAgentId);
    agent_->website_url = embedded_test_server()->GetURL("/title1.html");
    manager_ = std::make_unique<AgentPaneManager>(
        browser()->GetProfile(),
        base::BindRepeating(&AgentPaneManagerBrowserTest::LookupAgent,
                            base::Unretained(this)));
    manager_->AddObserver(&observer_);
  }

  void TearDownOnMainThread() override {
    manager_->RemoveObserver(&observer_);
    manager_.reset();
    agent_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  const Agent* LookupAgent(const extensions::ExtensionId& id) const {
    return id == kAgentId ? agent_.get() : nullptr;
  }

  void FlushObservers() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::ScopedFeatureList feature_list_;
  const extensions::ExtensionId kAgentId = std::string(32, 'a');
  std::unique_ptr<Agent> agent_;
  std::unique_ptr<AgentPaneManager> manager_;
  RecordingPaneObserver observer_;
};

IN_PROC_BROWSER_TEST_F(AgentPaneManagerBrowserTest,
                       RealFloatingWindowLifecycleAndTransfers) {
  const GURL agent_url = embedded_test_server()->GetURL("/title1.html");
  tabs::TabInterface* target_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(nullptr, target_tab);

  // Start as `kCobrowse`, then pop out to a real `TYPE_FLOATING` window.
  CreatePaneOptions cobrowse_opts;
  cobrowse_opts.url = agent_url;
  cobrowse_opts.mode = AgentPaneMode::kCobrowse;
  cobrowse_opts.target_tabs = {target_tab->GetHandle()};
  PaneResult pane = manager_->CreatePane(kAgentId, std::move(cobrowse_opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = manager_->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);

  // Use an inner size that fits comfortably below `GetMaximumWindowSize()` even
  // on small headless test displays (e.g. 800x600 / 1280x800).
  ShowAsPipOptions pip_opts;
  pip_opts.bounds = gfx::Rect(120, 120, 320, 360);
  PaneResult pip_pane = manager_->ShowAsPip(kAgentId, pane->pane_id, pip_opts);
  ASSERT_TRUE(pip_pane.has_value()) << pip_pane.error();
  EXPECT_EQ(AgentPaneMode::kPip, pip_pane->mode);
  EXPECT_TRUE(pip_pane->window_id.has_value());
  EXPECT_EQ(tabs::TabHandle::Null(), pip_pane->tab);

  BrowserWindowInterface* floating_browser =
      FindWindowBySessionId(pip_pane->window_id);
  ASSERT_NE(nullptr, floating_browser);
  EXPECT_EQ(BrowserWindowInterface::TYPE_FLOATING, floating_browser->GetType());
  EXPECT_FALSE(DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
      floating_browser));
  EXPECT_EQ(1, floating_browser->GetTabStripModel()->count());
  EXPECT_EQ(wc, floating_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(nullptr, AgentTabController::From(
                         floating_browser->GetTabStripModel()->GetActiveTab()));
  EXPECT_TRUE(floating_browser->GetWindow()->IsVisible());

  // Calling `ShowAsPip()` again with the same `bounds` preserves the floating
  // window's outer size (creation and updates both treat `bounds.size()` as
  // inner content size, so the window does not shrink by the frame/top bar).
  const gfx::Rect initial_outer_bounds =
      floating_browser->GetWindow()->GetBounds();
  EXPECT_GT(initial_outer_bounds.height(), pip_opts.bounds.height());
  ASSERT_TRUE(
      manager_->ShowAsPip(kAgentId, pane->pane_id, pip_opts).has_value());
  EXPECT_EQ(initial_outer_bounds.size(),
            floating_browser->GetWindow()->GetBounds().size());

  // A second concurrent `kPip` pane opens its own floating window (no
  // Document-PiP 1-window singleton conflict).
  CreatePaneOptions second_opts;
  second_opts.url = agent_url;
  second_opts.mode = AgentPaneMode::kPip;
  PaneResult second_pip =
      manager_->CreatePane(kAgentId, std::move(second_opts));
  ASSERT_TRUE(second_pip.has_value()) << second_pip.error();
  BrowserWindowInterface* second_floating =
      FindWindowBySessionId(second_pip->window_id);
  ASSERT_NE(nullptr, second_floating);
  EXPECT_NE(floating_browser, second_floating);
  EXPECT_EQ(BrowserWindowInterface::TYPE_FLOATING, second_floating->GetType());

  // Transfer first pane from `kPip` -> `kTab` in the normal browser with zero
  // reload; the emptied floating window closes cleanly without emitting
  // `kClosed`, and normal-window `TabFeatures` (such as `AgentTabController`)
  // are initialized on the resulting normal tab.
  FlushObservers();
  observer_.changes.clear();
  ShowAsTabOptions tab_opts;
  tab_opts.window = browser();
  tab_opts.active = true;
  PaneResult as_tab = manager_->ShowAsTab(kAgentId, pane->pane_id, tab_opts);
  ASSERT_TRUE(as_tab.has_value()) << as_tab.error();
  EXPECT_EQ(AgentPaneMode::kTab, as_tab->mode);
  EXPECT_EQ(wc, browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_NE(nullptr, as_tab->tab.Get());
  EXPECT_NE(nullptr, AgentTabController::From(as_tab->tab.Get()));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return FindWindowBySessionId(pip_pane->window_id) == nullptr; }));
  FlushObservers();
  ASSERT_EQ(1u, observer_.changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer_.changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kTab, observer_.changes[0].new_mode);

  // Transfer `kTab` -> `kPip` back into a real `TYPE_FLOATING` window with
  // zero reload.
  observer_.changes.clear();
  PaneResult repopped_from_tab = manager_->ShowAsPip(kAgentId, pane->pane_id);
  ASSERT_TRUE(repopped_from_tab.has_value()) << repopped_from_tab.error();
  EXPECT_EQ(AgentPaneMode::kPip, repopped_from_tab->mode);
  BrowserWindowInterface* repopped_floating =
      FindWindowBySessionId(repopped_from_tab->window_id);
  ASSERT_NE(nullptr, repopped_floating);
  EXPECT_EQ(BrowserWindowInterface::TYPE_FLOATING,
            repopped_floating->GetType());
  EXPECT_EQ(wc, repopped_floating->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(nullptr,
            AgentTabController::From(
                repopped_floating->GetTabStripModel()->GetActiveTab()));
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  // Close both floating panes cleanly via `ClosePane()`.
  FlushObservers();
  observer_.changes.clear();
  EXPECT_TRUE(manager_->ClosePane(kAgentId, pane->pane_id).has_value());
  EXPECT_TRUE(manager_->ClosePane(kAgentId, second_pip->pane_id).has_value());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return FindWindowBySessionId(repopped_from_tab->window_id) == nullptr &&
           FindWindowBySessionId(second_pip->window_id) == nullptr;
  }));
  FlushObservers();
  ASSERT_EQ(2u, observer_.changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer_.changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer_.changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer_.changes[0].reason);
  EXPECT_EQ(AgentPaneMode::kPip, observer_.changes[1].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer_.changes[1].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer_.changes[1].reason);
}

IN_PROC_BROWSER_TEST_F(AgentPaneManagerBrowserTest,
                       RealFloatingWindowRedockAndUserClose) {
  const GURL agent_url = embedded_test_server()->GetURL("/title1.html");
  tabs::TabInterface* target_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(nullptr, target_tab);

  // Create directly in `kPip`, then re-dock back into `kCobrowse` via
  // `BindToTabs()`; emptied floating window closes cleanly with no spurious
  // `kClosed` notification.
  CreatePaneOptions opts;
  opts.url = agent_url;
  opts.mode = AgentPaneMode::kPip;
  PaneResult pane = manager_->CreatePane(kAgentId, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = manager_->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  const std::optional<SessionID> first_pip_window_id = pane->window_id;
  ASSERT_NE(nullptr, FindWindowBySessionId(first_pip_window_id));

  FlushObservers();
  observer_.changes.clear();
  PaneResult redocked =
      manager_->BindToTabs(kAgentId, pane->pane_id, {target_tab->GetHandle()});
  ASSERT_TRUE(redocked.has_value()) << redocked.error();
  EXPECT_EQ(AgentPaneMode::kCobrowse, redocked->mode);
  EXPECT_EQ(wc, manager_->GetWebContents(pane->pane_id));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return FindWindowBySessionId(first_pip_window_id) == nullptr; }));
  FlushObservers();
  ASSERT_EQ(1u, observer_.changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer_.changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer_.changes[0].new_mode);

  // Pop back out to `kPip`, then close the real floating window via
  // `BaseWindow::Close()` (simulating user clicking the window close button).
  PaneResult repopped = manager_->ShowAsPip(kAgentId, pane->pane_id);
  ASSERT_TRUE(repopped.has_value()) << repopped.error();
  BrowserWindowInterface* floating_browser =
      FindWindowBySessionId(repopped->window_id);
  ASSERT_NE(nullptr, floating_browser);

  FlushObservers();
  observer_.changes.clear();
  floating_browser->GetWindow()->Close();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return FindWindowBySessionId(repopped->window_id) == nullptr &&
           !observer_.changes.empty();
  }));
  FlushObservers();
  ASSERT_EQ(1u, observer_.changes.size());
  EXPECT_EQ(std::nullopt, manager_->GetPane(pane->pane_id));
  EXPECT_EQ(AgentPaneMode::kPip, observer_.changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer_.changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer_.changes[0].reason);
}

}  // namespace
}  // namespace agents
