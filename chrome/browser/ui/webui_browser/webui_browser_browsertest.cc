// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/devtools/devtools_toggle_action.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_accessibility.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_freezing_vote_controller.h"
#include "chrome/browser/ui/tabs/tab_group_data.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_group_strings.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_dialog_view.h"
#include "chrome/browser/ui/views/data_sharing/data_sharing_bubble_controller.h"
#include "chrome/browser/ui/views/data_sharing/data_sharing_utils.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_bubble_controller.h"
#include "chrome/browser/ui/views/tabs/groups/ephemeral_tab_group_promotion_bubble_view.h"
#include "chrome/browser/ui/views/tabs/groups/recent_activity_bubble_dialog_view.h"
#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_view.h"
#include "chrome/browser/ui/views/user_education/browser_help_bubble.h"
#include "chrome/browser/ui/views/user_education/impl/browser_feature_promo_controller.h"
#include "chrome/browser/ui/views/user_education/impl/browser_user_education_context.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/searchbox/realbox_handler.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/ui/webui_browser/bookmark_bar.mojom.h"
#include "chrome/browser/ui/webui_browser/bookmark_bar_page_handler.h"
#include "chrome/browser/ui/webui_browser/webui_browser_exclusive_access_context.h"
#include "chrome/browser/ui/webui_browser/webui_browser_side_panel_ui.h"
#include "chrome/browser/ui/webui_browser/webui_browser_ui.h"
#include "chrome/browser/ui/webui_browser/webui_browser_window.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/data_sharing/public/features.h"
#include "components/data_sharing/public/group_data.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/surface_embed/common/features.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/user_education_context.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/themes.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider_key.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/view_subregion_anchor.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"

// Use an anonymous namespace here to avoid colliding with the other
// WebUIBrowserTest defined in chrome/test/base/ash/web_ui_browser_test.h
namespace {

class WebUIBrowserTest : public InProcessBrowserTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(GetEnabledFeatures(), {});
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_https_test_server().Start());
    InProcessBrowserTest::SetUpOnMainThread();
  }

 protected:
  virtual std::vector<base::test::FeatureRef> GetEnabledFeatures() const {
    return {features::kWebium};
  }

  void WaitForTabEmbedded(content::WebContents* tab_contents) {
    ASSERT_TRUE(tab_contents);
    ASSERT_TRUE(content::WaitForLoadStop(tab_contents));
    ASSERT_TRUE(base::test::RunUntil([tab_contents]() {
      return tab_contents->GetOuterWebContents() != nullptr ||
             tab_contents->GetSurfaceEmbedConnector() != nullptr;
    }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class FakeBookmarkBarPage : public bookmark_bar::mojom::Page {
 public:
  mojo::PendingRemote<bookmark_bar::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void BookmarkLoaded() override {}

  void FavIconChanged(
      bookmark_bar::mojom::BookmarkDataPtr bookmark_data) override {
    favicon_changed_ids_.push_back(bookmark_data->id);
  }

  void Show() override {}
  void Hide() override {}

  void FlushForTesting() { receiver_.FlushForTesting(); }

  std::vector<int64_t> favicon_changed_ids_;
  mojo::Receiver<bookmark_bar::mojom::Page> receiver_{this};
};

// A WebUIBrowserTest with the SurfaceEmbed feature enabled and pixel output
// enabled for visual verification.
class WebUIBrowserSurfaceEmbedPixelTest : public InProcessBrowserTest {
 public:
  void SetUp() override {
    EnablePixelOutput();
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kWebium,
                              surface_embed::features::kSurfaceEmbed},
        /*disabled_features=*/{});
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_https_test_server().Start());
    InProcessBrowserTest::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

}  // namespace

// Ensures that WebUIBrowser does not crash on startup and can shutdown.
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, StartupAndShutdown) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       ExclusiveAccessManagerUsesWebUIContext) {
  ASSERT_TRUE(WebUIBrowserWindow::FromBrowser(browser()));

  auto* context = WebUIBrowserExclusiveAccessContext::From(browser());
  ASSERT_TRUE(context);
  auto* manager = ExclusiveAccessManager::From(browser());
  ASSERT_TRUE(manager);
  EXPECT_EQ(context, manager->context());
}

// Ensures that WebUIBrowser does not crash when closing tabs (rather than
// closing window).
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, ShutdownByClosingTabs) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  browser()->tab_strip_model()->CloseAllTabs();
  ASSERT_TRUE(base::test::RunUntil(
      []() { return GlobalBrowserCollection::GetInstance()->IsEmpty(); }));
}

// Verifies that WebUIBrowserWindow allows keyboard lock for tab WebContents.
// Tabs in WebUIBrowserWindow are inner WebContents, so this must return true
// for keyboard lock to work.
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, AllowKeyboardLockForInnerContents) {
  auto* capabilities = DesktopBrowserWindowCapabilities::From(browser());
  ASSERT_TRUE(capabilities);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(capabilities->AllowKeyboardLockForInnerContents(web_contents));
}

// Navigation at chrome/ layer, which hits some focus management paths.
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, NavigatePage) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // Make sure that the web contents actually got converted to a guest or
  // embedded via SurfaceEmbed before we navigate it again, so that
  // WebContentsViewChildFrame gets involved.
  EXPECT_TRUE(base::test::RunUntil([web_contents]() {
    return web_contents->GetOuterWebContents() != nullptr ||
           web_contents->GetSurfaceEmbedConnector() != nullptr;
  }));

  GURL url = embedded_https_test_server().GetURL("a.com", "/defaultresponse");
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  EXPECT_EQ("Default response given for path: /defaultresponse",
            EvalJs(web_contents, "document.body.textContent"));
}

// Verify DevTools targets enumeration for browser UI and tabs.
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, EnumerateDevToolsTargets) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // Make sure that the web contents actually got converted to a guest or
  // embedded via SurfaceEmbed and in DOM before enumerate DevTools targets.
  EXPECT_TRUE(base::test::RunUntil([web_contents]() {
    return web_contents->GetOuterWebContents() != nullptr ||
           web_contents->GetSurfaceEmbedConnector() != nullptr;
  }));

  // Verify DevTools target types.
  auto targets = content::DevToolsAgentHost::GetOrCreateAll();
  int tab_count = 0;
  int page_count = 0;
  int browser_ui_count = 0;
  auto hosts = content::DevToolsAgentHost::GetOrCreateAll();
  for (auto& host : hosts) {
    LOG(INFO) << "Found DevTools target, type: " << host->GetType()
              << ", parent id:" << host->GetParentId()
              << ", url: " << host->GetURL().spec();
    // Only expect top level targets.
    EXPECT_TRUE(host->GetParentId().empty());
    if (host->GetType() == content::DevToolsAgentHost::kTypeTab) {
      ++tab_count;
    } else if (host->GetType() == content::DevToolsAgentHost::kTypePage) {
      ++page_count;
    } else if (host->GetType() == content::DevToolsAgentHost::kTypeBrowserUI) {
      ++browser_ui_count;
    }
  }
  // Expect browser_ui target for browser UI main frame, Tab target for tab
  // WebContents, and Page target for tab main frame.
  EXPECT_EQ(hosts.size(), 3U);
  EXPECT_EQ(browser_ui_count, 1);
  EXPECT_EQ(tab_count, 1);
  EXPECT_EQ(page_count, 1);
}

// Test entering and exiting fullscreen mode.
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, FullscreenEnterAndExit) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // Should not be in fullscreen initially.
  EXPECT_FALSE(window->IsFullscreen());

  // Enter fullscreen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_TRUE(window->IsFullscreen());

  // Exit fullscreen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FALSE(window->IsFullscreen());
}

// Test entering and exiting tab fullscreen mode, including tab switching.
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, TabFullscreenEnterAndExit) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // Add a second tab.
  GURL url = embedded_https_test_server().GetURL("a.com", "/defaultresponse");
  EXPECT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  content::WebContents* second_tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(second_tab);
  ASSERT_NE(web_contents, second_tab);

  auto* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();

  // Enter tab fullscreen mode on second tab.
  fullscreen_controller->EnterFullscreenModeForTab(
      second_tab->GetPrimaryMainFrame());

  // Wait for fullscreen state.
  EXPECT_TRUE(
      base::test::RunUntil([window]() { return window->IsFullscreen(); }));
  EXPECT_TRUE(window->IsFullscreen());

  // Exit fullscreen explicitly before switching tabs.
  fullscreen_controller->ExitFullscreenModeForTab(second_tab);
  EXPECT_TRUE(
      base::test::RunUntil([window]() { return !window->IsFullscreen(); }));
  EXPECT_FALSE(window->IsFullscreen());

  // Switch to first tab.
  browser()->tab_strip_model()->ActivateTabAt(0);
  EXPECT_FALSE(window->IsFullscreen());

  // Switch back to the second tab.
  browser()->tab_strip_model()->ActivateTabAt(1);
  EXPECT_FALSE(window->IsFullscreen());

  // Enter fullscreen again on the second tab.
  fullscreen_controller->EnterFullscreenModeForTab(
      second_tab->GetPrimaryMainFrame());
  EXPECT_TRUE(
      base::test::RunUntil([window]() { return window->IsFullscreen(); }));
  EXPECT_TRUE(window->IsFullscreen());

  // Exit fullscreen.
  fullscreen_controller->ExitFullscreenModeForTab(second_tab);
  EXPECT_TRUE(
      base::test::RunUntil([window]() { return !window->IsFullscreen(); }));
  EXPECT_FALSE(window->IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, BookmarkNodeFaviconChangedRegression) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  ASSERT_TRUE(base::test::RunUntil([&]() { return model->loaded(); }));

  FakeBookmarkBarPage page;
  mojo::PendingRemote<bookmark_bar::mojom::PageHandler> page_handler;
  WebUIBrowserBookmarkBarPageHandler handler(
      page_handler.InitWithNewPipeAndPassReceiver(), page.BindAndGetRemote(),
      /*web_ui=*/nullptr, browser());

  const bookmarks::BookmarkNode* other_child =
      model->AddURL(model->other_node(), 0, u"Other", GURL("http://other.com"));
  const bookmarks::BookmarkNode* bar_child = model->AddURL(
      model->bookmark_bar_node(), 0, u"Bar", GURL("http://bar.com"));

  // Trigger favicon loads. This will asynchronously notify observers.
  model->GetFavicon(other_child);
  model->GetFavicon(bar_child);

  // Wait for both favicons to finish loading.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return other_child->is_favicon_loaded() && bar_child->is_favicon_loaded();
  }));

  // Flush any pending mojo messages to ensure we've received all IPCs.
  page.FlushForTesting();

  // We expect FavIconChanged to be called for `bar_child`, but NOT for
  // `other_child` since it is not a direct child of the bookmark bar.
  EXPECT_EQ(page.favicon_changed_ids_.size(), 1u);
  if (!page.favicon_changed_ids_.empty()) {
    EXPECT_EQ(page.favicon_changed_ids_[0], bar_child->id());
  }
}

// TODO(crbug.com/534291359): Re-enable this test on Linux once the issue is
// fixed.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_SurfaceEmbedRendersRedRect DISABLED_SurfaceEmbedRendersRedRect
#else
#define MAYBE_SurfaceEmbedRendersRedRect SurfaceEmbedRendersRedRect
#endif
IN_PROC_BROWSER_TEST_F(WebUIBrowserSurfaceEmbedPixelTest,
                       MAYBE_SurfaceEmbedRendersRedRect) {
  // Get the UI WebContents (the embedder/outer frame that contains the <embed>
  // element with the SurfaceEmbedWebPlugin). We need to capture from this
  // WebContents since it has the fully composed view including the plugin's
  // red rectangle. The tab's WebContents won't be included in the rendered
  // output until SurfaceEmbedConnector connects up the visual output.
  content::WebContents* ui_web_contents =
      WebUIBrowserWindow::FromBrowser(browser())
          ->GetWebUIBrowserUI()
          ->web_ui()
          ->GetWebContents();

  EXPECT_TRUE(content::WaitForLoadStop(ui_web_contents));

  content::WebContents* tab_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(tab_contents);

  // Wait for the connector to be attached to the tab before expecting visual
  // output.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return tab_contents->GetSurfaceEmbedConnector() != nullptr; }));

  GURL url = embedded_https_test_server().GetURL("a.com",
                                                 "/surface_embed/red_box.html");
  EXPECT_TRUE(content::NavigateToURL(tab_contents, url));

  // Attempt to capture pixels from the WebContents until we get the expected
  // output color. The test will timeout if that doesn't happen.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    bool found_expected_color = false;
    base::RunLoop run_loop;
    gfx::Rect capture_rect(200, 200, 5, 5);
    ui_web_contents->GetPrimaryMainFrame()->GetView()->CopyFromSurface(
        capture_rect, capture_rect.size(), base::TimeDelta(),
        base::BindLambdaForTesting(
            [&](const content::CopyFromSurfaceResult& result) {
              if (result.has_value() && !result.value().bitmap.empty() &&
                  result.value().bitmap.getColor(0, 0) == SK_ColorRED) {
                found_expected_color = true;
              }
              run_loop.Quit();
            }));
    run_loop.Run();
    return found_expected_color;
  }));
}

// TODO(crbug.com/513867973): Re-enable this test once the bug is fixed.
#if BUILDFLAG(IS_LINUX) && defined(MEMORY_SANITIZER)
#define MAYBE_CloseTabDoesNotMakeRemainingTabBlank \
  DISABLED_CloseTabDoesNotMakeRemainingTabBlank
#else
#define MAYBE_CloseTabDoesNotMakeRemainingTabBlank \
  CloseTabDoesNotMakeRemainingTabBlank
#endif
IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       MAYBE_CloseTabDoesNotMakeRemainingTabBlank) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* ui_web_contents =
      WebUIBrowserWindow::FromBrowser(browser())
          ->GetWebUIBrowserUI()
          ->web_ui()
          ->GetWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(ui_web_contents));

  // Initial tab is active. Let's open a second tab.
  GURL url = embedded_https_test_server().GetURL("a.com", "/defaultresponse");
  EXPECT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  // We should have exactly 2 tabs now and index 1 is active.
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  ASSERT_EQ(1, browser()->tab_strip_model()->active_index());

  // Close the active tab at index 1.
  browser()->tab_strip_model()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE);

  // Wait for the remaining tab at index 0 to become active.
  ASSERT_EQ(1, browser()->tab_strip_model()->count());
  ASSERT_EQ(0, browser()->tab_strip_model()->active_index());

  // Verify via EvalJs that the content-region's active Webview is defined
  // and is STILL contained in the content-region's shadow DOM.
  auto is_webview_valid = EvalJs(
      ui_web_contents,
      "const app = document.querySelector('webui-browser-app');"
      "const contentRegion = app.shadowRoot.querySelector('content-region');"
      "const active = contentRegion.activeWebview;"
      "!!active && contentRegion.shadowRoot.contains(active);");
  EXPECT_TRUE(is_webview_valid.ExtractBool());
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, RealboxSubmitQueryDoesNotCrash) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* ui_web_contents =
      window->GetWebUIBrowserUI()->web_ui()->GetWebContents();
  ASSERT_TRUE(ui_web_contents);

  // Wait for load stop
  EXPECT_TRUE(content::WaitForLoadStop(ui_web_contents));

  // Ensure the PageHandler is created.
  RealboxHandler* realbox_handler = nullptr;
  EXPECT_TRUE(base::test::RunUntil([window, &realbox_handler]() {
    realbox_handler =
        window->GetWebUIBrowserUI()->realbox_handler_for_testing();
    return realbox_handler != nullptr;
  }));

  // Register OmniboxPopupWebContentsHelper on ui_web_contents to simulate the
  // Omnibox navigation case.
  OmniboxPopupWebContentsHelper::CreateForWebContents(ui_web_contents);

  EXPECT_EQ(webui::GetBrowserWindowInterface(ui_web_contents),
            window->browser());

  // Call SubmitQuery to trigger the navigation code path.
  realbox_handler->SubmitQuery("test", 0, false, false, false, false,
                               /*is_voice_search=*/false);
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, SetContentsSizeResizesWindow) {
  content::WebContents* tab_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(tab_contents);

  GURL url = embedded_https_test_server().GetURL("a.com", "/empty.html");
  EXPECT_TRUE(content::NavigateToURL(tab_contents, url));

  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  // 1) Verify initially the active contents viewport height is smaller than the
  // outermost window widget height due to Top Chrome WebUI decorations.
  gfx::Rect bounds_before = window->GetBounds();
  gfx::Size contents_before = window->GetContentsSize();
  EXPECT_LT(contents_before.height(), bounds_before.height());

  // 2) Resize layout contents area dynamically to exactly 800x600
  gfx::Size target_size(800, 600);
  window->SetContentsSize(target_size);

  // 3) Wait for the parent views::Widget to resize and propagate to WebUI
  // layout
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return window->GetContentsSize() == target_size;
  })) << "Window contents size did not update to the expected size."
      << "Window contents size: " << window->GetContentsSize().ToString()
      << ", expected: " << target_size.ToString();
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, SetContentsSizeEarlyResizesWindow) {
  // 1) Create a new browser window and add a default tab
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowForTesting(BrowserWindowCreateParams(
          BrowserWindowInterface::Type::TYPE_NORMAL, browser()->GetProfile(),
          /*from_user_gesture=*/true));
  chrome::AddTabAt(new_browser, GURL(), -1, true);

  auto* window = WebUIBrowserWindow::FromBrowser(new_browser);
  ASSERT_TRUE(window);

  // 2) Call SetContentsSize immediately before the Top Chrome WebUI layout has
  // committed
  gfx::Size target_size(800, 600);
  window->SetContentsSize(target_size);

  // 3) Show the window and navigate to our layout testing page
  new_browser->GetWindow()->Show();
  content::WebContents* tab_contents =
      new_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(tab_contents);
  GURL url = embedded_https_test_server().GetURL("a.com", "/empty.html");
  EXPECT_TRUE(content::NavigateToURL(tab_contents, url));

  // 4) Verify that the early request was cached and successfully applied when
  // the WebUI became ready
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return window->GetContentsSize() == target_size;
  })) << "Window contents size did not update to the expected size."
      << "Window contents size: " << window->GetContentsSize().ToString()
      << ", expected: " << target_size.ToString();
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, DevToolsWindowDoesNotCrash) {
  chrome::ToggleDevToolsWindow(browser(), DevToolsToggleAction::Show(),
                               DevToolsOpenedByAction::kUnknown);
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       ActiveTabHasNonZeroSizeOnWindowCreation) {
  // Create a new browser window with a tab.
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowForTesting(BrowserWindowCreateParams(
          BrowserWindowInterface::Type::TYPE_NORMAL, browser()->GetProfile(),
          /*from_user_gesture=*/true));
  chrome::AddTabAt(new_browser, GURL(), -1, true);
  new_browser->GetWindow()->Show();

  content::WebContents* active_contents =
      new_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(active_contents);

  // The active tab's size must be non-zero immediately after the browser window
  // is created.
  EXPECT_FALSE(active_contents->GetSize().IsZero());
  // Clean up the new browser window before test exits. This fixes flakiness on
  // macOS. Sometimes the Browser is destroyed but the render process is still
  // alive, then the browser process crashes due to UaF handling a mojo message
  // from the render process.
  CloseBrowserSynchronously(new_browser);
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserSurfaceEmbedPixelTest,
                       NewActiveTabInheritsExistingTabSize) {
  content::WebContents* old_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(old_contents);
  const gfx::Size old_size = old_contents->GetContainerBounds().size();
  ASSERT_FALSE(old_size.IsEmpty());

  chrome::AddTabAt(browser(), GURL(), -1, true);

  content::WebContents* new_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(new_contents);
  EXPECT_NE(old_contents, new_contents);
  EXPECT_EQ(old_size, new_contents->GetSize());
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserSurfaceEmbedPixelTest,
                       NewActiveTabKeepsExistingSize) {
  chrome::AddTabAt(browser(), GURL(), -1, false);

  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  const int new_tab_index = tab_strip_model->count() - 1;
  content::WebContents* new_contents =
      tab_strip_model->GetWebContentsAt(new_tab_index);
  ASSERT_TRUE(new_contents);
  const gfx::Size existing_size(320, 240);
  new_contents->Resize(gfx::Rect(existing_size));
  ASSERT_EQ(existing_size, new_contents->GetSize());

  tab_strip_model->ActivateTabAt(new_tab_index);

  EXPECT_EQ(existing_size, new_contents->GetSize());
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, NewTabGetsFocus) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  content::WebContents* ui_web_contents =
      window->GetWebUIBrowserUI()->web_ui()->GetWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(ui_web_contents));

  // Open a new tab (e.g. simulating the new tab action or dragging a new tab).
  GURL url = embedded_https_test_server().GetURL("a.com", "/defaultresponse");
  EXPECT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  content::WebContents* second_tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(second_tab);

  // The newly created active tab should get focus.
  EXPECT_TRUE(base::test::RunUntil([second_tab]() {
    return second_tab->GetRenderWidgetHostView() &&
           second_tab->GetRenderWidgetHostView()->HasFocus();
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, ColorProviderKeyIncognito) {
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(incognito_browser->GetProfile()->IsIncognitoProfile());
  auto* window = WebUIBrowserWindow::FromBrowser(incognito_browser);
  ASSERT_TRUE(window);
  ui::ColorProviderKey key = window->GetColorProviderKey();
  EXPECT_EQ(key.color_mode, ui::ColorProviderKey::ColorMode::kDark);
  EXPECT_EQ(key.user_color_source,
            ui::ColorProviderKey::UserColorSource::kGrayscale);
  EXPECT_EQ(key.custom_theme, nullptr);
  ASSERT_TRUE(window->widget());
  ui::ColorProviderKey widget_key =
      window->widget()->GetColorProviderKeyForTesting();
  EXPECT_EQ(widget_key.color_mode, ui::ColorProviderKey::ColorMode::kDark);
  EXPECT_EQ(widget_key.user_color_source,
            ui::ColorProviderKey::UserColorSource::kGrayscale);
  EXPECT_EQ(widget_key.custom_theme, nullptr);
  CloseBrowserSynchronously(incognito_browser);
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, IsVisibleOnScreenDelegatesToWidget) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->widget());
  EXPECT_EQ(window->IsVisibleOnScreen(), window->widget()->IsVisibleOnScreen());
#if !BUILDFLAG(IS_MAC)
  EXPECT_TRUE(window->IsVisibleOnScreen());
#endif
  window->widget()->Hide();
  EXPECT_FALSE(window->IsVisibleOnScreen());
  EXPECT_FALSE(window->widget()->IsVisibleOnScreen());
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, OwnedChildWidgetReceivesThemeChange) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->widget());

  views::Widget child_widget;
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_CONTROL);
  params.parent = window->widget()->GetNativeView();
  params.bounds = gfx::Rect(0, 0, 100, 100);
  child_widget.Init(std::move(params));

  class ThemeChangedObserver : public views::WidgetObserver {
   public:
    explicit ThemeChangedObserver(views::Widget* widget) {
      observation_.Observe(widget);
    }
    void OnWidgetThemeChanged(views::Widget* widget) override {
      ++theme_changed_count_;
    }
    int theme_changed_count() const { return theme_changed_count_; }

   private:
    int theme_changed_count_ = 0;
    base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
        this};
  } observer(&child_widget);

  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->SetUserColorAndBrowserColorVariant(
          SK_ColorCYAN, ui::mojom::BrowserColorVariant::kTonalSpot);

  EXPECT_TRUE(base::test::RunUntil(
      [&observer]() { return observer.theme_changed_count() > 0; }));
  EXPECT_EQ(child_widget.GetColorProviderKeyForTesting().user_color,
            SK_ColorCYAN);

  // Widget color overrides should suppress custom themes and apply to the key.
  window->widget()->SetColorModeOverride(
      ui::ColorProviderKey::ColorMode::kDark);
  window->widget()->SetUserColorOverride(SK_ColorMAGENTA);
  const ui::ColorProviderKey override_key =
      window->widget()->GetColorProviderKeyForTesting();
  EXPECT_EQ(override_key.color_mode, ui::ColorProviderKey::ColorMode::kDark);
  EXPECT_EQ(override_key.user_color, SK_ColorMAGENTA);
  EXPECT_EQ(override_key.user_color_source,
            ui::ColorProviderKey::UserColorSource::kAccent);
  EXPECT_EQ(override_key.custom_theme, nullptr);
  EXPECT_EQ(window->widget()->GetCustomTheme(), nullptr);
  EXPECT_EQ(window->widget()->GetThemeProvider(),
            &ThemeServiceFactory::GetForProfile(browser()->GetProfile())
                 ->GetDefaultThemeProvider());
}

class WebUIBrowserThemeOptimizationTest : public WebUIBrowserTest {
 protected:
  std::vector<base::test::FeatureRef> GetEnabledFeatures() const override {
    return {features::kWebium, ::features::kThemeChangeOptimization};
  }
};

IN_PROC_BROWSER_TEST_F(WebUIBrowserThemeOptimizationTest,
                       OwnedChildWidgetReceivesThemeChange) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->widget());

  content::WebContents* const initial_tab =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  ASSERT_TRUE(initial_tab);
  ASSERT_TRUE(content::WaitForLoadStop(initial_tab));
  ASSERT_TRUE(base::test::RunUntil([initial_tab]() {
    return initial_tab->GetOuterWebContents() != nullptr ||
           initial_tab->GetSurfaceEmbedConnector() != nullptr;
  }));

  views::Widget child_widget;
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_CONTROL);
  params.parent = window->widget()->GetNativeView();
  params.bounds = gfx::Rect(0, 0, 100, 100);
  child_widget.Init(std::move(params));

  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->SetUserColorAndBrowserColorVariant(
          SK_ColorGREEN, ui::mojom::BrowserColorVariant::kTonalSpot);

  EXPECT_TRUE(base::test::RunUntil([&child_widget]() {
    return child_widget.GetColorProviderKeyForTesting().user_color ==
           SK_ColorGREEN;
  }));
}

class WebUIBrowserEnterpriseIsolatedTest : public WebUIBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(WebUIBrowserEnterpriseIsolatedTest,
                       ColorProviderKeyEnterpriseIsolated) {
  BrowserWindowInterface* isolated_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());
  auto* window = WebUIBrowserWindow::FromBrowser(isolated_browser);
  ASSERT_TRUE(window);
  ui::ColorProviderKey key = window->GetColorProviderKey();
  EXPECT_EQ(key.color_mode, ui::ColorProviderKey::ColorMode::kLight);
  EXPECT_FALSE(key.user_color.has_value());
  EXPECT_EQ(key.user_color_source,
            ui::ColorProviderKey::UserColorSource::kBaseline);
  EXPECT_FALSE(key.scheme_variant.has_value());
  EXPECT_EQ(key.custom_theme, nullptr);
  CloseBrowserSynchronously(isolated_browser);
}

IN_PROC_BROWSER_TEST_F(
    WebUIBrowserEnterpriseIsolatedTest,
    ColorProviderKeyEnterpriseIsolatedWithParentCustomTheme) {
  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->SetUserColorAndBrowserColorVariant(
          SK_ColorMAGENTA, ui::mojom::BrowserColorVariant::kTonalSpot);

  BrowserWindowInterface* isolated_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());
  auto* window = WebUIBrowserWindow::FromBrowser(isolated_browser);
  ASSERT_TRUE(window);
  ui::ColorProviderKey key = window->GetColorProviderKey();
  EXPECT_EQ(key.color_mode, ui::ColorProviderKey::ColorMode::kLight);
  EXPECT_EQ(key.user_color_source,
            ui::ColorProviderKey::UserColorSource::kBaseline);
  EXPECT_EQ(key.custom_theme, nullptr);
  CloseBrowserSynchronously(isolated_browser);
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       SidePanelUIReturnsWebUIBrowserSidePanelUI) {
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  EXPECT_EQ(SidePanelUI::From(browser()), window->GetWebUIBrowserSidePanelUI());
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       SidePanelClearsDetachedFocusManagerOnCacheAndClose) {
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  auto* side_panel_ui = SidePanelUI::From(second_browser);
  ASSERT_TRUE(side_panel_ui);

  const SidePanelEntryKey bookmarks_key(SidePanelEntryId::kBookmarks);
  const SidePanelEntryKey reading_list_key(SidePanelEntryId::kReadingList);

  side_panel_ui->Show(bookmarks_key);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_ui->IsSidePanelEntryShowing(bookmarks_key); }));

  // Switching to another side panel caches the previous view. Its detached
  // FocusManager property must be cleared so it cannot dangle if the window
  // is destroyed before the cached view.
  side_panel_ui->Show(reading_list_key);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(reading_list_key);
  }));

  SidePanelEntry* bookmarks_entry =
      SidePanelRegistry::From(second_browser)->GetEntryForKey(bookmarks_key);
  ASSERT_TRUE(bookmarks_entry);
  ASSERT_TRUE(bookmarks_entry->CachedView());
  EXPECT_EQ(bookmarks_entry->CachedView()->GetProperty(
                views::kDetachedViewFocusManagerKey),
            nullptr);

  // Closing the window while a side panel is active and another is cached must
  // tear down side panel views before the Widget/FocusManager is destroyed.
  CloseBrowserSynchronously(second_browser);
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       UserEducationInitializedForWebUIBrowser) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(browser()));
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->widget());

  EXPECT_NE(gfx::NativeWindow(), window->GetNativeWindow());
  EXPECT_EQ(window->widget()->GetNativeWindow(), window->GetNativeWindow());

  auto* user_education = BrowserUserEducationInterface::From(browser());
  ASSERT_TRUE(user_education);
  const auto context = user_education->GetUserEducationContextForTesting();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsValid());

  auto* browser_context = context->AsA<BrowserUserEducationContext>();
  ASSERT_TRUE(browser_context);
  EXPECT_EQ(browser(), browser_context->GetBrowser());
  EXPECT_EQ(BrowserElements::From(browser())->GetContext(),
            browser_context->GetElementContext());
  EXPECT_EQ(window->GetAcceleratorProvider(),
            browser_context->GetAcceleratorProvider());
  EXPECT_NE(nullptr, BrowserElements::From(browser())->GetElement(
                         kBrowserViewElementId));

  // Wait for the initial tab to finish embedding so in-flight
  // GetGuestIdForTabId calls cannot race with test teardown.
  ASSERT_NO_FATAL_FAILURE(
      WaitForTabEmbedded(browser()->GetTabStripModel()->GetWebContentsAt(0)));
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       OwnedChildWidgetClosesBeforeFeaturesTeardown) {
  // Wait for the primary browser's initial tab to finish embedding so
  // in-flight GetGuestIdForTabId calls cannot race with test teardown.
  ASSERT_NO_FATAL_FAILURE(
      WaitForTabEmbedded(browser()->GetTabStripModel()->GetWebContentsAt(0)));

  class DestroyingObserver : public views::WidgetObserver {
   public:
    DestroyingObserver(BrowserWindowInterface* browser,
                       views::Widget* parent_widget,
                       views::Widget* child_widget)
        : browser_(browser->GetWeakPtr()),
          parent_widget_(parent_widget->GetWeakPtr()) {
      observation_.Observe(child_widget);
    }

    void OnWidgetDestroying(views::Widget* widget) override {
      destroyed_ = true;
      parent_widget_closed_ = parent_widget_ && parent_widget_->IsClosed();
      features_alive_ = browser_ && DesktopBrowserWindowCapabilities::From(
                                        browser_.get()) != nullptr;
      observation_.Reset();
    }

    bool destroyed() const { return destroyed_; }
    bool parent_widget_closed() const { return parent_widget_closed_; }
    bool features_alive() const { return features_alive_; }

   private:
    const base::WeakPtr<BrowserWindowInterface> browser_;
    const base::WeakPtr<views::Widget> parent_widget_;
    bool destroyed_ = false;
    bool parent_widget_closed_ = false;
    bool features_alive_ = false;
    base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
        this};
  };

  for (const bool close_via_tabs : {false, true}) {
    BrowserWindowInterface* second_browser =
        CreateBrowser(browser()->GetProfile());
    auto* window = WebUIBrowserWindow::FromBrowser(second_browser);
    ASSERT_TRUE(window);
    ASSERT_TRUE(window->widget());
    ASSERT_NO_FATAL_FAILURE(WaitForTabEmbedded(
        second_browser->GetTabStripModel()->GetWebContentsAt(0)));

    views::Widget child_widget;
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.parent = window->widget()->GetNativeView();
    params.bounds = gfx::Rect(0, 0, 100, 100);
    child_widget.Init(std::move(params));

    DestroyingObserver observer(second_browser, window->widget(),
                                &child_widget);

    if (close_via_tabs) {
      base::WeakPtr<BrowserWindowInterface> browser_weak =
          second_browser->GetWeakPtr();
      second_browser->GetTabStripModel()->CloseAllTabs();
      ASSERT_TRUE(base::test::RunUntil([&]() { return !browser_weak; }));
    } else {
      CloseBrowserSynchronously(second_browser);
    }

    EXPECT_TRUE(observer.destroyed());
    EXPECT_TRUE(observer.parent_widget_closed());
    EXPECT_TRUE(observer.features_alive());
  }
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       ExternalWidgetCloseNowDestroysBrowserSynchronously) {
  // Wait for the primary browser's initial tab to finish embedding so
  // in-flight GetGuestIdForTabId calls cannot race with test teardown.
  ASSERT_NO_FATAL_FAILURE(
      WaitForTabEmbedded(browser()->GetTabStripModel()->GetWebContentsAt(0)));

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  auto* window = WebUIBrowserWindow::FromBrowser(second_browser);
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->widget());

  ASSERT_NO_FATAL_FAILURE(WaitForTabEmbedded(
      second_browser->GetTabStripModel()->GetWebContentsAt(0)));

  bool browser_did_close = false;
  base::CallbackListSubscription close_subscription =
      second_browser->RegisterBrowserDidClose(base::BindLambdaForTesting(
          [&](BrowserWindowInterface*) { browser_did_close = true; }));
  base::WeakPtr<BrowserWindowInterface> browser_weak =
      second_browser->GetWeakPtr();

  window->widget()->CloseNow();

  EXPECT_TRUE(browser_did_close);
  EXPECT_FALSE(browser_weak);
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest, TabAndGroupAccessibility) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(browser()));
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->GetLocationBar());
  EXPECT_FALSE(window->GetLocationBar()->IsPermissionPromptChipVisible());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL("/title2.html")));
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);

  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  // Wait for both tabs to finish embedding so in-flight GetGuestIdForTabId
  // calls cannot race with test teardown.
  auto wait_for_tab_embedded = [](content::WebContents* tab_contents) {
    ASSERT_TRUE(tab_contents);
    ASSERT_TRUE(content::WaitForLoadStop(tab_contents));
    ASSERT_TRUE(base::test::RunUntil([tab_contents]() {
      return tab_contents->GetOuterWebContents() != nullptr ||
             tab_contents->GetSurfaceEmbedConnector() != nullptr;
    }));
  };
  ASSERT_NO_FATAL_FAILURE(
      wait_for_tab_embedded(tab_strip_model->GetWebContentsAt(0)));
  ASSERT_NO_FATAL_FAILURE(
      wait_for_tab_embedded(tab_strip_model->GetWebContentsAt(1)));
  tabs::TabInterface* tab0 = tab_strip_model->GetTabAtIndex(0);
  ASSERT_TRUE(tab0);

  std::u16string base_label =
      tabs::GetAccessibleTabLabel(tab0, /*is_for_tab=*/true);
  EXPECT_EQ(u"Title Of Awesomeness", base_label);
  EXPECT_EQ(u"Title Of Awesomeness",
            tabs::GetAccessibleTabLabel(tab0, /*is_for_tab=*/false));

  tab_groups::TabGroupId group_id = tab_strip_model->AddToNewGroup({0, 1});
  TabGroup* group = tab_strip_model->group_model()->GetTabGroup(group_id);
  ASSERT_TRUE(group);
  group->SetVisualData(tab_groups::TabGroupVisualData(
      u"Reading", tab_groups::TabGroupColorId::kBlue));

  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_TAB_AX_LABEL_NAMED_GROUP_FORMAT,
                                       base_label, u"Reading"),
            tabs::GetAccessibleTabLabel(tab0, /*is_for_tab=*/true));
  EXPECT_NE(std::u16string::npos, tab_groups::GetGroupContentString(group).find(
                                      u"Title Of Awesomeness"));

  tabs::TabGroupDataObserver group_observer(group);
  const tabs::TabGroupData& group_data = group_observer.tab_group_data();
  EXPECT_NE(
      std::u16string::npos,
      tab_groups::GetHoverCardAccessibilityText(group_data).find(u"Reading"));
  EXPECT_FALSE(
      tab_groups::GetFocusedGroupAccessibilityText(group_data).empty());
  EXPECT_FALSE(
      tab_groups::GetEphemeralGroupAccessibilityText(group_data).empty());
}

namespace {

class WebUIBrowserFreezingVoteTest : public InProcessBrowserTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {features::kWebium, features::kTabGroupsFocusing}, {});
    InProcessBrowserTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(WebUIBrowserFreezingVoteTest,
                       CollapsedGroupAndFocusModeFreezingVotes) {
  ASSERT_EQ(BrowserView::GetBrowserViewForBrowser(browser()), nullptr);

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);

  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(model->count(), 4);

  // Wait for all tabs to finish embedding so in-flight GetGuestIdForTabId calls
  // cannot race with test teardown.
  auto wait_for_tab_embedded = [](content::WebContents* tab_contents) {
    ASSERT_TRUE(tab_contents);
    ASSERT_TRUE(content::WaitForLoadStop(tab_contents));
    ASSERT_TRUE(base::test::RunUntil([tab_contents]() {
      return tab_contents->GetOuterWebContents() != nullptr ||
             tab_contents->GetSurfaceEmbedConnector() != nullptr;
    }));
  };
  for (int i = 0; i < model->count(); ++i) {
    ASSERT_NO_FATAL_FAILURE(wait_for_tab_embedded(model->GetWebContentsAt(i)));
  }

  const tab_groups::TabGroupId group1 = model->AddToNewGroup({0, 1});
  const tab_groups::TabGroupId group2 = model->AddToNewGroup({2, 3});

  auto has_vote = [&](int index, FreezingVoteReason reason) {
    const auto* controller =
        tabs::TabFreezingVoteController::From(model->GetTabAtIndex(index));
    return controller && controller->HasFreezingVote(reason);
  };

  // Collapse group2 and verify kCollapsedGroup votes without a Views TabStrip.
  model->ChangeTabGroupVisuals(
      group2,
      tab_groups::TabGroupVisualData(u"", tab_groups::TabGroupColorId::kBlue,
                                     /*is_collapsed=*/true));
  EXPECT_FALSE(has_vote(0, FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(has_vote(1, FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(has_vote(2, FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(has_vote(3, FreezingVoteReason::kCollapsedGroup));

  // Focus group1 while group2 is collapsed: group2 holds both votes.
  model->EnterFocusMode(group1);
  EXPECT_FALSE(has_vote(0, FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(has_vote(1, FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(has_vote(2, FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(has_vote(2, FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(has_vote(3, FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(has_vote(3, FreezingVoteReason::kFocusedGroup));

  // Exit focus mode: only kFocusedGroup votes are released.
  model->ExitFocusMode();
  EXPECT_TRUE(has_vote(2, FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(has_vote(2, FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(has_vote(3, FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(has_vote(3, FreezingVoteReason::kFocusedGroup));

  // Expand group2: kCollapsedGroup votes are released.
  model->ChangeTabGroupVisuals(
      group2,
      tab_groups::TabGroupVisualData(u"", tab_groups::TabGroupColorId::kBlue,
                                     /*is_collapsed=*/false));
  EXPECT_FALSE(has_vote(2, FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(has_vote(3, FreezingVoteReason::kCollapsedGroup));
}

class WebUIBrowserGroupBubblesTest : public InProcessBrowserTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {features::kWebium, features::kTabGroupsFocusing,
         features::kNonGroupFocus, data_sharing::features::kDataSharingFeature},
        {});
    InProcessBrowserTest::SetUp();
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&WebUIBrowserGroupBubblesTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // Wait for the WebUI browser shell to finish embedding the initial tab so
    // in-flight GetGuestIdForTabId calls cannot race with test teardown.
    WaitForTabEmbedded(browser()->GetTabStripModel()->GetActiveWebContents());
  }

  void WaitForTabEmbedded(content::WebContents* tab_contents) {
    ASSERT_TRUE(tab_contents);
    ASSERT_TRUE(content::WaitForLoadStop(tab_contents));
    ASSERT_TRUE(base::test::RunUntil([tab_contents]() {
      return tab_contents->GetOuterWebContents() != nullptr ||
             tab_contents->GetSurfaceEmbedConnector() != nullptr;
    }));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              send_tab_to_self::StubSendTabToSelfSyncService>();
        }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(WebUIBrowserGroupBubblesTest,
                       TabGroupEditorAndEphemeralPromotionBubbles) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(browser()));
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->widget());

  TabStripModel* model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group = model->AddToNewGroup({0});

  std::unique_ptr<views::Widget> editor_widget = TabGroupEditorBubbleView::Show(
      browser(), group, window->widget()->GetContentsView(),
      gfx::Rect(100, 40, 80, 28), /*stop_context_menu_propagation=*/false);
  ASSERT_TRUE(editor_widget);
  ASSERT_TRUE(editor_widget->GetContentsView());

  ui::AcceleratorProvider* const accelerator_provider =
      window->GetAcceleratorProvider();
  ASSERT_TRUE(accelerator_provider);

  ui::Accelerator new_tab_accelerator;
  ASSERT_TRUE(accelerator_provider->GetAcceleratorForCommandId(
      IDC_ADD_NEW_TAB_TO_GROUP, &new_tab_accelerator));
  views::View* const new_tab_button =
      editor_widget->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_NEW_TAB_IN_GROUP);
  ASSERT_TRUE(new_tab_button);
  EXPECT_NE(std::u16string::npos,
            new_tab_button->GetViewAccessibility().GetCachedName().find(
                new_tab_accelerator.GetShortcutText()));

  ui::Accelerator close_group_accelerator;
  ASSERT_TRUE(accelerator_provider->GetAcceleratorForCommandId(
      IDC_CLOSE_TAB_GROUP, &close_group_accelerator));
  views::View* const close_group_button =
      editor_widget->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP);
  ASSERT_TRUE(close_group_button);
  EXPECT_NE(std::u16string::npos,
            close_group_button->GetViewAccessibility().GetCachedName().find(
                close_group_accelerator.GetShortcutText()));

  editor_widget->CloseNow();

  // Ephemeral group promotion bubble path via TabGroupEditorBubbleView::Show.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/true);
  WaitForTabEmbedded(model->GetWebContentsAt(1));
  const std::optional<tab_groups::TabGroupId> ephemeral_group =
      model->EnterFocusMode({1});
  ASSERT_TRUE(ephemeral_group.has_value());
  ASSERT_TRUE(model->IsEphemeralTabGroup(*ephemeral_group));

  std::unique_ptr<views::Widget> promo_widget = TabGroupEditorBubbleView::Show(
      browser(), *ephemeral_group, window->widget()->GetContentsView(),
      gfx::Rect(180, 40, 80, 28), /*stop_context_menu_propagation=*/false);
  ASSERT_TRUE(promo_widget);
  ASSERT_TRUE(promo_widget->widget_delegate());
  ASSERT_TRUE(promo_widget->widget_delegate()->GetContentsView());
  EXPECT_EQ(EphemeralTabGroupPromotionBubbleView::
                kEphemeralTabGroupPromotionBubbleViewId,
            promo_widget->widget_delegate()->GetContentsView()->GetProperty(
                views::kElementIdentifierKey));
  promo_widget->CloseNow();
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserGroupBubblesTest,
                       RecentActivityActionAndDataSharingFlows) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(browser()));
  ASSERT_EQ(nullptr, ToolbarButtonProvider::From(browser()));
  auto* window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);

  // Wait for WebShell tracked elements (e.g. location bar) to register.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return BrowserElements::From(browser())->GetElement(
               kLocationBarElementId) != nullptr;
  }));

  TabStripModel* model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group = model->AddToNewGroup({0});

  // Exercise kActionShowCollaborationRecentActivity without BrowserView.
  auto* recent_activity_coordinator =
      RecentActivityBubbleCoordinator::From(browser());
  ASSERT_TRUE(recent_activity_coordinator);
  auto* action_item = actions::ActionManager::Get().FindAction(
      kActionShowCollaborationRecentActivity,
      BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  action_item->InvokeAction();
  ASSERT_TRUE(recent_activity_coordinator->IsShowing());
  RecentActivityBubbleDialogView* activity_bubble =
      recent_activity_coordinator->GetBubble();
  ASSERT_TRUE(activity_bubble);

  // Re-invoking while showing must not crash.
  action_item->InvokeAction();
  EXPECT_EQ(activity_bubble, recent_activity_coordinator->GetBubble());
  activity_bubble->GetWidget()->CloseNow();

  // Exercise DataSharingBubbleController share flow (anchored via
  // BrowserElements) and join modal flow (parented on native window).
  auto* sync_service = tab_groups::TabGroupSyncServiceFactory::GetForProfile(
      browser()->GetProfile());
  ASSERT_TRUE(sync_service);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return sync_service->GetGroup(group).has_value(); }));

  auto* data_sharing_controller = DataSharingBubbleController::From(browser());
  ASSERT_TRUE(data_sharing_controller);
  data_sharing_controller->Show(
      data_sharing::RequestInfo(group, data_sharing::FlowType::kShare));
  ASSERT_TRUE(data_sharing_controller->BubbleViewForTesting());
  base::WeakPtr<views::Widget> share_widget =
      data_sharing_controller->BubbleViewForTesting()
          ->GetWidget()
          ->GetWeakPtr();
  data_sharing_controller->Close();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !share_widget; }));

  data_sharing::GroupToken token(data_sharing::GroupId("group_id"),
                                 "access_token");
  data_sharing_controller->Show(
      data_sharing::RequestInfo(token, data_sharing::FlowType::kJoin));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !views::ElementTrackerViews::GetInstance()
                ->GetAllMatchingViewsInAnyContext(kDataSharingBubbleElementId)
                .empty();
  }));
  data_sharing_controller->Close();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return views::ElementTrackerViews::GetInstance()
        ->GetAllMatchingViewsInAnyContext(kDataSharingBubbleElementId)
        .empty();
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserGroupBubblesTest,
                       SendTabToSelfBubbleAnchorsWithoutToolbarButtonProvider) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(browser()));
  ASSERT_EQ(nullptr, ToolbarButtonProvider::From(browser()));

  // Wait for the WebShell avatar button tracked element to be registered.
  ui::TrackedElement* avatar_element = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    avatar_element = BrowserElements::From(browser())->GetElement(
        kToolbarAvatarButtonElementId);
    return avatar_element != nullptr;
  }));

  auto* sync_service =
      static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
          SendTabToSelfSyncServiceFactory::GetForProfile(
              browser()->GetProfile()));
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      send_tab_to_self::EntryPointDisplayReason::kOfferFeature);

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  auto* controller = send_tab_to_self::SendTabToSelfBubbleController::
      GetOrCreateForWebContents(web_contents);
  ASSERT_TRUE(controller);

  controller->ShowBubble(send_tab_to_self::ShareEntryPoint::kTabMenu);
  ASSERT_TRUE(controller->IsBubbleShown());
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_TRUE(bubble_view->IsSameAnchor(views::BubbleAnchor(avatar_element)));
  bubble_view->GetWidget()->CloseNow();
}

IN_PROC_BROWSER_TEST_F(WebUIBrowserTest,
                       HelpBubbleBrowserLookupAndPaneAccelerators) {
  auto* const window = WebUIBrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(window);
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(browser()));

  // Wait for the initial tab to finish embedding to avoid GetGuestIdForTabId
  // shutdown races.
  content::WebContents* const initial_tab =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  ASSERT_TRUE(initial_tab);
  ASSERT_TRUE(content::WaitForLoadStop(initial_tab));
  ASSERT_TRUE(base::test::RunUntil([initial_tab]() {
    return initial_tab->GetOuterWebContents() != nullptr ||
           initial_tab->GetSurfaceEmbedConnector() != nullptr;
  }));

  views::View* const host_view = window->widget()->GetContentsView();
  ASSERT_TRUE(host_view);
  EXPECT_EQ(browser(),
            BrowserFeaturePromoController::GetBrowserForView(host_view));

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kHostViewElementId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementId);
  views::View* const subregion_host =
      host_view->AddChildView(std::make_unique<views::View>());
  subregion_host->SetProperty(views::kElementIdentifierKey, kHostViewElementId);
  {
    views::ViewSubregionAnchor subregion(kTestElementId, *subregion_host);
    EXPECT_EQ(browser(),
              BrowserFeaturePromoController::GetBrowserForElement(&subregion));

    BrowserHelpBubbleDelegate delegate;
    EXPECT_FALSE(delegate.GetPaneNavigationAccelerators(&subregion).empty());
  }
  host_view->RemoveChildViewT(subregion_host);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  EXPECT_EQ(nullptr, webui::GetBrowserWindowInterface(web_contents.get()));
  views::WebView* const web_view = host_view->AddChildView(
      std::make_unique<views::WebView>(browser()->GetProfile()));
  web_view->SetWebContents(web_contents.get());

  {
    const ui::ElementContext context =
        views::ElementTrackerViews::GetContextForView(host_view);
    ui::TrackedElementHandler tracked_handler(web_contents.get(), context);
    tracked_handler.SetWebViewForTesting(web_view);
    ui::TrackedElementWebUI webui_element(&tracked_handler, kTestElementId, "1",
                                          context);
    EXPECT_EQ(browser(), BrowserFeaturePromoController::GetBrowserForElement(
                             &webui_element));
  }

  web_view->SetWebContents(nullptr);
  host_view->RemoveChildViewT(web_view);
}
