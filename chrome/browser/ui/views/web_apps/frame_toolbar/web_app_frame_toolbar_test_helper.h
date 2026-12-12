// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_WEB_APPS_FRAME_TOOLBAR_WEB_APP_FRAME_TOOLBAR_TEST_HELPER_H_
#define CHROME_BROWSER_UI_VIEWS_WEB_APPS_FRAME_TOOLBAR_WEB_APP_FRAME_TOOLBAR_TEST_HELPER_H_

#include <memory>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/web_contents.h"

class BrowserFrameView;
class BrowserView;
class BrowserWindowInterface;
class Profile;
class GURL;
class WebAppFrameToolbarView;
class WebAppOriginText;

namespace base {
class ScopedTempDir;
}  // namespace base

namespace net::test_server {
class EmbeddedTestServer;
}  // namespace net::test_server

namespace views {
class View;
}  // namespace views

namespace web_app {
class BundledIsolatedWebApp;
class IsolatedWebAppUrlInfo;
struct WebAppInstallInfo;
}  // namespace web_app

// Mixin for setting up and launching a web app in a browser test.
class WebAppFrameToolbarTestHelper {
 public:
  WebAppFrameToolbarTestHelper();
  WebAppFrameToolbarTestHelper(const WebAppFrameToolbarTestHelper&) = delete;
  WebAppFrameToolbarTestHelper& operator=(const WebAppFrameToolbarTestHelper&) =
      delete;
  ~WebAppFrameToolbarTestHelper();

  // Installs but does not launch a web app with the given `start_url`. This
  // does not modify state of this test helper.
  webapps::AppId InstallWebApp(Profile* profile, const GURL& start_url);

  // These methods install and launch the given web app; additionally the
  // various getters in this test helper will start returning objects and
  // views related to this latest launched web app.
  webapps::AppId InstallAndLaunchWebApp(Profile* profile,
                                        const GURL& start_url);
  webapps::AppId InstallAndLaunchWebApp(BrowserWindowInterface* browser,
                                        const GURL& start_url);
  webapps::AppId InstallAndLaunchCustomWebApp(
      BrowserWindowInterface* browser,
      std::unique_ptr<web_app::WebAppInstallInfo> web_app_info,
      const GURL& start_url);
  web_app::IsolatedWebAppUrlInfo InstallAndLaunchIsolatedWebApp(
      Profile* profile,
      web_app::BundledIsolatedWebApp* iwa);

  void LaunchWebAppBrowserAndWait(Profile* profile,
                                  const webapps::AppId& app_id);

  void ReparentWebContentsIntoAppBrowserAndWait(content::WebContents* contents,
                                                const webapps::AppId& app_id);

  GURL LoadTestPageWithDataAndGetURL(
      net::test_server::EmbeddedTestServer* embedded_test_server,
      base::ScopedTempDir* temp_dir,
      std::string_view test_html);

  GURL LoadWindowControlsOverlayTestPageWithDataAndGetURL(
      net::test_server::EmbeddedTestServer* embedded_test_server,
      base::ScopedTempDir* temp_dir);

  // Loads a page where the whole WebContents is a draggable region.
  GURL LoadWholeAppIsDraggableTestPageWithDataAndGetURL(
      net::test_server::EmbeddedTestServer* embedded_test_server,
      base::ScopedTempDir* temp_dir);

  // WebContents is used to run JS to parse rectangle values into a list value.
  static base::ListValue GetXYWidthHeightListValue(
      content::WebContents* web_contents,
      const std::string& rect_value_list,
      const std::string& rect_var_name);

  // WebContents is used to run JS to parse rectangle values into a rectangle
  // object.
  static gfx::Rect GetXYWidthHeightRect(content::WebContents* web_contents,
                                        const std::string& rect_value_list,
                                        const std::string& rect_var_name);

  // Add window-controls-overlay's ongeometrychange callback into the document.
  void SetupGeometryChangeCallback(content::WebContents* web_contents);

  void TestDraggableRegions();

  // Opens a new popup window from |app_browser_| by running
  // |window_open_script| and returns the |BrowserView| it opened in.
  BrowserView* OpenPopup(const std::string& window_open_script);

  static void GrantWindowManagementPermission(
      content::WebContents* web_contents);
  void GrantWindowManagementPermission();

  // Accessors for the latest launched web app. `app_browser()` and
  // `GetBrowserView()` return nullptr if no app browser has been set yet, or
  // once it has closed; the other views must only be requested while it is
  // open. Views are looked up on each call rather than cached, so they can't
  // outlive the app browser's widget.
  BrowserWindowInterface* app_browser();
  BrowserView* GetBrowserView();
  BrowserFrameView* GetFrameView();
  views::View* GetRootView();
  WebAppFrameToolbarView* GetWebAppFrameToolbar();
  WebAppOriginText* origin_text_view();
  void SetOriginTextLabelForTesting(const std::u16string& label_text);
  void SetViewFromAppBrowser(BrowserWindowInterface* app_browser);

 private:
  void OnAppBrowserDidClose(BrowserWindowInterface* browser);

  // Cleared in OnAppBrowserDidClose(), before the browser is destroyed. This
  // can happen mid-test, or when InProcessBrowserTest closes all browsers,
  // which is before the test fixture that owns this helper is destroyed.
  raw_ptr<BrowserWindowInterface> app_browser_ = nullptr;
  base::CallbackListSubscription app_browser_did_close_subscription_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_WEB_APPS_FRAME_TOOLBAR_WEB_APP_FRAME_TOOLBAR_TEST_HELPER_H_
