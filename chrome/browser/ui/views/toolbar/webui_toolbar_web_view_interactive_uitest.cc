// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_action_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabrestore.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/focus/browser_focus_controller.h"
#include "chrome/browser/ui/initial_webui/initial_webui_manager.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_focus_test_utils.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view_base.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/toolbar_action_hover_card_bubble_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_action_hover_card_controller.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/contextual_tasks/public/features.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/extension_action_manager.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/test_extension_dir.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/widget_focus_observer.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/non_client_view.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace {

// Owns a client-owned test bubble dialog and its widget so the widget is
// destroyed before the delegate.
struct TestAnchoredBubble {
  explicit TestAnchoredBubble(views::BubbleAnchor anchor)
      : host(std::make_unique<views::BubbleDialogModelHost>(
            ui::DialogModel::Builder()
                .DisableCloseOnDeactivate()
                .AddOkButton(base::DoNothing())
                .Build(),
            anchor,
            views::BubbleBorder::Arrow::TOP_RIGHT,
            /*autosize=*/true,
            /*owned_by_widget=*/false)),
        widget(views::BubbleDialogDelegate::CreateBubble(host.get())) {
    views::test::WidgetVisibleWaiter waiter(widget.get());
    widget->Show();
    waiter.Wait();
  }

  std::unique_ptr<views::BubbleDialogModelHost> host;
  std::unique_ptr<views::Widget> widget;
};

void VerifyFocusDialogHotkeyFocusesBubble(BrowserWindowInterface* browser,
                                          BrowserView* browser_view,
                                          AppMenuControl* app_menu_control,
                                          TestAnchoredBubble& bubble) {
  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForView(browser_view);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
               kToolbarAppMenuButtonElementId, context) != nullptr;
  }));

  EXPECT_EQ(app_menu_control->GetDialogDelegate(), bubble.host.get());

  views::FocusManager* const focus_manager = bubble.widget->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  views::View* const initially_focused_view =
      bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(initially_focused_view);

  focus_manager->ClearFocus();
  EXPECT_FALSE(initially_focused_view->HasFocus());

  BrowserFocusController::From(browser)->FocusInactivePopupForAccessibility();
  EXPECT_TRUE(initially_focused_view->HasFocus());
}

std::string GetPinnedButtonJS(
    toolbar_ui_api::mojom::PinnedToolbarAction action) {
  return base::StringPrintf(R"(
    ((action) => {
      const app = document.querySelector('toolbar-app');
      if (!app) return null;
      const pinnedToolbarActions =
        app.shadowRoot.querySelector('#pinnedToolbarActions');
      if (!pinnedToolbarActions) return null;
      const container = pinnedToolbarActions.shadowRoot;
      if (!container) return null;
      const actionEl =
        Array.from(container.querySelectorAll('pinned-toolbar-action'))
             .find(el => el.state && el.state.action === action);
      if (!actionEl) return null;
      return actionEl.shadowRoot.querySelector('toolbar-chip-button');
    })(%d)
  )",
                            static_cast<int>(action));
}

}  // namespace

class WebUIToolbarWebViewInteractiveTest : public InteractiveBrowserTest {
 public:
  WebUIToolbarWebViewInteractiveTest() {
    // Disable kExtensionsPinnedByDefault to prevent test extensions from being
    // pinned automatically upon installation. This avoids a DCHECK crash when
    // the test subsequently tries to pin them manually.
    // Disable kOmniboxEverywhere (enabled by the field trial testing config on
    // macOS and Windows), whose post-startup status tray icon intermittently
    // hangs in AppKit on macOS 26 during test setup (crbug.com/585197086).
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIReloadButton,
         features::kWebUILocationBar, features::kWebUIBackForwardButton,
         features::kWebUIAppMenuButton, features::kWebUIPinnedToolbarActions,
         features::kWebUIExtensionsContainer,
         features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2},
        /*disabled_features=*/{features::kExtensionsPinnedByDefault,
                               omnibox::kOmniboxEverywhere});
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
  }

  auto CheckElementIsCentered(ui::ElementIdentifier webview_id,
                              const DeepQuery& query) {
    return CheckJsResultAt(
        webview_id, query,
        "el => Math.abs(el.getBoundingClientRect().top - (window.innerHeight "
        "- el.getBoundingClientRect().bottom)) <= 1",
        true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       LocationIconOpensPageInfo) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebUIToolbarWebViewId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kInstrumentedWebViewId);
  WaitForInitialWebUIToolbar(browser());
  RunTestSequence(
      WaitForShow(kWebUIToolbarElementIdentifier),
      WithView(kWebUIToolbarElementIdentifier,
               [](WebUIToolbarWebView* parent) {
                 parent->GetWebViewForTesting()->SetProperty(
                     views::kElementIdentifierKey, kInstrumentedWebViewId);
               }),
      InstrumentNonTabWebView(kWebUIToolbarWebViewId, kInstrumentedWebViewId,
                              /*wait_for_ready=*/true),
      ExecuteJsAt(
          kWebUIToolbarWebViewId,
          DeepQuery{"toolbar-app", "location-bar", "location-icon", "#button"},
          "el => el.click()"),
      WaitForShow(PageInfoBubbleViewBase::kPageInfoBubbleElementIdentifier));
}

// Verifies the vertical layout alignment of the WebUI toolbar when maximized.
// In maximized/fullscreen mode:
// 1. The WebUIToolbarWebView should remain centered and limited to the content
// height.
// 2. All WebUI elements (Back, Reload, Location Bar, Pinned actions, App Menu)
//    should be vertically centered relative to the WebUI viewport.
// 3. The container itself is centered in the toolbar (y = (parent_height -
// height) / 2 in C++).
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       MaximizedLayoutAlignment) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebUIToolbarWebViewId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kInstrumentedWebViewId);

  // Make a test extension
  extensions::TestExtensionDir extension_dir;
  extension_dir.WriteManifest(R"({
    "name": "Test Extension",
    "version": "1.0",
    "manifest_version": 3,
    "action": {}
  })");
  extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
  scoped_refptr<const extensions::Extension> extension =
      loader.LoadExtension(extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Pin the extension to make it visible in the toolbar.
  ToolbarActionsModel::Get(browser()->GetProfile())
      ->SetActionVisibility(extension->id(), true);

  PinnedToolbarActionsModel::Get(browser()->GetProfile())
      ->UpdatePinnedState(kActionPrint, true);
  WaitForInitialWebUIToolbar(browser());

  RunTestSequence(
      WaitForShow(kWebUIToolbarElementIdentifier),
      WithView(kWebUIToolbarElementIdentifier,
               [](WebUIToolbarWebView* parent) {
                 parent->GetWebViewForTesting()->SetProperty(
                     views::kElementIdentifierKey, kInstrumentedWebViewId);
                 parent->GetWidget()->Maximize();
               }),
      // Wait for the window to actually maximize.
      PollUntil(
          [this]() {
            return browser()->GetWindow() &&
                   browser()->GetWindow()->IsMaximized();
          },
          "Wait for window to maximize"),
      // Verify C++ side centering.
      CheckView(kWebUIToolbarElementIdentifier,
                [](WebUIToolbarWebView* view) {
                  return view->bounds().y() ==
                         (view->parent()->height() - view->bounds().height()) /
                             2;
                }),
      InstrumentNonTabWebView(kWebUIToolbarWebViewId, kInstrumentedWebViewId,
                              /*wait_for_ready=*/true),
      // Verify WebUI elements are vertically centered in the viewport.
      CheckElementIsCentered(kWebUIToolbarWebViewId,
                             DeepQuery{"toolbar-app", "#reload"}),
      CheckElementIsCentered(kWebUIToolbarWebViewId,
                             DeepQuery{"toolbar-app", "#back"}),
      CheckElementIsCentered(kWebUIToolbarWebViewId,
                             DeepQuery{"toolbar-app", "#location-bar"}),
      CheckElementIsCentered(kWebUIToolbarWebViewId,
                             DeepQuery{"toolbar-app", "#app-menu"}),
      CheckElementIsCentered(
          kWebUIToolbarWebViewId,
          DeepQuery{"toolbar-app", "#extensions", "webui-toolbar-extension"}),
      CheckElementIsCentered(kWebUIToolbarWebViewId,
                             DeepQuery{"toolbar-app", "#pinnedToolbarActions",
                                       "pinned-toolbar-action"}));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest, FocusReloadButton) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebUIToolbarWebViewId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kInstrumentedWebViewId);
  WaitForInitialWebUIToolbar(browser());
  RunTestSequence(
      WaitForShow(kWebUIToolbarElementIdentifier),
      WithView(kWebUIToolbarElementIdentifier,
               [](WebUIToolbarWebView* parent) {
                 parent->GetWebViewForTesting()->SetProperty(
                     views::kElementIdentifierKey, kInstrumentedWebViewId);
               }),
      InstrumentNonTabWebView(kWebUIToolbarWebViewId, kInstrumentedWebViewId,
                              /*wait_for_ready=*/true),
      Do([this]() {
        chrome::BrowserCommandController::From(browser())->ExecuteCommand(
            IDC_FOCUS_TOOLBAR);
      }),
      WaitForJsResult(kWebUIToolbarWebViewId,
                      "() => {"
                      "  let active = document.activeElement;"
                      "  while (active && active.shadowRoot && "
                      "active.shadowRoot.activeElement) {"
                      "    active = active.shadowRoot.activeElement;"
                      "  }"
                      "  return active ? active.ariaLabel : null;"
                      "}",
                      l10n_util::GetStringUTF8(IDS_ACCNAME_RELOAD)));
}

// A focus request that could not be delivered (here: the WebView was hidden
// and so not focusable) must be dropped once it is clear that focus is not
// going to come back to the WebView on its own, rather than left pending and
// fired on some unrelated later focus of the WebView.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       StaleFocusRequestDropped) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  WebUIToolbarWebView* const toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(toolbar);
  views::WebView* const web_view = toolbar->GetWebViewForTesting();
  ASSERT_TRUE(web_view);
  views::FocusManager* const focus_manager = web_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  // Put views focus on some other view, so that the stored focus view is not
  // the WebView either.
  views::View* const contents_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->contents_web_view_for_testing();
  ASSERT_TRUE(contents_view);
  contents_view->RequestFocus();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return contents_view->HasFocus(); }));
  ASSERT_FALSE(web_view->HasFocus());

  web_view->SetVisible(false);
  ASSERT_FALSE(web_view->IsFocusable());

  static_cast<WebUIToolbarControlDelegate*>(toolbar)->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar);

  // `RequestFocus()` was a silent no-op, focus is still elsewhere and not set
  // to return to the WebView: the request is stale and gone.
  EXPECT_FALSE(web_view->HasFocus());
  EXPECT_TRUE(contents_view->HasFocus());
  EXPECT_FALSE(toolbar->HasPendingFocusRequestForTesting());

  // Focusing the WebView later must not resurrect the dropped request.
  web_view->SetVisible(true);
  web_view->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  EXPECT_FALSE(toolbar->HasPendingFocusRequestForTesting());
}

// A focus request must survive views focus being merely cleared:
// `FocusManager::ClearFocus()` keeps the WebView as the stored focus view, so
// focus comes back to it (e.g. on the next activation) and the request is
// delivered then.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       FocusRequestKeptWhileFocusCleared) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  WebUIToolbarWebView* const toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(toolbar);
  views::WebView* const web_view = toolbar->GetWebViewForTesting();
  ASSERT_TRUE(web_view);
  views::FocusManager* const focus_manager = web_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  web_view->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  focus_manager->ClearFocus();
  ASSERT_FALSE(web_view->HasFocus());
  ASSERT_EQ(focus_manager->GetStoredFocusView(), web_view);

  // Make the WebView temporarily unfocusable so that `RequestFocus()` inside
  // `OnFocusRequested()` cannot just grant focus synchronously.
  web_view->SetVisible(false);
  static_cast<WebUIToolbarControlDelegate*>(toolbar)->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar);
  EXPECT_FALSE(web_view->HasFocus());
  EXPECT_TRUE(toolbar->HasPendingFocusRequestForTesting());

  // Focus coming back to the WebView delivers the request once any pending
  // state push completes.
  web_view->SetVisible(true);
  ASSERT_TRUE(focus_manager->RestoreFocusedView());
  ASSERT_TRUE(web_view->HasFocus());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !toolbar->HasPendingFocusRequestForTesting(); }));
}

// A focus request made while a state push is pending waits for that push
// instead of flushing synchronously, and subsequent state updates do not push
// the already-posted push further back.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       FocusRequestWaitsForPendingStatePushWithoutRedeferring) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  WebUIToolbarWebView* const toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(toolbar);
  views::WebView* const web_view = toolbar->GetWebViewForTesting();
  ASSERT_TRUE(web_view);
  auto* const delegate = static_cast<WebUIToolbarControlDelegate*>(toolbar);

  web_view->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  toolbar->FlushPendingToolbarState();
  ASSERT_FALSE(toolbar->HasPendingFocusRequestForTesting());

  auto toggle_aim_focus_ring = [&]() {
    auto flags =
        delegate->GetState().location_bar_state->location_bar_flags->Clone();
    flags->force_aim_button_focus_ring = !flags->force_aim_button_focus_ring;
    delegate->OnLocationBarFlagsChanged(std::move(flags));
  };

  toggle_aim_focus_ring();
  delegate->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar);
  EXPECT_TRUE(toolbar->HasPendingFocusRequestForTesting());

  // Queue a quit task behind the already-posted state push, then trigger
  // another state update. Because a focus request is waiting on the push, the
  // push must not be cancelled and re-posted behind the quit task.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  toggle_aim_focus_ring();
  EXPECT_TRUE(toolbar->HasPendingFocusRequestForTesting());

  run_loop.Run();
  EXPECT_FALSE(toolbar->HasPendingFocusRequestForTesting());
}

// Switching back to a tab whose stored focus is the location bar must wait for
// the coalesced `ToolbarState` push (including the new `tab_switch_version` and
// post-location-bar command state such as the back button) instead of
// synchronously flushing an intermediate state ahead of
// `OnFocusRequested(kLocationBar)`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       FocusedTabSwitchFlushesCompleteStateBeforeFocus) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  ASSERT_TRUE(embedded_test_server()->Start());

  WebUIToolbarWebView* const toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(toolbar);
  views::WebView* const web_view = toolbar->GetWebViewForTesting();
  ASSERT_TRUE(web_view);
  content::WebContents* const toolbar_contents = web_view->GetWebContents();
  ASSERT_TRUE(toolbar_contents);
  LocationBar* const location_bar =
      BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBar();
  ASSERT_TRUE(location_bar);
  auto* const delegate = static_cast<WebUIToolbarControlDelegate*>(toolbar);

  // Give tab 0 a back-navigation entry so its back button is enabled once
  // `Browser::OnActiveTabChanged()` finishes updating commands.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title2.html")));
  ASSERT_TRUE(delegate->GetState()
                  .back_forward_control_state->back_button_state->enabled);

  // Focus the location bar so `ChromeWebContentsViewFocusHelper::StoreFocus()`
  // sees `IsFocusWithin()` and restores focus to `web_view` when tab 0 is
  // reactivated.
  location_bar->FocusLocation(/*is_user_initiated=*/false,
                              /*clear_focus_if_failed=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return web_view->HasFocus() && location_bar->IsFocusWithin(); }));

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title3.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  toolbar->FlushPendingToolbarState();
  ASSERT_FALSE(delegate->GetState()
                   .back_forward_control_state->back_button_state->enabled);

  const uint32_t prev_version =
      delegate->GetState()
          .location_bar_state->omnibox_view_state->tab_switch_version;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(toolbar_contents,
                           content::JsReplace(
                               R"JS(
                   (() => {
                     const state = document.querySelector('toolbar-app')
                         ?.shadowRoot?.querySelector('#location-bar')
                         ?.shadowRoot?.querySelector('#omnibox')
                         ?.browserOmniboxState;
                     return Boolean(
                         state && state.tabSwitchVersion === $1 &&
                         state.formattedFullUrl.includes('title3.html'));
                   })()
                   )JS",
                               base::checked_cast<int>(prev_version)))
        .ExtractBool();
  }));

  ASSERT_TRUE(content::ExecJs(
      toolbar_contents,
      content::JsReplace(
          R"JS(
          (() => {
            window.__tabSwitchEvents = [];
            const proxy =
                document.querySelector('toolbar-app').browserProxyForTesting;
            proxy.callbackRouter.onToolbarStateChanged.addListener(
                (_, state) => {
                  const ov = state.locationBarState.omniboxViewState;
                  window.__tabSwitchEvents.push({
                    type: 'state',
                    url: ov.formattedFullUrl,
                    tabSwitchVersion: ov.tabSwitchVersion,
                    backEnabled:
                        state.backForwardControlState.backButtonState.enabled,
                  });
                });
            proxy.addFocusRequestListener(target => {
              if (target === $1) {
                window.__tabSwitchEvents.push({type: 'focus'});
              }
            });
          })()
          )JS",
          static_cast<int>(
              toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar))));

  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(web_view->HasFocus());
  // The focus request waits for the posted `PushToolbarState()` rather than
  // synchronously flushing mid-switch.
  EXPECT_TRUE(toolbar->HasPendingFocusRequestForTesting());
  ASSERT_TRUE(delegate->GetState()
                  .back_forward_control_state->back_button_state->enabled);

  const uint32_t expected_version =
      delegate->GetState()
          .location_bar_state->omnibox_view_state->tab_switch_version;
  ASSERT_GT(expected_version, prev_version);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !toolbar->HasPendingFocusRequestForTesting() &&
           content::EvalJs(
               toolbar_contents,
               "window.__tabSwitchEvents.some(e => e.type === 'focus')")
               .ExtractBool();
  }));

  const std::string events_json =
      content::EvalJs(toolbar_contents,
                      "JSON.stringify(window.__tabSwitchEvents)")
          .ExtractString();
  EXPECT_TRUE(content::EvalJs(toolbar_contents,
                              content::JsReplace(
                                  R"JS(
              (() => {
                const events = window.__tabSwitchEvents;
                const focusIdx = events.findIndex(e => e.type === 'focus');
                const firstTab0Idx = events.findIndex(
                    e => e.type === 'state' && e.url.includes('title2.html'));
                if (firstTab0Idx < 0 || focusIdx < 0 ||
                    firstTab0Idx >= focusIdx) {
                  return false;
                }
                return events.every(
                    e => e.type !== 'state' || !e.url.includes('title2.html') ||
                         (e.tabSwitchVersion >= $1 && e.backEnabled === true));
              })()
              )JS",
                                  base::checked_cast<int>(expected_version)))
                  .ExtractBool())
      << "Observed events: " << events_json;
}

// If a pending focus request was kept because `web_view` was the stored focus
// view, but before `web_view` regains focus something else replaces or clears
// the stored focus view, the request is stale and must be dropped rather than
// firing on a later unrelated focus of `web_view`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       PendingFocusRequestDroppedWhenStoredFocusLost) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  WebUIToolbarWebView* const toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(toolbar);
  views::WebView* const web_view = toolbar->GetWebViewForTesting();
  ASSERT_TRUE(web_view);
  views::FocusManager* const focus_manager = web_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  views::View* const contents_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->contents_web_view_for_testing();
  ASSERT_TRUE(contents_view);

  // Queue a pending focus request waiting on stored focus in `web_view`.
  web_view->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  focus_manager->ClearFocus();
  web_view->SetVisible(false);
  static_cast<WebUIToolbarControlDelegate*>(toolbar)->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar);
  web_view->SetVisible(true);
  ASSERT_TRUE(toolbar->HasPendingFocusRequestForTesting());
  ASSERT_EQ(focus_manager->GetStoredFocusView(), web_view);

  // Case 1: Stored focus moves to another view before restoration. Restoring
  // focus to that other view must drop the pending request.
  focus_manager->SetStoredFocusView(contents_view);
  ASSERT_TRUE(focus_manager->RestoreFocusedView());
  EXPECT_TRUE(contents_view->HasFocus());
  EXPECT_FALSE(toolbar->HasPendingFocusRequestForTesting());

  // Case 2: Stored focus is cleared without focusing another view, and later
  // `web_view` is focused directly (e.g. a user click). The stale request must
  // be dropped before `OnInternalWebViewFocused()` runs rather than delivered
  // to the WebUI.
  web_view->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  // Any focus request legitimately delivered to the WebUI so far (e.g. the
  // browser focusing the location bar for the initial about:blank tab once
  // `web_view` first gained focus above) travels over mojo. Make sure the page
  // has processed it before blurring, otherwise it would land after the blur
  // and leave the input focused, making the final check below fail.
  ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
  // Blur whatever is focused in the page so the final check below starts from
  // an unfocused input. `blur()` drops focus synchronously and nothing in the
  // toolbar WebUI refocuses on blur/focusout, so there is nothing to verify
  // here; if the input were still focused, the final check would catch it.
  ASSERT_TRUE(content::ExecJs(web_view->web_contents(), R"(
    (() => {
      let active = document.activeElement;
      while (active && active.shadowRoot && active.shadowRoot.activeElement) {
        active = active.shadowRoot.activeElement;
      }
      if (active) {
        active.blur();
      }
    })()
  )"));
  focus_manager->ClearFocus();
  web_view->SetVisible(false);
  static_cast<WebUIToolbarControlDelegate*>(toolbar)->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar);
  web_view->SetVisible(true);
  ASSERT_TRUE(toolbar->HasPendingFocusRequestForTesting());

  focus_manager->SetStoredFocusView(nullptr);
  web_view->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  EXPECT_FALSE(toolbar->HasPendingFocusRequestForTesting());
  ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
  EXPECT_EQ("", content::EvalJs(web_view->web_contents(), R"(
              (() => {
                let active = document.activeElement;
                while (active && active.shadowRoot &&
                       active.shadowRoot.activeElement) {
                  active = active.shadowRoot.activeElement;
                }
                return active && active.id === 'input' ? active.id : '';
              })()
            )"));
}

// A focus request made while the widget is inactive must not be dropped:
// `RequestFocus()` only stores the WebView as the view to focus on activation,
// so the request has to stay pending until the WebView actually gains views
// focus, at which point it is handed to the WebUI.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       FocusRequestKeptWhileWidgetInactive) {
#if BUILDFLAG(IS_OZONE)
  // The test re-activates `browser()` after another window took activation.
  // Wayland does not support programmatic window activation, so
  // `BringBrowserWindowToFront()` would never return there.
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Wayland doesn't support programmatic window activation";
  }
#endif

  WaitForInitialWebUIToolbar(browser());

  WebUIToolbarWebView* const toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(toolbar);
  views::WebView* const web_view = toolbar->GetWebViewForTesting();
  ASSERT_TRUE(web_view);
  views::FocusManager* const focus_manager = web_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  views::Widget* const widget = web_view->GetWidget();
  ASSERT_TRUE(widget);

  // Deactivate the browser window by activating another one. Losing activation
  // stores the focused view and clears views focus
  // (`FocusManager::StoreFocusedView()`), so the WebView loses focus without
  // any explicit `ClearFocus()`. Don't call `FocusManager::ClearFocus()` here:
  // it also clears native focus, which on Windows is `::SetFocus(hwnd)` and
  // re-activates the browser window, restoring focus to the WebView.
  BrowserWindowInterface* const other =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(
          browser()->GetProfile());
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !widget->IsActive() && !web_view->HasFocus(); }));

  static_cast<WebUIToolbarControlDelegate*>(toolbar)->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar);

  // `RequestFocus()` on an inactive widget stores the view and asks the widget
  // to activate. Activation may complete synchronously on some platforms, in
  // which case the WebView is focused and the request is flushed once any
  // pending state push (such as `controls_appear_inactive`) completes. If the
  // WebView has not gained focus yet, the request must remain pending.
  if (!web_view->HasFocus()) {
    EXPECT_TRUE(toolbar->HasPendingFocusRequestForTesting());
    EXPECT_EQ(focus_manager->GetStoredFocusView(), web_view);
  }

  // Once the window is active, the WebView gets focus, and any pending state
  // push runs, the request is delivered and no longer pending.
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !toolbar->HasPendingFocusRequestForTesting(); }));
}

// Opening a new browser window via the new-window shortcut (Cmd-N on Mac,
// Ctrl-N elsewhere / `IDC_NEW_WINDOW`) requests omnibox focus before the new
// window's toolbar WebUI is initialized and before the window finishes
// activating (and on Mac, across transient native first-responder blurs as the
// WebUI frame swaps in). The pending focus request must survive until the new
// window is active and the toolbar page is ready, leaving the omnibox focused.
// Note: crbug.com/571806192 tracks a separate Mac-specific failure in this
// scenario under additional WebUIToolbar startup/prewarm variations, where
// AppKit's `_selectFirstKeyView` moves focus to `ContentsWebView` while the
// toolbar NSView is still hidden before initial layout.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       NewWindowAcceleratorFocusesOmnibox) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_N, /*control=*/!BUILDFLAG(IS_MAC),
      /*shift=*/false, /*alt=*/false, /*command=*/BUILDFLAG(IS_MAC)));
  BrowserWindowInterface* const new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  ASSERT_NE(new_browser, browser());

  WaitForInitialWebUIToolbar(new_browser);
  ui_test_utils::WaitUntilBrowserBecomeActive(new_browser);

  WebUIToolbarWebView* const new_toolbar = GetWebUIToolbarWebView(new_browser);
  ASSERT_TRUE(new_toolbar);
  views::WebView* const new_web_view = new_toolbar->GetWebViewForTesting();
  ASSERT_TRUE(new_web_view);

  EXPECT_TRUE(omnibox::test::WaitForOmniboxFocus(new_browser, true));
  EXPECT_TRUE(ui_test_utils::IsViewFocused(new_browser, VIEW_ID_OMNIBOX));
  EXPECT_TRUE(new_web_view->HasFocus());
  // Omnibox focus is requested before the new window finishes activating and
  // initializing its toolbar WebUI, so the focus request remains pending until
  // both the toolbar page is initialized and `new_web_view` holds Views focus.
  // Wait for the request to be handed to the WebUI.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !new_toolbar->HasPendingFocusRequestForTesting(); }));
  EXPECT_TRUE(new_web_view->HasFocus());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(new_web_view->web_contents(), R"(
             (() => {
               let active = document.activeElement;
               while (active && active.shadowRoot &&
                      active.shadowRoot.activeElement) {
                 active = active.shadowRoot.activeElement;
               }
               return active ? active.id : '';
             })()
           )")
               .ExtractString() == "input";
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       AppMenuOpensOnArrowKeysAndClearsFocusOnBlur) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  ToolbarView* const toolbar_view = browser_view->toolbar();
  ASSERT_TRUE(toolbar_view);
  AppMenuControl* const app_menu_control =
      browser_view->toolbar_button_provider()->GetAppMenuControl();
  ASSERT_TRUE(app_menu_control);

  // Focus the WebUI app menu button and verify ArrowDown opens the native menu.
  browser_view->FocusAppMenu();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toolbar_view->GetAppMenuFocused(); }));
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_DOWN, /*control=*/false, /*shift=*/false,
      /*alt=*/false, /*command=*/false));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return app_menu_control->IsMenuShowing(); }));
  app_menu_control->CloseMenu();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !app_menu_control->IsMenuShowing(); }));

  // Refocus the WebUI app menu button and verify ArrowUp opens the native menu.
  if (!toolbar_view->GetAppMenuFocused()) {
    browser_view->FocusAppMenu();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return toolbar_view->GetAppMenuFocused(); }));
  }
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_UP, /*control=*/false, /*shift=*/false,
      /*alt=*/false, /*command=*/false));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return app_menu_control->IsMenuShowing(); }));
  app_menu_control->CloseMenu();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !app_menu_control->IsMenuShowing(); }));

  // Moving Views focus away from the toolbar WebView synchronously clears the
  // C++-cached app menu focus state.
  if (!toolbar_view->GetAppMenuFocused()) {
    browser_view->FocusAppMenu();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return toolbar_view->GetAppMenuFocused(); }));
  }
  views::View* const contents_view =
      browser_view->contents_web_view_for_testing();
  ASSERT_TRUE(contents_view);
  contents_view->RequestFocus();
  EXPECT_FALSE(toolbar_view->GetAppMenuFocused());
}

// Focusing the app menu from C++ (e.g. via F10 or Alt) shows a focus ring on
// the app menu button even after a mouse click in the toolbar, and even if the
// button already had focus without a focus ring.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       AppMenuFocusShowsFocusRing) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarAppMenuButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  ASSERT_TRUE(webui_toolbar_view);
  ASSERT_TRUE(web_view);

  content::WebContents* web_contents = web_view->GetWebContents();
  AppMenuControl* app_menu_control = webui_toolbar_view->GetAppMenuControl();
  ASSERT_TRUE(app_menu_control);
  ASSERT_TRUE(WaitForButtonVisible(web_contents, kReloadButtonSelector));

  // Returns whether the innermost focused element is the `<button>` inside
  // `chip_js` (a `toolbar-chip-button` or `cr-icon-button`) and whether it
  // matches `:focus-visible`, as "<focused> <focus-visible>".
  auto get_focus_state = [&](const std::string& chip_js) {
    return content::EvalJs(web_contents, base::StringPrintf(
                                             R"((() => {
                     let el = document.activeElement;
                     while (el?.shadowRoot?.activeElement) {
                       el = el.shadowRoot.activeElement;
                     }
                     const chip = %s;
                     const focused = !!el && !!chip && (el === chip ||
                         el.getRootNode() === chip.shadowRoot);
                     return focused + ' ' + (!!el &&
                         el.matches(':focus-visible'));
                   })())",
                                             chip_js.c_str()))
        .ExtractString();
  };
  const std::string app_menu_js = GetButtonIconJS(kAppMenuButtonSelector);
  const std::string reload_js = GetButtonIconJS(kReloadButtonSelector);

  // Clicks the reload button with the mouse, so that subsequent programmatic
  // focus changes don't match `:focus-visible` by default. The button's
  // pointer handlers are suppressed so that the click only focuses it: an
  // actual reload can briefly disable the button when the navigation finishes
  // while it is hovered, which drops its focus.
  auto click_reload = [&]() {
    ASSERT_TRUE(content::ExecJs(
        web_contents, base::StrCat({R"((() => {
          const host = )",
                                    GetButtonAppJS(kReloadButtonSelector),
                                    R"(;
          for (const type of ['pointerdown', 'pointerup', 'click']) {
            host.addEventListener(type, e => e.stopPropagation(),
                                  {capture: true, once: true});
          }
        })())"})));
    content::EvalJsResult result = content::EvalJs(
        web_contents,
        base::StrCat({reload_js, ".getBoundingClientRect().toJSON()"}));
    ASSERT_TRUE(result.is_ok());
    const base::DictValue& rect = result.ExtractDict();
    const double zoom = blink::ZoomLevelToZoomFactor(
        zoom::ZoomController::GetZoomLevelForWebContents(web_contents));
    const gfx::Point center(
        base::ClampFloor(
            (*rect.FindDouble("left") + *rect.FindDouble("width") / 2) * zoom),
        base::ClampFloor(
            (*rect.FindDouble("top") + *rect.FindDouble("height") / 2) * zoom));
    content::SimulateMouseClickAt(web_contents, 0,
                                  blink::WebMouseEvent::Button::kLeft, center);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return get_focus_state(reload_js) == "true false"; }));
    EXPECT_FALSE(
        browser()->tab_strip_model()->GetActiveWebContents()->IsLoading());
  };

  web_view->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
  // Ensure any startup focus request (such as initial location bar focus) has
  // been processed by the WebUI before simulating mouse clicks in the toolbar.
  ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));

  // 1. Focus moves to the app menu button from another, mouse-focused button.
  ASSERT_NO_FATAL_FAILURE(click_reload());
  app_menu_control->Focus(
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return get_focus_state(app_menu_js) == "true true"; }));

  // 2. The app menu button already has focus, without a focus ring. The mouse
  // click above left the document's last focus type as mouse, so blurring the
  // inner button and re-focusing without options focuses it without
  // `:focus-visible`.
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      base::StrCat({"(() => { const chip = ", app_menu_js,
                    "; chip.$.button.blur(); chip.focus(); })()"})));
  ASSERT_EQ("true false", get_focus_state(app_menu_js));
  app_menu_control->Focus(
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return get_focus_state(app_menu_js) == "true true"; }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       FocusDialogHotkeyFocusesAppMenuAnchoredBubble) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  AppMenuControl* const app_menu_control =
      browser_view->toolbar_button_provider()->GetAppMenuControl();
  ASSERT_TRUE(app_menu_control);

  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForView(browser_view);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
               kToolbarAppMenuButtonElementId, context) != nullptr;
  }));

  TestAnchoredBubble bubble(app_menu_control->GetAnchor());
  EXPECT_NE(bubble.host->GetAnchor().GetIfElement(), nullptr);
  VerifyFocusDialogHotkeyFocusesBubble(browser(), browser_view,
                                       app_menu_control, bubble);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       GetDialogDelegateFallsBackToToolbarViewAnchor) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  ToolbarView* const toolbar_view = browser_view->toolbar();
  ASSERT_TRUE(toolbar_view);
  AppMenuControl* const app_menu_control =
      browser_view->toolbar_button_provider()->GetAppMenuControl();
  ASSERT_TRUE(app_menu_control);

  // Anchor to the parent toolbar view to cover bubbles created before the WebUI
  // app menu element registers.
  TestAnchoredBubble bubble(
      views::BubbleAnchor(toolbar_view->GetWebUIToolbarViewForTesting()));
  VerifyFocusDialogHotkeyFocusesBubble(browser(), browser_view,
                                       app_menu_control, bubble);
}

// Verifies that the focus-inactive-popup hotkey reaches a bubble anchored to
// the WebUI Downloads pinned action, e.g. the auto-shown download bubble.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       FocusDialogHotkeyFocusesDownloadAnchoredBubble) {
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  PinnedToolbarActions* const pinned_toolbar_actions =
      browser_view->toolbar_button_provider()->GetPinnedToolbarActions();
  ASSERT_TRUE(pinned_toolbar_actions);

  // Show the Downloads action the same way DownloadToolbarUIController does,
  // and wait for its WebUI element to register.
  pinned_toolbar_actions->ShowActionEphemerallyInToolbar(kActionShowDownloads,
                                                         true);
  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForView(browser_view);
  ui::TrackedElement* download_element = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    download_element =
        ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
            kToolbarDownloadButtonElementId, context);
    return download_element != nullptr;
  }));

  TestAnchoredBubble bubble{views::BubbleAnchor(download_element)};
  ASSERT_EQ(bubble.host->GetAnchor().GetIfElement(), download_element);

  views::FocusManager* const focus_manager = bubble.widget->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  views::View* const initially_focused_view =
      bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(initially_focused_view);
  focus_manager->ClearFocus();
  EXPECT_FALSE(initially_focused_view->HasFocus());

  BrowserFocusController::From(browser())->FocusInactivePopupForAccessibility();
  EXPECT_TRUE(initially_focused_view->HasFocus());
}

class WebUIPinnedToolbarActionsInteractiveTest : public InteractiveBrowserTest {
 public:
  WebUIPinnedToolbarActionsInteractiveTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIPinnedToolbarActions,
         features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2,
         features::kWebUIReloadButton},
        {});
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();

    // Set tested actions as pinnable.
    auto* action_item = actions::ActionManager::Get().FindAction(
        kActionPrint, BrowserActions::From(browser())->root_action_item());
    if (action_item) {
      action_item->SetProperty(
          actions::kActionItemPinnableKey,
          static_cast<int>(actions::ActionPinnableState::kPinnable));
    }
    action_item = actions::ActionManager::Get().FindAction(
        kActionSidePanelShowBookmarks,
        BrowserActions::From(browser())->root_action_item());
    if (action_item) {
      action_item->SetProperty(
          actions::kActionItemPinnableKey,
          static_cast<int>(actions::ActionPinnableState::kPinnable));
    }

    model_ = PinnedToolbarActionsModel::Get(browser()->GetProfile());
  }

  void TearDownOnMainThread() override {
    model_ = nullptr;
    InteractiveBrowserTest::TearDownOnMainThread();
  }

 protected:
  raw_ptr<PinnedToolbarActionsModel> model_ = nullptr;

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsInteractiveTest,
                       RightClickPinnedAction) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebUIToolbarWebViewId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kInstrumentedWebViewId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kMenuRunningState);

  actions::ActionId action_id1 = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action1 =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  actions::ActionId action_id2 = kActionSidePanelShowBookmarks;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action2 =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowBookmarks;

  RunTestSequence(
      WaitForShow(kWebUIToolbarElementIdentifier),
      WithView(kWebUIToolbarElementIdentifier,
               [](WebUIToolbarWebView* parent) {
                 parent->GetWebViewForTesting()->SetProperty(
                     views::kElementIdentifierKey, kInstrumentedWebViewId);
               }),
      InstrumentNonTabWebView(kWebUIToolbarWebViewId, kInstrumentedWebViewId,
                              /*wait_for_ready=*/true),
      Do([this, action_id1, action_id2]() {
        model_->UpdatePinnedState(action_id1, true);
        model_->UpdatePinnedState(action_id2, true);
      }),
      WaitForJsResult(
          kWebUIToolbarWebViewId,
          base::StringPrintf(R"(
            () => {
              const btn1 = %s;
              const btn2 = %s;
              return !!btn1 && btn1.checkVisibility() &&
                     !!btn2 && btn2.checkVisibility();
            }
          )",
                             GetPinnedButtonJS(mojom_action1).c_str(),
                             GetPinnedButtonJS(mojom_action2).c_str()),
          true),

      PollState(kMenuRunningState,
                [this]() {
                  WebUIToolbarWebView* webui_toolbar_view =
                      GetWebUIToolbarWebView(browser());
                  WebUIPinnedToolbarActions* actions =
                      webui_toolbar_view->GetPinnedToolbarActions();
                  return actions->menu_runner_ &&
                         actions->menu_runner_->IsRunning();
                }),

      // Open context menu for first action.
      ExecuteJsAt(kWebUIToolbarWebViewId, DeepQuery{},
                  base::StringPrintf(R"(
        () => {
          const btn = %s;
          btn.dispatchEvent(
            new MouseEvent(
              'contextmenu', {button: 2, bubbles: true, composed: true}
            )
          );
        }
      )",
                                     GetPinnedButtonJS(mojom_action1).c_str())),

      // Wait for the menu to be running.
      WaitForState(kMenuRunningState, true),

      // Verify first action is highlighted.
      WaitForJsResult(
          kWebUIToolbarWebViewId,
          base::StringPrintf(R"(
            () => {
              const btn = %s;
              return !!btn && btn.hasAttribute('is-menu-open');
            }
          )",
                             GetPinnedButtonJS(mojom_action1).c_str()),
          true),

      // Open context menu for second action.
      ExecuteJsAt(kWebUIToolbarWebViewId, DeepQuery{},
                  base::StringPrintf(R"(
        () => {
          const btn = %s;
          btn.dispatchEvent(
            new MouseEvent(
              'contextmenu', {button: 2, bubbles: true, composed: true}
            )
          );
        }
      )",
                                     GetPinnedButtonJS(mojom_action2).c_str())),

      // Wait for first action to NOT be highlighted.
      WaitForJsResult(
          kWebUIToolbarWebViewId,
          base::StringPrintf(R"(
            () => {
              const btn = %s;
              return !!btn && !btn.hasAttribute('is-menu-open');
            }
          )",
                             GetPinnedButtonJS(mojom_action1).c_str()),
          true),

      // Verify second action is highlighted.
      WaitForJsResult(
          kWebUIToolbarWebViewId,
          base::StringPrintf(R"(
            () => {
              const btn = %s;
              return !!btn && btn.hasAttribute('is-menu-open');
            }
          )",
                             GetPinnedButtonJS(mojom_action2).c_str()),
          true),

      // Clean menu
      Do([this]() {
        WebUIToolbarWebView* webui_toolbar_view =
            GetWebUIToolbarWebView(browser());
        webui_toolbar_view->GetPinnedToolbarActions()->menu_runner_->Cancel();
      }),

      // Verify second action is not highlighted.
      WaitForJsResult(
          kWebUIToolbarWebViewId,
          base::StringPrintf(R"(
            () => {
              const btn = %s;
              return !!btn && !btn.hasAttribute('is-menu-open');
            }
          )",
                             GetPinnedButtonJS(mojom_action2).c_str()),
          true),

      // Clean up pinned state
      Do([this, action_id1, action_id2]() {
        model_->UpdatePinnedState(action_id1, false);
        model_->UpdatePinnedState(action_id2, false);
      }));
}

// Verifies that restoring a background WebUI tab and switching to it does not
// cause the WebUI toolbar to be occluded or freeze its Omnibox location
// updates. See b/547718312.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       TabSwitchStaleBoundsOccludesWebUIToolbar) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebUIToolbarWebViewId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kInstrumentedWebViewId);

  WaitForInitialWebUIToolbar(browser());

  // Restore a background WebUI tab (e.g. chrome://version).
  const GURL webui_url("chrome://version/");
  std::vector<sessions::SerializedNavigationEntry> navigations;
  sessions::SerializedNavigationEntry entry;
  entry.set_virtual_url(webui_url);
  entry.set_index(0);
  navigations.push_back(entry);

  content::WebContents* restored_contents = chrome::AddRestoredTab(
      browser(), navigations, /*tab_index=*/1, /*selected_navigation=*/0,
      /*extension_app_id=*/"", /*group=*/std::nullopt, /*select=*/false,
      /*pin=*/false, base::TimeTicks::Now(), base::Time::Now(),
      /*storage_namespace=*/nullptr,
      sessions::SerializedUserAgentOverride(),
      /*extra_data=*/{}, /*from_session_restore=*/true,
      /*is_active_browser=*/std::nullopt);
  ASSERT_TRUE(restored_contents);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(0, browser()->GetTabStripModel()->active_index());

  RunTestSequence(
      WaitForShow(kWebUIToolbarElementIdentifier),
      WithView(kWebUIToolbarElementIdentifier,
               [](WebUIToolbarWebView* parent) {
                 parent->GetWebViewForTesting()->SetProperty(
                     views::kElementIdentifierKey, kInstrumentedWebViewId);
               }),
      InstrumentNonTabWebView(kWebUIToolbarWebViewId, kInstrumentedWebViewId,
                              /*wait_for_ready=*/true),
      // Switch to the restored WebUI background tab.
      Do([this]() { browser()->GetTabStripModel()->ActivateTabAt(1); }),
      // Verify that the WebUI Location Bar receives the update and displays the
      // new URL.
      WaitForJsResultAt(kWebUIToolbarWebViewId,
                        DeepQuery{"toolbar-app", "#location-bar", "#omnibox",
                                  "#textInput", "#input"},
                        "el => el.value.includes('chrome://version')", true));
}

#if BUILDFLAG(IS_MAC)
// Verifies the toolbar state tells the WebUI to mute icons while the window is
// inactive. Only Mac does this (see
// views::PlatformStyle::kInactiveWidgetControlsAppearDisabled). This also
// can't run on e.g. Wayland, which doesn't allow activating windows
// programmatically.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       ControlsAppearInactiveFollowsWindowActivation) {
  static_assert(views::PlatformStyle::kInactiveWidgetControlsAppearDisabled);
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  BrowserWindowInterface* const other_browser =
      CreateBrowser(browser()->GetProfile());

  auto check_inactive = [this](bool expected) {
    return CheckView(kWebUIToolbarElementIdentifier,
                     [expected](WebUIToolbarWebView* view) {
                       return static_cast<WebUIToolbarControlDelegate*>(view)
                                  ->GetState()
                                  .controls_appear_inactive == expected;
                     });
  };

  RunTestSequence(
      WaitForShow(kWebUIToolbarElementIdentifier), Do([this]() {
        ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
      }),
      check_inactive(false), Do([other_browser]() {
        ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(other_browser));
      }),
      PollUntil([widget]() { return !widget->ShouldPaintAsActive(); },
                "Wait for the browser window to paint as inactive"),
      check_inactive(true), Do([this]() {
        ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
      }),
      PollUntil([widget]() { return widget->ShouldPaintAsActive(); },
                "Wait for the browser window to paint as active"),
      check_inactive(false));
}
#else
// Native toolbar buttons don't change when the window is inactive on platforms
// other than Mac, so the WebUI must never be told to mute icons.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       ControlsNeverAppearInactive) {
  static_assert(!views::PlatformStyle::kInactiveWidgetControlsAppearDisabled);
  WaitForInitialWebUIToolbar(browser());
  RunTestSequence(
      WaitForShow(kWebUIToolbarElementIdentifier),
      CheckView(kWebUIToolbarElementIdentifier, [](WebUIToolbarWebView* view) {
        return !static_cast<WebUIToolbarControlDelegate*>(view)
                    ->GetState()
                    .controls_appear_inactive;
      }));
}
#endif  // BUILDFLAG(IS_MAC)

// Verifies that updating the window frame (such as during theme changes on
// Linux) does not lose omnibox focus when the WebUI toolbar is focused.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       UpdateFramePreservesOmniboxFocus) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Wayland doesn't support programmatic window activation";
  }
#endif
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  chrome::FocusLocationBar(browser());
  ASSERT_TRUE(omnibox::test::WaitForOmniboxFocus(browser(), true));
  ASSERT_TRUE(ui_test_utils::IsViewFocused(browser(), VIEW_ID_OMNIBOX));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  browser_view->GetWidget()->non_client_view()->UpdateFrame();

  EXPECT_TRUE(ui_test_utils::IsViewFocused(browser(), VIEW_ID_OMNIBOX));
  EXPECT_TRUE(browser_view->GetLocationBar()->IsFocusWithin());
}

// Verifies that updating the frame view during startup of a new window does
// not drop the pending focus request before the WebUI toolbar initializes.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewInteractiveTest,
                       UpdateFrameDuringNewWindowInitPreservesOmniboxFocus) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Wayland doesn't support programmatic window activation";
  }
#endif
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNewToolbarWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kNewOmniboxFocused);
  WaitForInitialWebUIToolbar(browser());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  BrowserWindowInterface* const new_browser =
      chrome::OpenEmptyWindow(browser()->GetProfile());
  ASSERT_TRUE(new_browser);
  WebUIToolbarWebView* const new_toolbar = GetWebUIToolbarWebView(new_browser);
  ASSERT_TRUE(new_toolbar);
  // Hold `OnPageInitialized()` immediately so the async WebUI load cannot
  // finish and flush `pending_focus_request_` while waiting for OS window
  // activation, before `UpdateFrame()` runs below.
  base::ScopedClosureRunner release_page_init =
      new_toolbar->HoldPageInitializationForTesting();
  const views::Widget* const new_widget =
      BrowserView::GetBrowserViewForBrowser(new_browser)->GetWidget();
  ASSERT_TRUE(new_widget);

  RunTestSequenceInContext(
      BrowserElements::From(new_browser)->GetContext(),
      ObserveState(views::test::kCurrentWidgetFocus),
      // Wait for the new window to activate while WebUI initialization is held
      // pending, matching Linux startup when a theme/frame update arrives
      // before `OnPageInitialized()`.
      WaitForState(views::test::kCurrentWidgetFocus, new_widget),
      CheckViewProperty(kWebUIToolbarElementIdentifier,
                        &WebUIToolbarWebView::IsPendingForTesting,
                        /*matcher=*/true),
      CheckViewProperty(kWebUIToolbarElementIdentifier,
                        &WebUIToolbarWebView::HasPendingFocusRequestForTesting,
                        /*matcher=*/true),
      // Recreating the FrameView must preserve ClientView focus and keep the
      // pending omnibox focus request intact.
      WithView(kBrowserViewElementId,
               [](BrowserView* browser_view) {
                 browser_view->GetWidget()->non_client_view()->UpdateFrame();
               }),
      CheckViewProperty(kWebUIToolbarElementIdentifier,
                        &WebUIToolbarWebView::IsPendingForTesting,
                        /*matcher=*/true),
      CheckViewProperty(kWebUIToolbarElementIdentifier,
                        &WebUIToolbarWebView::HasPendingFocusRequestForTesting,
                        /*matcher=*/true),
      // Release held initialization and verify the pending focus request is
      // flushed to the WebUI omnibox input.
      Do([&]() { release_page_init.RunAndReset(); }),
      InstrumentNonTabWebView(kNewToolbarWebContentsId,
                              new_toolbar->GetWebViewForTesting()),
      WaitForJsResultAt(kNewToolbarWebContentsId,
                        DeepQuery{"toolbar-app", "#location-bar", "#omnibox",
                                  "#textInput", "#input"},
                        "el => el.matches(':focus')"),
      CheckViewProperty(kWebUIToolbarElementIdentifier,
                        &WebUIToolbarWebView::IsPendingForTesting,
                        /*matcher=*/false),
      CheckViewProperty(kWebUIToolbarElementIdentifier,
                        &WebUIToolbarWebView::HasPendingFocusRequestForTesting,
                        /*matcher=*/false),
      PollState(kNewOmniboxFocused,
                [new_browser]() {
                  return ui_test_utils::IsViewFocused(new_browser,
                                                      VIEW_ID_OMNIBOX);
                }),
      WaitForState(kNewOmniboxFocused, /*value=*/true),
      StopObservingState(kNewOmniboxFocused));
}

class WebUIToolbarWebViewDeferStartupLayoutInteractiveTest
    : public WebUIToolbarWebViewInteractiveTest {
 public:
  WebUIToolbarWebViewDeferStartupLayoutInteractiveTest() {
    feature_list_.InitAndEnableFeature(
        features::kDeferLayoutDuringBrowserStartup);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for https://crbug.com/571806192: opening a new window should
// focus the WebUI toolbar even when layout is deferred while the window is
// invisible. On Mac, the window is activated (and initial focus is restored)
// before it is reported as visible, so the toolbar must already be laid out by
// then.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewDeferStartupLayoutInteractiveTest,
                       NewWindowFocusesToolbar) {
  ui_test_utils::BrowserCreatedObserver browser_created;
  chrome::ExecuteCommand(browser(), IDC_NEW_WINDOW);
  BrowserWindowInterface* const new_browser = browser_created.Wait();
  ui_test_utils::WaitUntilBrowserBecomeActive(new_browser);

  views::WebView* const toolbar_web_view =
      BrowserView::GetBrowserViewForBrowser(new_browser)
          ->toolbar()
          ->GetWebUIToolbarViewForTesting()
          ->GetWebViewForTesting();
  EXPECT_TRUE(toolbar_web_view->HasFocus());
}

class WebUIToolbarExtensionHoverCardInteractiveTest
    : public WebUIToolbarWebViewInteractiveTest {
 public:
  WebUIToolbarExtensionHoverCardInteractiveTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {
    ToolbarActionHoverCardController::SetDisableAnimationsForTesting(true);
    hover_card_feature_list_.InitAndEnableFeature(
        extensions_features::kExtensionsMenuAccessControl);
  }

  ~WebUIToolbarExtensionHoverCardInteractiveTest() override {
    ToolbarActionHoverCardController::SetDisableAnimationsForTesting(false);
  }

  WebUIToolbarExtensionsContainer* GetExtensionsContainer() {
    return static_cast<WebUIToolbarExtensionsContainer*>(
        ExtensionsContainer::From(*browser()));
  }

  ToolbarActionHoverCardBubbleView* hover_card() {
    return GetExtensionsContainer()
        ->action_hover_card_controller_for_testing()
        ->hover_card_for_testing();
  }

  scoped_refptr<const extensions::Extension> LoadAndPinExtension(
      const std::string& name) {
    extensions::TestExtensionDir extension_dir;
    extension_dir.WriteManifest(base::StringPrintf(R"({
      "name": "%s",
      "version": "1.0",
      "manifest_version": 3,
      "action": {}
    })",
                                                   name.c_str()));
    extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
    scoped_refptr<const extensions::Extension> extension =
        loader.LoadExtension(extension_dir.UnpackedPath());
    EXPECT_TRUE(extension);
    if (extension) {
      ToolbarActionsModel::Get(browser()->GetProfile())
          ->SetActionVisibility(extension->id(), true);
    }
    return extension;
  }

  std::string GetExtensionButtonJS(const std::string& extension_id) const {
    return base::StringPrintf(R"(
      (() => {
        const app = document.querySelector('toolbar-app');
        const container = app.shadowRoot.querySelector('#extensions');
        const ext = Array.from(
            container.shadowRoot.querySelectorAll('webui-toolbar-extension'))
            .find(el => el.state?.id?.extensionId === '%s');
        return ext ? ext.shadowRoot.querySelector('toolbar-chip-button') : null;
      })()
    )",
                              extension_id.c_str());
  }

 private:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
  base::test::ScopedFeatureList hover_card_feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarExtensionHoverCardInteractiveTest,
                       HoverFocusAndDynamicUpdate) {
  WaitForInitialWebUIToolbar(browser());

  scoped_refptr<const extensions::Extension> extension1 =
      LoadAndPinExtension("Extension One");
  scoped_refptr<const extensions::Extension> extension2 =
      LoadAndPinExtension("Extension Two");
  ASSERT_TRUE(extension1);
  ASSERT_TRUE(extension2);

  // Wait for both extension buttons and the extensions menu button to be
  // registered as TrackedElements with settled, non-overlapping bounds.
  // Adding `extension2` shifts `extension1` left into a new position while
  // taking `extension1`'s old slot; `TrackedElementManager` reports
  // `extension2` immediately, while `extension1`'s shifted bounds arrive after
  // a 50ms debounce.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    ui::TrackedElement* ext1 =
        GetExtensionsContainer()->GetExtensionAnchor(extension1->id());
    ui::TrackedElement* ext2 =
        GetExtensionsContainer()->GetExtensionAnchor(extension2->id());
    ui::TrackedElement* menu = GetExtensionsContainer()->GetExtensionAnchor("");
    if (!ext1 || !ext2 || !menu) {
      return false;
    }
    const gfx::Rect ext1_bounds = ext1->GetScreenBounds();
    const gfx::Rect ext2_bounds = ext2->GetScreenBounds();
    const gfx::Rect menu_bounds = menu->GetScreenBounds();
    return !ext1_bounds.IsEmpty() && !ext2_bounds.IsEmpty() &&
           !menu_bounds.IsEmpty() && !ext1_bounds.Intersects(ext2_bounds) &&
           !ext1_bounds.Intersects(menu_bounds) &&
           !ext2_bounds.Intersects(menu_bounds);
  }));

  content::WebContents* toolbar_web_contents =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar()
          ->GetWebUIToolbarViewForTesting()
          ->GetWebViewForTesting()
          ->GetWebContents();

  auto move_mouse_to_extension = [&](const std::string& extension_id) {
    RunTestSequence(MoveMouseTo(base::BindLambdaForTesting([&]() {
      return GetExtensionsContainer()
          ->GetExtensionAnchor(extension_id)
          ->GetScreenBounds()
          .CenterPoint();
    })));
  };

  // Hover over extension 1: hover card should appear anchored to extension 1.
  move_mouse_to_extension(extension1->id());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return hover_card() && hover_card()->GetWidget() &&
           hover_card()->GetWidget()->IsVisible();
  }));
  EXPECT_EQ(hover_card()->GetTitleTextForTesting(), u"Extension One");
  EXPECT_FALSE(hover_card()->IsActionTitleVisible());
  EXPECT_TRUE(hover_card()->IsSameAnchor(views::BubbleAnchor(
      GetExtensionsContainer()->GetExtensionAnchor(extension1->id()))));

  // Dynamically update extension 1's action title: hover card should update.
  extensions::ExtensionAction* action1 =
      extensions::ExtensionActionManager::Get(browser()->GetProfile())
          ->GetExtensionAction(*extension1);
  ASSERT_TRUE(action1);
  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  int tab_id = sessions::SessionTabHelper::IdForTab(active_web_contents).id();
  action1->SetTitle(tab_id, "Dynamic Title");
  extensions::ExtensionActionDispatcher::Get(browser()->GetProfile())
      ->NotifyChange(action1, active_web_contents, browser()->GetProfile());
  EXPECT_TRUE(hover_card()->IsActionTitleVisible());
  EXPECT_EQ(hover_card()->GetActionTitleTextForTesting(), u"Dynamic Title");

  // Hover over extension 2: hover card should move to extension 2.
  move_mouse_to_extension(extension2->id());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return hover_card() &&
           hover_card()->GetTitleTextForTesting() == u"Extension Two";
  }));
  EXPECT_TRUE(hover_card()->IsSameAnchor(views::BubbleAnchor(
      GetExtensionsContainer()->GetExtensionAnchor(extension2->id()))));

  // Move mouse to the extensions menu button: hover card should hide.
  move_mouse_to_extension("");
  ASSERT_TRUE(base::test::RunUntil([&]() { return hover_card() == nullptr; }));

  // Keyboard focus on extension 1: hover card should appear.
  ASSERT_TRUE(content::ExecJs(toolbar_web_contents,
                              GetExtensionButtonJS(extension1->id()) +
                                  ".focus({focusVisible: true});"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return hover_card() && hover_card()->GetWidget() &&
           hover_card()->GetWidget()->IsVisible();
  }));
  EXPECT_EQ(hover_card()->GetTitleTextForTesting(), u"Extension One");

  // Pointerdown on extension 1: hover card should dismiss.
  ASSERT_TRUE(
      content::ExecJs(toolbar_web_contents,
                      GetExtensionButtonJS(extension1->id()) +
                          ".dispatchEvent(new PointerEvent('pointerdown'));"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return hover_card() == nullptr; }));
}
