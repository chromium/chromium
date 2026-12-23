// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/strings/stringprintf.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/run_until.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/base/web_view_focus_helper.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/update_user_activation_state_interceptor.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/interaction_test_util_views.h"

namespace web_app {

namespace {

content::RenderFrameHost* GetMainFrame(const BrowserWindowInterface& browser) {
  return browser.tab_strip_model()
      ->GetActiveWebContents()
      ->GetPrimaryMainFrame();
}

std::vector<content::WebContents*> GetAllWebContents(
    BrowserWindowInterface* browser) {
  std::vector<content::WebContents*> web_contents = {
      browser->tab_strip_model()->GetActiveWebContents()};
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  if (WebUIToolbarWebView* webui_toolbar =
          browser_view->toolbar_button_provider()
              ->GetWebUIToolbarViewForTesting()) {
    if (content::WebContents* toolbar_contents =
            webui_toolbar->GetWebViewForTesting()->web_contents()) {
      web_contents.push_back(toolbar_contents);
    }
  }
  return web_contents;
}

bool IsMainFrameFocused(BrowserWindowInterface* browser) {
  return content::EvalJs(GetMainFrame(*browser), "document.hasFocus()",
                         content::EXECUTE_SCRIPT_NO_USER_GESTURE)
      .ExtractBool();
}

bool WaitForMainFrameToFocus(BrowserWindowInterface* browser) {
  views::FocusManager* focus_manager =
      BrowserView::GetBrowserViewForBrowser(browser)->GetFocusManager();
  std::vector<content::WebContents*> web_contents = GetAllWebContents(browser);

  return base::test::RunUntil([&]() {
    ui_test_utils::FocusChangeObserver observer(focus_manager, web_contents);
    if (GetMainFrame(*browser)->GetView()->HasFocus() &&
        IsMainFrameFocused(browser)) {
      return true;
    }

    observer.WaitForFocusChange(base::Seconds(1));
    return GetMainFrame(*browser)->GetView()->HasFocus() &&
           IsMainFrameFocused(browser);
  });
}

bool IsWindowActive(BrowserWindowInterface* browser) {
  return browser->GetWindow()->IsActive();
}

// Struct to make test parameterization clearer than std::tuple.
struct TestParams {
  bool is_wm_permission_declared;  // In the manifest
  bool is_wm_permission_granted;   // In content settings

  std::string ToString() const {
    return base::StringPrintf(
        "Permission%s_%s",
        is_wm_permission_declared ? "Declared" : "Undeclared",
        is_wm_permission_granted ? "Granted" : "Denied");
  }
};

}  // namespace

class IsolatedWebAppFocusBrowserTest
    : public IsolatedWebAppBrowserTestHarness,
      public ::testing::WithParamInterface<TestParams> {
 protected:
  bool IsWindowManagementPermissionDeclared() const {
    return GetParam().is_wm_permission_declared;
  }
  bool IsWindowManagementPermissionGranted() const {
    return GetParam().is_wm_permission_granted;
  }

  bool ShouldFocusWithoutUserActivationWork() const {
    // Focusing without activation should only work if the permission is
    // both declared in the manifest AND granted by the user.
    return IsWindowManagementPermissionDeclared() &&
           IsWindowManagementPermissionGranted();
  }

  IsolatedWebAppUrlInfo InstallIwa(
      bool is_window_management_permission_declared) {
    auto manifest_builder = web_app::ManifestBuilder();
    if (is_window_management_permission_declared) {
      manifest_builder.AddPermissionsPolicy(
          network::mojom::PermissionsPolicyFeature::kWindowManagement,
          /*self=*/true, {});
    }
    return IsolatedWebAppBuilder(manifest_builder)
        .AddHtml("/index.html", "<!DOCTYPE html><body>IWA</body>")
        .AddHtml("/popup.html", "<!DOCTYPE html><body>popup window</body>")
        .BuildBundle()
        ->InstallChecked(profile());
  }

  void SetWindowManagementContentSetting(const GURL& origin) {
    HostContentSettingsMap* map =
        HostContentSettingsMapFactory::GetForProfile(profile());
    ASSERT_TRUE(map);

    ContentSetting content_setting = IsWindowManagementPermissionGranted()
                                         ? CONTENT_SETTING_ALLOW
                                         : CONTENT_SETTING_BLOCK;
    map->SetContentSettingDefaultScope(
        /*primary_url=*/origin, /*secondary_url=*/origin,
        ContentSettingsType::WINDOW_MANAGEMENT, content_setting);
  }

  void ConsumeUserActivation(content::RenderFrameHost* frame) {
    content::UpdateUserActivationStateInterceptor user_activation_interceptor(
        frame);
    user_activation_interceptor.UpdateUserActivationState(
        blink::mojom::UserActivationUpdateType::kConsumeTransientActivation,
        blink::mojom::UserActivationNotificationType::kTest);
  }

  testing::AssertionResult WindowHasFocus(BrowserWindowInterface* browser) {
    if (!WaitForMainFrameToFocus(browser)) {
      return testing::AssertionFailure()
             << "Timed out waiting for browser main frame to focus.";
    }
    if (!IsWindowActive(browser)) {
      return testing::AssertionFailure()
             << "Browser DOM is focused, but OS window is not active.";
    }
    if (!IsMainFrameFocused(browser)) {
      return testing::AssertionFailure()
             << "OS window is active, but Browser DOM is not focused.";
    }
    return testing::AssertionSuccess();
  }

  testing::AssertionResult WindowHasNoFocus(BrowserWindowInterface* browser) {
    if (IsWindowActive(browser)) {
      return testing::AssertionFailure()
             << "Expected no focus, but OS window is active.";
    }
    if (IsMainFrameFocused(browser)) {
      return testing::AssertionFailure()
             << "Expected no focus, but Browser DOM is focused.";
    }
    return testing::AssertionSuccess();
  }

  BrowserWindowInterface* OpenChildAppWindow(
      content::RenderFrameHost* iwa_frame) {
    ui_test_utils::BrowserCreatedObserver browser_observer;

    EXPECT_TRUE(content::ExecJs(
        iwa_frame,
        "window.newWinHandle = window.open('/popup.html','_blank');"));

    BrowserWindowInterface* new_browser = browser_observer.Wait();
    EXPECT_TRUE(new_browser);

    return new_browser;
  }

  BrowserWindowInterface* OpenPopup(content::RenderFrameHost* iwa_frame) {
    ui_test_utils::BrowserCreatedObserver browser_observer;

    EXPECT_TRUE(content::ExecJs(
        iwa_frame,
        "window.newWinHandle = window.open('/popup.html','_blank', 'popup');"));

    BrowserWindowInterface* new_browser = browser_observer.Wait();
    EXPECT_TRUE(new_browser);

    return new_browser;
  }
};

// Tests that window.focus() can shift focus to a new window in an IWA
// without user activation if and only if the window-management permission is
// both declared in the manifest and granted by the user.
IN_PROC_BROWSER_TEST_P(IsolatedWebAppFocusBrowserTest,
                       WindowFocusNoUserActivation) {
#if BUILDFLAG(IS_LINUX)
  // Skip this test if running on Wayland.
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "This test is not supported on Wayland due to the lack of "
                    "Wayland support for window activation";
  }
#endif
  IsolatedWebAppUrlInfo url_info =
      InstallIwa(IsWindowManagementPermissionDeclared());
  BrowserWindowInterface* iwa_browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  ASSERT_TRUE(iwa_browser);
  SetWindowManagementContentSetting(url_info.origin().GetURL());

  content::RenderFrameHost* iwa_frame = GetMainFrame(*iwa_browser);
  ASSERT_TRUE(iwa_frame);

  BrowserWindowInterface* new_browser = OpenChildAppWindow(iwa_frame);

  EXPECT_TRUE(WindowHasFocus(new_browser));
  EXPECT_TRUE(WindowHasNoFocus(iwa_browser));

  // Explicitly activate the original IWA window to shift focus back to it.
  iwa_browser->GetWindow()->Activate();
  EXPECT_TRUE(WindowHasFocus(iwa_browser));
  EXPECT_TRUE(WindowHasNoFocus(new_browser));

  ConsumeUserActivation(iwa_frame);

  // Programmatically focus the new window.
  ASSERT_TRUE(content::ExecJs(iwa_frame, "window.newWinHandle.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  if (ShouldFocusWithoutUserActivationWork()) {
    EXPECT_TRUE(WindowHasFocus(new_browser));
    EXPECT_TRUE(WindowHasNoFocus(iwa_browser));
  } else {
    EXPECT_TRUE(WindowHasFocus(iwa_browser));
    EXPECT_TRUE(WindowHasNoFocus(new_browser));
  }
}

// Tests that an IWA window can self-focus without user activation, if and only
// if the window-management permission is declared and granted.
IN_PROC_BROWSER_TEST_P(IsolatedWebAppFocusBrowserTest,
                       WindowCanFocusItselfWithNoUserActivation) {
#if BUILDFLAG(IS_LINUX)
  // Skip this test if running on Wayland.
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "This test is not supported on Wayland due to the lack of "
                    "Wayland support for window activation";
  }
#endif
  IsolatedWebAppUrlInfo url_info =
      InstallIwa(IsWindowManagementPermissionDeclared());
  BrowserWindowInterface* iwa_browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  ASSERT_TRUE(iwa_browser);
  SetWindowManagementContentSetting(url_info.origin().GetURL());

  content::RenderFrameHost* iwa_frame = GetMainFrame(*iwa_browser);
  ASSERT_TRUE(iwa_frame);

  BrowserWindowInterface* new_browser = OpenChildAppWindow(iwa_frame);

  EXPECT_TRUE(WindowHasFocus(new_browser));
  EXPECT_TRUE(WindowHasNoFocus(iwa_browser));

  ConsumeUserActivation(iwa_frame);

  // The background IWA window tries to focus itself.
  ASSERT_TRUE(content::ExecJs(iwa_frame, "window.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  if (ShouldFocusWithoutUserActivationWork()) {
    EXPECT_TRUE(WindowHasFocus(iwa_browser));
    EXPECT_TRUE(WindowHasNoFocus(new_browser));
  } else {
    EXPECT_TRUE(WindowHasFocus(new_browser));
    EXPECT_TRUE(WindowHasNoFocus(iwa_browser));
  }
}

// Tests that an IWA child window can self-focus without user activation, if and
// only if the window-management permission is declared and granted.
IN_PROC_BROWSER_TEST_P(IsolatedWebAppFocusBrowserTest,
                       IwaChildWindowCanFocusItselfWithNoUserActivation) {
#if BUILDFLAG(IS_LINUX)
  // Skip this test if running on Wayland.
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "This test is not supported on Wayland due to the lack of "
                    "Wayland support for window activation";
  }
#endif
  IsolatedWebAppUrlInfo url_info =
      InstallIwa(IsWindowManagementPermissionDeclared());
  BrowserWindowInterface* iwa_browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  ASSERT_TRUE(iwa_browser);
  SetWindowManagementContentSetting(url_info.origin().GetURL());

  content::RenderFrameHost* iwa_frame = GetMainFrame(*iwa_browser);
  ASSERT_TRUE(iwa_frame);

  BrowserWindowInterface* new_browser = OpenChildAppWindow(iwa_frame);

  EXPECT_TRUE(WindowHasFocus(new_browser));
  EXPECT_TRUE(WindowHasNoFocus(iwa_browser));

  // Explicitly activate the original IWA window to shift focus back to it.
  // Now the child window is in the background.
  iwa_browser->GetWindow()->Activate();
  EXPECT_TRUE(WindowHasFocus(iwa_browser));
  EXPECT_TRUE(WindowHasNoFocus(new_browser));

  content::RenderFrameHost* new_frame = GetMainFrame(*new_browser);

  ConsumeUserActivation(new_frame);

  // The background child window tries to focus itself.
  ASSERT_TRUE(content::ExecJs(new_frame, "window.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  if (ShouldFocusWithoutUserActivationWork()) {
    EXPECT_TRUE(WindowHasFocus(new_browser));
    EXPECT_TRUE(WindowHasNoFocus(iwa_browser));
  } else {
    EXPECT_TRUE(WindowHasFocus(iwa_browser));
    EXPECT_TRUE(WindowHasNoFocus(new_browser));
  }
}

// Tests that an IWA popup child window can self-focus without user activation,
// if and only if the window-management permission is declared and granted.
IN_PROC_BROWSER_TEST_P(IsolatedWebAppFocusBrowserTest,
                       IwaPopupWindowCanFocusItselfWithNoUserActivation) {
#if BUILDFLAG(IS_LINUX)
  // Skip this test if running on Wayland.
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "This test is not supported on Wayland due to the lack of "
                    "Wayland support for window activation";
  }
#endif
  IsolatedWebAppUrlInfo url_info =
      InstallIwa(IsWindowManagementPermissionDeclared());
  BrowserWindowInterface* iwa_browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  ASSERT_TRUE(iwa_browser);
  SetWindowManagementContentSetting(url_info.origin().GetURL());

  content::RenderFrameHost* iwa_frame = GetMainFrame(*iwa_browser);
  ASSERT_TRUE(iwa_frame);

  BrowserWindowInterface* new_browser = OpenPopup(iwa_frame);

  EXPECT_TRUE(WindowHasFocus(new_browser));
  EXPECT_TRUE(WindowHasNoFocus(iwa_browser));

  // Explicitly activate the original IWA window to shift focus back to it.
  // Now the popup window is in the background.
  iwa_browser->GetWindow()->Activate();
  EXPECT_TRUE(WindowHasFocus(iwa_browser));
  EXPECT_TRUE(WindowHasNoFocus(new_browser));

  content::RenderFrameHost* new_frame = GetMainFrame(*new_browser);

  ConsumeUserActivation(new_frame);

  // The background popup window tries to focus itself.
  ASSERT_TRUE(content::ExecJs(new_frame, "window.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  if (ShouldFocusWithoutUserActivationWork()) {
    EXPECT_TRUE(WindowHasFocus(new_browser));
    EXPECT_TRUE(WindowHasNoFocus(iwa_browser));
  } else {
    EXPECT_TRUE(WindowHasFocus(iwa_browser));
    EXPECT_TRUE(WindowHasNoFocus(new_browser));
  }
}

// Tests that an IWA child window cannot focus another sibling child
// window from the same IWA without user activation, even if the
// window-management permission is declared and granted.
IN_PROC_BROWSER_TEST_P(IsolatedWebAppFocusBrowserTest,
                       WindowCannotFocusSiblingWithoutUserActivation) {
#if BUILDFLAG(IS_LINUX)
  // Skip this test if running on Wayland.
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "This test is not supported on Wayland due to the lack of "
                    "Wayland support for window activation";
  }
#endif
  IsolatedWebAppUrlInfo url_info =
      InstallIwa(IsWindowManagementPermissionDeclared());
  BrowserWindowInterface* iwa_browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  ASSERT_TRUE(iwa_browser);
  SetWindowManagementContentSetting(url_info.origin().GetURL());

  content::RenderFrameHost* iwa_frame = GetMainFrame(*iwa_browser);
  ASSERT_TRUE(iwa_frame);

  ui_test_utils::BrowserCreatedObserver observer_1;
  ASSERT_TRUE(content::ExecJs(iwa_frame,
                              "window.child1 = window.open('/popup.html');"));
  BrowserWindowInterface* browser_1 = observer_1.Wait();
  ASSERT_TRUE(browser_1);

  ui_test_utils::BrowserCreatedObserver observer_2;
  ASSERT_TRUE(content::ExecJs(iwa_frame,
                              "window.child2 = window.open('/popup.html');"));
  BrowserWindowInterface* browser_2 = observer_2.Wait();
  ASSERT_TRUE(browser_2);

  browser_1->GetWindow()->Activate();
  EXPECT_TRUE(WindowHasFocus(browser_1));
  EXPECT_TRUE(WindowHasNoFocus(browser_2));
  EXPECT_TRUE(WindowHasNoFocus(iwa_browser));

  content::RenderFrameHost* frame_1 = GetMainFrame(*browser_1);
  ASSERT_TRUE(frame_1);

  ConsumeUserActivation(frame_1);

  // Child 1 tries to focus its sibling Child 2 via their parent's handle.
  ASSERT_TRUE(content::ExecJs(frame_1, "window.opener.child2.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // Focus should remain on Child 1.
  EXPECT_TRUE(WindowHasFocus(browser_1));
  EXPECT_TRUE(WindowHasNoFocus(browser_2));
}

// Tests that an IWA child window cannot focus its parent (opener) window
// without user activation even if the window-management permission is
// declared and granted.
IN_PROC_BROWSER_TEST_P(IsolatedWebAppFocusBrowserTest,
                       WindowCannotFocusParentWithoutUserActivation) {
#if BUILDFLAG(IS_LINUX)
  // Skip this test if running on Wayland.
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "This test is not supported on Wayland due to the lack of "
                    "Wayland support for window activation";
  }
#endif
  IsolatedWebAppUrlInfo url_info =
      InstallIwa(IsWindowManagementPermissionDeclared());
  BrowserWindowInterface* iwa_browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  ASSERT_TRUE(iwa_browser);
  SetWindowManagementContentSetting(url_info.origin().GetURL());

  content::RenderFrameHost* iwa_frame = GetMainFrame(*iwa_browser);
  ASSERT_TRUE(iwa_frame);

  BrowserWindowInterface* new_browser = OpenChildAppWindow(iwa_frame);

  EXPECT_TRUE(WindowHasFocus(new_browser));
  EXPECT_TRUE(WindowHasNoFocus(iwa_browser));

  content::RenderFrameHost* new_frame = GetMainFrame(*new_browser);
  ASSERT_TRUE(new_frame);

  ConsumeUserActivation(new_frame);

  // The child window tries to focus its opener (parent).
  ASSERT_TRUE(content::ExecJs(new_frame, "window.opener.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  EXPECT_TRUE(WindowHasFocus(new_browser));
  EXPECT_TRUE(WindowHasNoFocus(iwa_browser));
}

// Tests that a popup window spawned by an IWA that navigates to an out-of-scope
// origin cannot self-focus without user activation, even if an external
// origin has been granted the window-management permission.
IN_PROC_BROWSER_TEST_P(
    IsolatedWebAppFocusBrowserTest,
    OutOfScopePopupWithPermissionCannotFocusWithoutActivation) {
#if BUILDFLAG(IS_LINUX)
  // Skip this test if running on Wayland.
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "This test is not supported on Wayland due to the lack of "
                    "Wayland support for window activation";
  }
#endif
  IsolatedWebAppUrlInfo url_info =
      InstallIwa(IsWindowManagementPermissionDeclared());
  BrowserWindowInterface* iwa_browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  ASSERT_TRUE(iwa_browser);
  SetWindowManagementContentSetting(url_info.origin().GetURL());

  content::RenderFrameHost* iwa_frame = GetMainFrame(*iwa_browser);
  ASSERT_TRUE(iwa_frame);

  GURL external_url = embedded_https_test_server().GetURL("/empty.html");

  ui_test_utils::BrowserCreatedObserver browser_observer;
  ASSERT_TRUE(content::ExecJs(
      iwa_frame, content::JsReplace("window.newWinHandle = window.open($1, "
                                    "'_blank', 'popup,width=400,height=400');",
                                    external_url)));
  BrowserWindowInterface* popup_browser = browser_observer.Wait();
  ASSERT_TRUE(popup_browser);

  content::WebContents* popup_contents =
      popup_browser->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(popup_contents);

  EXPECT_TRUE(content::WaitForLoadStop(popup_contents));
  content::RenderFrameHost* popup_frame = GetMainFrame(*popup_browser);

  // Explicitly grant the Window Management permission to the external origin.
  HostContentSettingsMap* map =
      HostContentSettingsMapFactory::GetForProfile(profile());
  map->SetContentSettingDefaultScope(external_url, external_url,
                                     ContentSettingsType::WINDOW_MANAGEMENT,
                                     CONTENT_SETTING_ALLOW);

  // Explicitly activate the original IWA window to shift focus back to it.
  iwa_browser->GetWindow()->Activate();
  EXPECT_TRUE(WindowHasFocus(iwa_browser));
  EXPECT_TRUE(WindowHasNoFocus(popup_browser));

  ConsumeUserActivation(popup_frame);

  // The background external popup tries to focus itself.
  ASSERT_TRUE(content::ExecJs(popup_frame, "window.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  EXPECT_TRUE(WindowHasFocus(iwa_browser));
  EXPECT_TRUE(WindowHasNoFocus(popup_browser));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    IsolatedWebAppFocusBrowserTest,
    ::testing::Values(TestParams{.is_wm_permission_declared = false,
                                 .is_wm_permission_granted = false},
                      TestParams{.is_wm_permission_declared = true,
                                 .is_wm_permission_granted = false},
                      TestParams{.is_wm_permission_declared = false,
                                 .is_wm_permission_granted = true},
                      TestParams{.is_wm_permission_declared = true,
                                 .is_wm_permission_granted = true}),
    [](const testing::TestParamInfo<TestParams>& info) {
      return info.param.ToString();
    });

}  // namespace web_app
