// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_test_helper.h"

#include <string_view>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_view.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_origin_text.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_toolbar_button_container.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/hit_test.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/frame_view.h"
#include "url/gurl.h"

WebAppFrameToolbarTestHelper::WebAppFrameToolbarTestHelper() {
  WebAppToolbarButtonContainer::DisableAnimationForTesting(true);
}

WebAppFrameToolbarTestHelper::~WebAppFrameToolbarTestHelper() = default;

webapps::AppId WebAppFrameToolbarTestHelper::InstallWebApp(
    Profile* profile,
    const GURL& start_url) {
  auto web_app_info =
      web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
  web_app_info->scope = start_url.GetWithoutFilename();
  web_app_info->title = u"A minimal-ui app";
  web_app_info->display_mode = web_app::DisplayMode::kMinimalUi;
  web_app_info->user_display_mode =
      web_app::mojom::UserDisplayMode::kStandalone;

  return web_app::test::InstallWebApp(profile, std::move(web_app_info));
}

webapps::AppId WebAppFrameToolbarTestHelper::InstallAndLaunchWebApp(
    Profile* profile,
    const GURL& start_url) {
  webapps::AppId app_id = InstallWebApp(profile, start_url);
  content::TestNavigationObserver navigation_observer(start_url);
  navigation_observer.StartWatchingNewWebContents();
  BrowserWindowInterface* app_browser =
      web_app::LaunchWebAppBrowser(profile, app_id);
  navigation_observer.WaitForNavigationFinished();

  SetViewFromAppBrowser(app_browser);
  return app_id;
}

webapps::AppId WebAppFrameToolbarTestHelper::InstallAndLaunchWebApp(
    BrowserWindowInterface* browser,
    const GURL& start_url) {
  return InstallAndLaunchWebApp(browser->GetProfile(), start_url);
}

webapps::AppId WebAppFrameToolbarTestHelper::InstallAndLaunchCustomWebApp(
    BrowserWindowInterface* browser,
    std::unique_ptr<web_app::WebAppInstallInfo> web_app_info,
    const GURL& start_url) {
  webapps::AppId app_id = web_app::test::InstallWebApp(browser->GetProfile(),
                                                       std::move(web_app_info));
  content::TestNavigationObserver navigation_observer(start_url);
  navigation_observer.StartWatchingNewWebContents();
  BrowserWindowInterface* app_browser =
      web_app::LaunchWebAppBrowser(browser->GetProfile(), app_id);
  navigation_observer.WaitForNavigationFinished();

  SetViewFromAppBrowser(app_browser);
  return app_id;
}

web_app::IsolatedWebAppUrlInfo
WebAppFrameToolbarTestHelper::InstallAndLaunchIsolatedWebApp(
    Profile* profile,
    web_app::BundledIsolatedWebApp* iwa) {
  web_app::IsolatedWebAppUrlInfo url_info = iwa->InstallChecked(profile);
  content::RenderFrameHost* app_frame =
      web_app::OpenIsolatedWebApp(profile, url_info.app_id());
  BrowserWindowInterface* app_browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          content::WebContents::FromRenderFrameHost(app_frame));

  SetViewFromAppBrowser(app_browser);
  return url_info;
}

void WebAppFrameToolbarTestHelper::LaunchWebAppBrowserAndWait(
    Profile* profile,
    const webapps::AppId& app_id) {
  SetViewFromAppBrowser(web_app::LaunchWebAppBrowserAndWait(profile, app_id));
}

void WebAppFrameToolbarTestHelper::ReparentWebContentsIntoAppBrowserAndWait(
    content::WebContents* contents,
    const webapps::AppId& app_id) {
  base::test::TestFuture<content::WebContents*> future;
  web_app::ReparentWebContentsIntoAppBrowser(contents, app_id,
                                             future.GetCallback());
  content::WebContents* reparented_contents = future.Get();
  CHECK(reparented_contents);
  BrowserWindowInterface* app_browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          reparented_contents);
  CHECK(app_browser);
  SetViewFromAppBrowser(app_browser);
}

GURL WebAppFrameToolbarTestHelper::
    LoadWindowControlsOverlayTestPageWithDataAndGetURL(
        net::test_server::EmbeddedTestServer* embedded_test_server,
        base::ScopedTempDir* temp_dir) {
  return LoadTestPageWithDataAndGetURL(embedded_test_server, temp_dir, R"(
    <!DOCTYPE html>
    <style>
    body {
      background: blue;
    }
    @media (display-mode: window-controls-overlay) {
      body {
        background: red;
      }
    }
    #draggable {
      app-region: drag;
      position: absolute;
      top: 100px;
      left: 100px;
      height: 10px;
      width: 10px;
    }
    #non-draggable {
      app-region: no-drag;
      position: relative;
      top: 5px;
      left: 5px;
      height: 2px;
      width: 2px;
    }
    #target {
      padding-left: env(titlebar-area-x);
      padding-right: env(titlebar-area-width);
      padding-top: env(titlebar-area-y);
      padding-bottom: env(titlebar-area-height);
    }
    </style>
    <div id='draggable'>
      <div id='non-draggable'></div>
    </div>
    <div id='target'></div>
    )");
}

GURL WebAppFrameToolbarTestHelper::
    LoadWholeAppIsDraggableTestPageWithDataAndGetURL(
        net::test_server::EmbeddedTestServer* embedded_test_server,
        base::ScopedTempDir* temp_dir) {
  return LoadTestPageWithDataAndGetURL(embedded_test_server, temp_dir, R"(
    <!DOCTYPE html>
    <style>
      div {
        app-region: drag;
        width: 100%;
        height: 100%;
        padding: 0px;
        margin: 0px;
        position: absolute;
      }
      body {
        padding: 0px;
        margin: 0px;
      }
    </style>
    <div>Hello draggable world</div>
  )");
}

GURL WebAppFrameToolbarTestHelper::LoadTestPageWithDataAndGetURL(
    net::test_server::EmbeddedTestServer* embedded_test_server,
    base::ScopedTempDir* temp_dir,
    std::string_view test_html) {
  // Write kTestHTML to a temporary file that can be later reached at
  // http://127.0.0.1/test_file_*.html.
  static int s_test_file_number = 1;
  base::FilePath file_path = temp_dir->GetPath().AppendASCII(
      base::StringPrintf("test_file_%d.html", s_test_file_number++));
  base::ScopedAllowBlockingForTesting allow_temp_file_writing;
  base::WriteFile(file_path, test_html);
  GURL url =
      embedded_test_server->GetURL("/" + file_path.BaseName().AsUTF8Unsafe());
  return url;
}

base::ListValue WebAppFrameToolbarTestHelper::GetXYWidthHeightListValue(
    content::WebContents* web_contents,
    const std::string& rect_value_list,
    const std::string& rect_var_name) {
  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), rect_value_list));
  return EvalJs(web_contents, rect_var_name).TakeValue().TakeList();
}

gfx::Rect WebAppFrameToolbarTestHelper::GetXYWidthHeightRect(
    content::WebContents* web_contents,
    const std::string& rect_value_list,
    const std::string& rect_var_name) {
  base::ListValue rect_list =
      GetXYWidthHeightListValue(web_contents, rect_value_list, rect_var_name);
  return gfx::Rect(rect_list[0].GetInt(), rect_list[1].GetInt(),
                   rect_list[2].GetInt(), rect_list[3].GetInt());
}

void WebAppFrameToolbarTestHelper::SetupGeometryChangeCallback(
    content::WebContents* web_contents) {
  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), R"(
    window.geometrychangeCount = 0;
    window.overlay_rect_from_event = null;
    window.overlay_visible_from_event = null;
    document.title = 'beforegeometrychange';
    navigator.windowControlsOverlay.ongeometrychange = (e) => {
      window.geometrychangeCount++;
      window.overlay_rect_from_event = e.titlebarAreaRect;
      window.overlay_visible_from_event = e.visible;
      document.title = 'ongeometrychange';
    }
  )"));
}

// TODO(crbug.com/40809857): Flaky.
void WebAppFrameToolbarTestHelper::TestDraggableRegions() {
  views::FrameView* frame_view =
      GetBrowserView()->GetWidget()->non_client_view()->frame_view();

  // Draggable regions take some time to initialize after opening and tests fail
  // if not exhausting the run loop before checking the value.
  base::RunLoop run_loop;
  run_loop.RunUntilIdle();

  // Validate that a point marked "app-region: drag" is draggable. The draggable
  // region is defined in the kTestHTML of WebAppFrameToolbarTestHelper's
  // LoadWindowControlsOverlayTestPageWithDataAndGetURL.
  gfx::Point draggable_point(100, 100);
  views::View::ConvertPointToTarget(GetBrowserView()->GetContentsView(),
                                    frame_view, &draggable_point);

  EXPECT_EQ(frame_view->NonClientHitTest(draggable_point), HTCAPTION);

  EXPECT_FALSE(GetBrowserView()->ShouldDescendIntoChildForEventHandling(
      GetBrowserView()->GetWidget()->GetNativeView(), draggable_point));

  // Validate that a point marked "app-region: no-drag" within a draggable
  // region is not draggable.
  gfx::Point non_draggable_point(106, 106);
  views::View::ConvertPointToTarget(GetBrowserView()->GetContentsView(),
                                    frame_view, &non_draggable_point);

  EXPECT_EQ(frame_view->NonClientHitTest(non_draggable_point), HTCLIENT);

  EXPECT_TRUE(GetBrowserView()->ShouldDescendIntoChildForEventHandling(
      GetBrowserView()->GetWidget()->GetNativeView(), non_draggable_point));

  // Validate that a point at the border that does not intersect with the
  // overlays is not marked as draggable.
  constexpr gfx::Point kBorderPoint(100, 1);
  EXPECT_NE(frame_view->NonClientHitTest(kBorderPoint), HTCAPTION);
  EXPECT_TRUE(GetBrowserView()->ShouldDescendIntoChildForEventHandling(
      GetBrowserView()->GetWidget()->GetNativeView(), kBorderPoint));

  // Validate that draggable region does not clear after history.replaceState is
  // invoked.
  std::string kHistoryReplaceState =
      "history.replaceState({ test: 'test' }, null);";
  EXPECT_TRUE(
      ExecJs(GetBrowserView()->GetActiveWebContents(), kHistoryReplaceState));
  EXPECT_FALSE(GetBrowserView()->ShouldDescendIntoChildForEventHandling(
      GetBrowserView()->GetWidget()->GetNativeView(), draggable_point));

  // Validate that the draggable region is reset on navigation and the point is
  // no longer draggable.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(GetBrowserView()->browser(),
                                           GURL("http://example.test/")));
  EXPECT_NE(frame_view->NonClientHitTest(draggable_point), HTCAPTION);
  EXPECT_TRUE(GetBrowserView()->ShouldDescendIntoChildForEventHandling(
      GetBrowserView()->GetWidget()->GetNativeView(), draggable_point));
}

BrowserView* WebAppFrameToolbarTestHelper::OpenPopup(
    const std::string& window_open_script) {
  content::ExecuteScriptAsync(GetBrowserView()->GetActiveWebContents(),
                              window_open_script);
  BrowserWindowInterface* popup = ui_test_utils::WaitForBrowserToOpen();
  EXPECT_NE(app_browser_, popup);
  EXPECT_TRUE(popup);

  BrowserView* popup_browser_view =
      BrowserView::GetBrowserViewForBrowser(popup);
  EXPECT_TRUE(content::WaitForRenderFrameReady(
      popup_browser_view->GetActiveWebContents()->GetPrimaryMainFrame()));

  return popup_browser_view;
}

void WebAppFrameToolbarTestHelper::GrantWindowManagementPermission(
    content::WebContents* web_contents) {
  permissions::PermissionRequestManager::FromWebContents(web_contents)
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ALL);
  ASSERT_TRUE(ExecJs(web_contents, "window.getScreenDetails();"));
  content::WaitForLoadStop(web_contents);

  constexpr std::string_view permission_query_script = R"(
      navigator.permissions.query({
        name: 'window-management'
      }).then(res => res.state)
    )";
  ASSERT_EQ("granted", EvalJs(web_contents, permission_query_script));
}

void WebAppFrameToolbarTestHelper::GrantWindowManagementPermission() {
  return GrantWindowManagementPermission(
      GetBrowserView()->GetActiveWebContents());
}

WebAppOriginText* WebAppFrameToolbarTestHelper::origin_text_view() {
  return static_cast<WebAppOriginText*>(
      GetWebAppFrameToolbar()->GetViewByID(VIEW_ID_WEB_APP_ORIGIN_TEXT));
}

void WebAppFrameToolbarTestHelper::SetOriginTextLabelForTesting(
    const std::u16string& label_text) {
  origin_text_view()->label_->SetText(label_text);
}

BrowserWindowInterface* WebAppFrameToolbarTestHelper::app_browser() {
  return app_browser_;
}

BrowserView* WebAppFrameToolbarTestHelper::GetBrowserView() {
  return app_browser_ ? BrowserView::GetBrowserViewForBrowser(app_browser_)
                      : nullptr;
}

BrowserFrameView* WebAppFrameToolbarTestHelper::GetFrameView() {
  return static_cast<BrowserFrameView*>(
      GetBrowserView()->GetWidget()->non_client_view()->frame_view());
}

views::View* WebAppFrameToolbarTestHelper::GetRootView() {
  return GetBrowserView()->GetWidget()->GetRootView();
}

WebAppFrameToolbarView* WebAppFrameToolbarTestHelper::GetWebAppFrameToolbar() {
  return GetBrowserView()->web_app_frame_toolbar_for_testing();
}

void WebAppFrameToolbarTestHelper::SetViewFromAppBrowser(
    BrowserWindowInterface* app_browser) {
  ASSERT_TRUE(app_browser);
  app_browser_ = app_browser;
  app_browser_did_close_subscription_ = app_browser_->RegisterBrowserDidClose(
      base::BindRepeating(&WebAppFrameToolbarTestHelper::OnAppBrowserDidClose,
                          base::Unretained(this)));

  ASSERT_TRUE(GetWebAppFrameToolbar());
  EXPECT_TRUE(GetWebAppFrameToolbar()->GetVisible());
}

void WebAppFrameToolbarTestHelper::OnAppBrowserDidClose(
    BrowserWindowInterface* browser) {
  EXPECT_EQ(browser, app_browser_.get());
  app_browser_ = nullptr;
  app_browser_did_close_subscription_ = {};
}
