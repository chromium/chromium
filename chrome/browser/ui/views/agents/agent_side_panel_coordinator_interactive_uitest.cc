// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tab_contents/chrome_web_contents_view_focus_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include "ui/base/interaction/element_tracker.h"
#include "ui/events/test/event_generator.h"
#include "ui/views/widget/widget_utils.h"
#endif

namespace agents {
namespace {

constexpr char kAgentIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kAgentIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                    kOmniboxFocused);

std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/html");
  if (request.relative_url == "/autofocus") {
    response->set_content(
        "<!doctype html><html><body><input id=\"prompt\" autofocus>"
        "</body></html>");
    return response;
  }
  if (request.relative_url == "/onfocus") {
    response->set_content(R"(<!doctype html>
      <html><body>
        <input id="prompt">
        <script>
          window.focusCount = 0;
          window.addEventListener('focus', () => {
            window.focusCount++;
            document.getElementById('prompt').focus();
          });
        </script>
      </body></html>)");
    return response;
  }
  if (request.relative_url == "/page") {
    response->set_content("<!doctype html><html><body>page</body></html>");
    return response;
  }
  return nullptr;
}

bool HasRenderWidgetFocus(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  content::RenderWidgetHostView* rwhv = web_contents->GetRenderWidgetHostView();
  return rwhv && rwhv->HasFocus();
}

class ActivationRecorder : public views::WidgetObserver {
 public:
  explicit ActivationRecorder(views::Widget* widget) {
    observation_.Observe(widget);
  }

  bool activated() const { return activated_; }

  void OnWidgetActivationChanged(views::Widget* widget, bool active) override {
    if (active) {
      activated_ = true;
    }
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    observation_.Reset();
  }

 private:
  bool activated_ = false;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

// Covers only the agent side panel focus cases that need exclusive OS window
// activation, real pointer input, or native/renderer focus events (animations
// stay enabled). Stored-focus routing lives in
// `agent_side_panel_coordinator_browsertest.cc`.
class AgentSidePanelCoordinatorInteractiveTest : public InteractiveBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
    InteractiveBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

    SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
    ASSERT_NE(nullptr, side_panel_ui);
    side_panel_ui->SetNoDelaysForTesting(true);

    AgentService* service =
        AgentServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_NE(nullptr, service);
    Agent agent_a(kAgentIdA);
    agent_a.title = u"Agent A";
    agent_a.website_url =
        embedded_test_server()->GetURL("agent-a.example", "/");
    Agent agent_b(kAgentIdB);
    agent_b.title = u"Agent B";
    agent_b.website_url =
        embedded_test_server()->GetURL("agent-b.example", "/");
    service->SetAgentsForTesting({std::move(agent_a), std::move(agent_b)});

    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL("site.example", "/page")));
  }

  AgentPaneManager* pane_manager() {
    return AgentServiceFactory::GetForProfile(browser()->GetProfile())
        ->GetPaneManager();
  }

  bool WaitForWebContentsFocused(content::WebContents* wc) {
    return base::test::RunUntil([wc]() { return HasRenderWidgetFocus(wc); });
  }

  bool WaitForPromptFocused(content::WebContents* wc) {
    // Poll across the `LocalFrame` Mojo pipe because `SetPageFocus()` travels
    // over `WidgetInputHandler` and may trail browser-side `rwhv->HasFocus()`.
    return base::test::RunUntil([wc]() {
      return content::EvalJs(wc,
                             "document.hasFocus() && "
                             "document.activeElement?.id === 'prompt'")
          .ExtractBool();
    });
  }

  AgentPaneInfo CreateLoadedHiddenPane(const std::string& agent_id,
                                       const std::string& host,
                                       const std::string& path) {
    CreatePaneOptions opts;
    opts.url = embedded_test_server()->GetURL(host, path);
    opts.mode = AgentPaneMode::kHidden;
    auto pane = pane_manager()->CreatePane(agent_id, std::move(opts));
    CHECK(pane.has_value()) << pane.error();
    content::WebContents* wc = pane_manager()->GetWebContents(pane->pane_id);
    CHECK(content::WaitForLoadStop(wc));
    return std::move(*pane);
  }

  // Opens and activates a second browser window so `browser()` loses activation
  // before exercising inactive-window focus deferral.
  BrowserWindowInterface* OpenAndActivateSecondBrowser() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    CHECK(browser_view->IsActive());
    BrowserWindowInterface* other_browser =
        CreateBrowser(browser()->GetProfile());
    CHECK(ui_test_utils::BringBrowserWindowToFront(other_browser));
    CHECK(BrowserView::GetBrowserViewForBrowser(other_browser)->IsActive());
    CHECK(base::test::RunUntil(
        [browser_view]() { return !browser_view->IsActive(); }));
    return other_browser;
  }

  // Closes the foreground window so `browser()` regains activation without
  // programmatic cross-window reactivation (unsupported on bundled Weston; see
  // crbug.com/40863331).
  void CloseForegroundBrowserAndWaitForMainActive(
      BrowserWindowInterface* other_browser) {
    CloseBrowserSynchronously(other_browser);
    ui_test_utils::WaitUntilBrowserBecomeActive(browser());
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
};

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorInteractiveTest,
                       CreatePaneFocusesInputAndAllowsOmniboxClickBack) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  CreatePaneOptions opts;
  opts.url = embedded_test_server()->GetURL("agent-a.example", "/autofocus");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab->GetHandle()};
  auto pane = pane_manager()->CreatePane(kAgentIdA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = pane_manager()->GetWebContents(pane->pane_id);
  ASSERT_TRUE(content::WaitForLoadStop(wc));

  ASSERT_TRUE(WaitForWebContentsFocused(wc));
  ASSERT_TRUE(WaitForPromptFocused(wc));

  // Verify FocusManager stayed in sync with native focus by clicking back into
  // the omnibox (works for both Views and WebUI toolbars).
  RunTestSequence(
      PollState(kOmniboxFocused,
                [this]() {
                  return ui_test_utils::IsViewFocused(browser(),
                                                      VIEW_ID_OMNIBOX);
                }),
#if BUILDFLAG(IS_WIN)
      // On Windows, `ui_controls::SendMouseEventsNotifyWhenDone()`
      // waits on a thread-local `WH_MOUSE` hook for `WM_LBUTTONUP`
      // without the occluding-window fallback or watchdog used by
      // `SendMouseMoveImpl()`, which can hang on cold bots.
      // Dispatch through the root `EventSink` instead to keep
      // hit-testing and click handling.
      WithElement(kOmniboxElementId,
                  [this](ui::TrackedElement* el) {
                    BrowserView* browser_view =
                        BrowserView::GetBrowserViewForBrowser(browser());
                    ui::test::EventGenerator generator(
                        views::GetRootWindow(browser_view->GetWidget()),
                        browser_view->GetNativeWindow());
                    generator.MoveMouseTo(el->GetScreenBounds().CenterPoint());
                    generator.ClickLeftButton();
                  }),
#else
                  MoveMouseTo(kOmniboxElementId), ClickMouse(),
#endif
      WaitForState(kOmniboxFocused, true));
  EXPECT_TRUE(
      base::test::RunUntil([wc]() { return !HasRenderWidgetFocus(wc); }));
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorInteractiveTest,
                       BindToTabsRestoresHiddenPaneAndFiresWindowFocus) {
  views::WebView* contents_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetActiveContentsWebView();
  ASSERT_NE(nullptr, contents_view);
  contents_view->RequestFocus();
  ASSERT_TRUE(WaitForWebContentsFocused(contents_view->web_contents()));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  AgentPaneInfo pane =
      CreateLoadedHiddenPane(kAgentIdA, "agent-a.example", "/onfocus");
  content::WebContents* wc = pane_manager()->GetWebContents(pane.pane_id);
  EXPECT_FALSE(HasRenderWidgetFocus(wc));

  ASSERT_TRUE(pane_manager()
                  ->BindToTabs(kAgentIdA, pane.pane_id, {tab->GetHandle()})
                  .has_value());
  EXPECT_TRUE(WaitForWebContentsFocused(wc));
  EXPECT_TRUE(WaitForPromptFocused(wc));
  EXPECT_GT(content::EvalJs(wc, "window.focusCount").ExtractInt(), 0);

  // Unbinding the focused pane clears focus before `SetWebContents(nullptr)` so
  // `SidePanelCoordinator::Close()` restores focus to the active tab.
  ASSERT_TRUE(
      pane_manager()->BindToTabs(kAgentIdA, pane.pane_id, {}).has_value());
  EXPECT_TRUE(WaitForWebContentsFocused(tab->GetContents()));
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorInteractiveTest,
                       InPlacePaneSwapFocusesReplacement) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip->GetActiveTab();
  // Keep `pane_a` bound to a second background tab so displacing `tab` does not
  // detach `pane_a`'s `WebContents` before the swap; otherwise `HasFocus()` is
  // already cleared and `OnFocus()`-after-`WasShown()` is not exercised.
  tab_strip->AppendWebContents(
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile())),
      /*foreground=*/false);
  tabs::TabInterface* bg_tab = tab_strip->GetTabAtIndex(1);
  ASSERT_EQ(tab, tab_strip->GetActiveTab());

  AgentPaneInfo pane_a =
      CreateLoadedHiddenPane(kAgentIdA, "agent-a.example", "/onfocus");
  AgentPaneInfo pane_b =
      CreateLoadedHiddenPane(kAgentIdB, "agent-b.example", "/onfocus");
  content::WebContents* wc_a = pane_manager()->GetWebContents(pane_a.pane_id);
  content::WebContents* wc_b = pane_manager()->GetWebContents(pane_b.pane_id);

  ASSERT_TRUE(pane_manager()
                  ->BindToTabs(kAgentIdA, pane_a.pane_id,
                               {tab->GetHandle(), bg_tab->GetHandle()})
                  .has_value());
  ASSERT_TRUE(WaitForWebContentsFocused(wc_a));
  ASSERT_TRUE(WaitForPromptFocused(wc_a));

  // Swap directly while focus is already inside `AgentPaneWebView`, so
  // `AgentPaneWebView::SetPaneWebContents()` must re-run `OnFocus()` after
  // `WasShown()` on the newly visible hidden `WebContents`.
  ASSERT_TRUE(pane_manager()
                  ->BindToTabs(kAgentIdB, pane_b.pane_id, {tab->GetHandle()})
                  .has_value());
  EXPECT_TRUE(WaitForWebContentsFocused(wc_b));
  EXPECT_TRUE(WaitForPromptFocused(wc_b));
  EXPECT_FALSE(HasRenderWidgetFocus(wc_a));
}

IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorInteractiveTest,
                       BindToTabsOnInactiveWindowStoresFocusWithoutActivating) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  BrowserWindowInterface* other_browser = OpenAndActivateSecondBrowser();
  BrowserView* other_view =
      BrowserView::GetBrowserViewForBrowser(other_browser);

  AgentPaneInfo pane =
      CreateLoadedHiddenPane(kAgentIdA, "agent-a.example", "/onfocus");
  content::WebContents* wc = pane_manager()->GetWebContents(pane.pane_id);
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  auto* focus_helper =
      ChromeWebContentsViewFocusHelper::FromWebContents(tab->GetContents());
  ASSERT_NE(nullptr, focus_helper);

  {
    ActivationRecorder recorder(browser_view->GetWidget());
    ASSERT_TRUE(pane_manager()
                    ->BindToTabs(kAgentIdA, pane.pane_id, {tab->GetHandle()})
                    .has_value());

    // The inactive window stays inactive, and focus is stored on the pane until
    // the user activates that window.
    auto* stored_web_view =
        views::AsViewClass<views::WebView>(focus_manager->GetStoredFocusView());
    ASSERT_NE(nullptr, stored_web_view);
    EXPECT_EQ(wc, stored_web_view->web_contents());
    EXPECT_EQ(stored_web_view, focus_helper->GetStoredFocus());

    // Unbinding while inactive clears stored panel focus without triggering
    // `ClearNativeFocus()` or post-close tab focus restore.
    ASSERT_TRUE(
        pane_manager()->BindToTabs(kAgentIdA, pane.pane_id, {}).has_value());
    EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
    EXPECT_EQ(nullptr, focus_manager->GetStoredFocusView());

    // Re-bind, move stored focus to the side panel's resize area (a sibling of
    // `AgentSidePanelView`), and unbind while inactive.
    ASSERT_TRUE(pane_manager()
                    ->BindToTabs(kAgentIdA, pane.pane_id, {tab->GetHandle()})
                    .has_value());
    EXPECT_EQ(focus_manager->GetStoredFocusView(),
              focus_helper->GetStoredFocus());
    views::View* resize_area =
        views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
            kSidePanelResizeAreaElementId,
            views::ElementTrackerViews::GetContextForView(browser_view));
    ASSERT_NE(nullptr, resize_area);
    focus_manager->SetStoredFocusView(resize_area);
    ASSERT_TRUE(
        pane_manager()->BindToTabs(kAgentIdA, pane.pane_id, {}).has_value());
    EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
    EXPECT_EQ(nullptr, focus_manager->GetStoredFocusView());

    // Replacing another inactive side panel holding stored focus must also stay
    // inactive and store focus on the incoming pane.
    SidePanelUI::ShowOptions no_focus(
        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
    no_focus.focus_on_show = false;
    no_focus.suppress_animations = true;
    side_panel_ui->Show(SidePanelEntryId::kBookmarks, no_focus);
    ASSERT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kBookmarks)));
    focus_manager->SetStoredFocusView(resize_area);
    ASSERT_TRUE(pane_manager()
                    ->BindToTabs(kAgentIdA, pane.pane_id, {tab->GetHandle()})
                    .has_value());
    ASSERT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kAgentPane)));
    auto* rebound_web_view =
        views::AsViewClass<views::WebView>(focus_manager->GetStoredFocusView());
    ASSERT_NE(nullptr, rebound_web_view);
    EXPECT_EQ(wc, rebound_web_view->web_contents());
    EXPECT_EQ(rebound_web_view, focus_helper->GetStoredFocus());

    // Round-trip a native pointer event to the foreground window before
    // checking `recorder` so queued async activation requests are observed.
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
        other_view->GetBoundsInScreen().CenterPoint(),
        other_view->GetWidget()->GetNativeWindow()));
    EXPECT_FALSE(recorder.activated());
    EXPECT_FALSE(browser_view->IsActive());
    EXPECT_TRUE(other_view->IsActive());
  }

  CloseForegroundBrowserAndWaitForMainActive(other_browser);
  EXPECT_TRUE(WaitForWebContentsFocused(wc));
  EXPECT_TRUE(WaitForPromptFocused(wc));
  // Even without an armed `restore_focus_on_activation_` flag, activation
  // clears the per-tab mirror so a later `RestoreFocus()` cannot reuse it.
  EXPECT_EQ(nullptr, focus_helper->GetStoredFocus());
}

// Regression test for crbug.com/593046030: detaching the active tab via
// `CreatePaneFromTab()` in an inactive window switches the active tab and arms
// `BrowserView::restore_focus_on_activation_`. Verifies the window stays
// inactive, deferred focus is mirrored to the target tab's focus helper,
// subsequent activation focuses the pane and its prompt input, and the per-tab
// mirror is cleared afterward.
IN_PROC_BROWSER_TEST_F(AgentSidePanelCoordinatorInteractiveTest,
                       CreatePaneFromTabOnInactiveWindowFocusesOnActivation) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* target_tab = tab_strip->GetActiveTab();
  auto* target_helper = ChromeWebContentsViewFocusHelper::FromWebContents(
      target_tab->GetContents());
  ASSERT_NE(nullptr, target_helper);

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("agent-a.example", "/onfocus"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  tabs::TabInterface* source_tab = tab_strip->GetActiveTab();
  ASSERT_NE(target_tab, source_tab);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  BrowserWindowInterface* other_browser = OpenAndActivateSecondBrowser();
  BrowserView* other_view =
      BrowserView::GetBrowserViewForBrowser(other_browser);

  CreatePaneFromTabOptions opts;
  opts.target_tabs = {target_tab->GetHandle()};
  std::string pane_id;
  {
    ActivationRecorder recorder(browser_view->GetWidget());
    // Detaching the active `source_tab` switches to `target_tab` while inactive
    // and arms `BrowserView::restore_focus_on_activation_`.
    base::expected<AgentPaneInfo, std::string> pane =
        pane_manager()->CreatePaneFromTab(kAgentIdA, source_tab->GetHandle(),
                                          std::move(opts));
    ASSERT_TRUE(pane.has_value()) << pane.error();
    pane_id = pane->pane_id;
    EXPECT_EQ(target_tab, tab_strip->GetActiveTab());
    // Flush queued input/events to `other_view` before checking `recorder`.
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
        other_view->GetBoundsInScreen().CenterPoint(),
        other_view->GetWidget()->GetNativeWindow()));
    EXPECT_FALSE(recorder.activated());
    EXPECT_FALSE(browser_view->IsActive());
    EXPECT_TRUE(other_view->IsActive());
    EXPECT_NE(nullptr, target_helper->GetStoredFocus());
    EXPECT_EQ(browser_view->GetFocusManager()->GetStoredFocusView(),
              target_helper->GetStoredFocus());
  }

  content::WebContents* wc = pane_manager()->GetWebContents(pane_id);
  ASSERT_NE(nullptr, wc);
  CloseForegroundBrowserAndWaitForMainActive(other_browser);
  EXPECT_TRUE(WaitForWebContentsFocused(wc));
  EXPECT_TRUE(WaitForPromptFocused(wc));
  EXPECT_EQ(nullptr, target_helper->GetStoredFocus());
}

// Regression test for crbug.com/593046030: replacing the agent side panel while
// the window is inactive clears the per-tab focus mirror via
// `ResetStoredFocusIfMatching()` so re-showing the cached view without focus
// does not resurrect the stale stored view or pull focus on activation.
IN_PROC_BROWSER_TEST_F(
    AgentSidePanelCoordinatorInteractiveTest,
    ReplacingPanelWhileInactiveClearsDeferredPaneFocusMirror) {
  tabs::TabInterface* target_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  auto* target_helper = ChromeWebContentsViewFocusHelper::FromWebContents(
      target_tab->GetContents());
  ASSERT_NE(nullptr, target_helper);
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  BrowserWindowInterface* other_browser = OpenAndActivateSecondBrowser();

  AgentPaneInfo pane =
      CreateLoadedHiddenPane(kAgentIdA, "agent-a.example", "/onfocus");
  content::WebContents* wc = pane_manager()->GetWebContents(pane.pane_id);
  ASSERT_NE(nullptr, wc);
  ASSERT_TRUE(
      pane_manager()
          ->BindToTabs(kAgentIdA, pane.pane_id, {target_tab->GetHandle()})
          .has_value());
  views::ViewTracker pending_web_view_tracker(target_helper->GetStoredFocus());
  ASSERT_NE(nullptr, pending_web_view_tracker.view());

  // Replace with Bookmarks while inactive so `AgentSidePanelView` stays cached
  // instead of being destroyed and `OnEntryWillHide()` clears the mirror.
  SidePanelUI::ShowOptions no_focus(
      SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  no_focus.focus_on_show = false;
  no_focus.suppress_animations = true;
  side_panel_ui->Show(SidePanelEntryId::kBookmarks, no_focus);
  ASSERT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kBookmarks)));
  ASSERT_NE(nullptr, pending_web_view_tracker.view());

  // Re-show the same cached view with `kPreserve` so it becomes focusable again
  // without storing focus; `GetStoredFocus()` is null only if it was cleared.
  AgentPaneHost::From(browser())->SyncSidePanelToActiveTab(
      AgentPaneFocusBehavior::kPreserve);
  ASSERT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));
  ASSERT_NE(nullptr, pending_web_view_tracker.view());
  EXPECT_TRUE(pending_web_view_tracker.view()->IsFocusable());
  EXPECT_EQ(nullptr, target_helper->GetStoredFocus());
  EXPECT_EQ(nullptr, browser_view->GetFocusManager()->GetStoredFocusView());

  // Restore focus to `target_tab` on activation and confirm the pane stays out.
  browser_view->GetFocusManager()->SetStoredFocusView(
      browser_view->GetActiveContentsWebView());
  CloseForegroundBrowserAndWaitForMainActive(other_browser);
  EXPECT_TRUE(WaitForWebContentsFocused(target_tab->GetContents()));
  EXPECT_FALSE(HasRenderWidgetFocus(wc));
}

}  // namespace
}  // namespace agents
