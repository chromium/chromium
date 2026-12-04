// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/policy/core/common/policy_types.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_PLATFORM_APPS)
#include "base/auto_reset.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/browser_app_launcher.h"
#include "chrome/browser/extensions/chrome_app_deprecation.h"
#include "chrome/browser/policy/extension_policy_test_base.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "extensions/browser/app_window/app_window.h"
#include "extensions/browser/app_window/app_window_registry.h"
#include "extensions/browser/app_window/native_app_window.h"
#include "extensions/common/extension.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#endif  // !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_PLATFORM_APPS)

namespace policy {

#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_PLATFORM_APPS)
namespace {

const base::FilePath::CharType kUnpackedFullscreenAppName[] =
    FILE_PATH_LITERAL("fullscreen_app");

// Observer used to wait for the creation of a new app window.
class TestAddAppWindowObserver
    : public extensions::AppWindowRegistry::Observer {
 public:
  explicit TestAddAppWindowObserver(extensions::AppWindowRegistry* registry);
  ~TestAddAppWindowObserver() override;

  // extensions::AppWindowRegistry::Observer:
  void OnAppWindowAdded(extensions::AppWindow* app_window) override;

  extensions::AppWindow* WaitForAppWindow();

 private:
  raw_ptr<extensions::AppWindowRegistry> registry_;  // Not owned.
  raw_ptr<extensions::AppWindow> window_;            // Not owned.
  base::RunLoop run_loop_;
};

TestAddAppWindowObserver::TestAddAppWindowObserver(
    extensions::AppWindowRegistry* registry)
    : registry_(registry), window_(nullptr) {
  registry_->AddObserver(this);
}

TestAddAppWindowObserver::~TestAddAppWindowObserver() {
  registry_->RemoveObserver(this);
}

void TestAddAppWindowObserver::OnAppWindowAdded(
    extensions::AppWindow* app_window) {
  window_ = app_window;
  run_loop_.Quit();
}

extensions::AppWindow* TestAddAppWindowObserver::WaitForAppWindow() {
  run_loop_.Run();
  return window_;
}

}  // namespace
#endif  // !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_PLATFORM_APPS)

using FullscreenAllowedWebContentTest = PolicyTest;

IN_PROC_BROWSER_TEST_F(FullscreenAllowedWebContentTest,
                       FullscreenAllowedWebContent) {
  static constexpr char kRequestFullscreenScript[] = R"(
    document.documentElement.requestFullscreen().then(
        () => 'resolved', e => `rejected: ${e.name}`)
  )";

  static constexpr char kExitFullscreenScript[] = R"(
    document.exitFullscreen().then(
        () => 'resolved', e => `rejected: ${e.name}`)
  )";

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(embedded_test_server()->GetURL("/empty.html"));
  ASSERT_TRUE(NavigateToUrl(url, this));

  content::WebContents* tab = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(tab);
  ASSERT_TRUE(tab->GetRenderWidgetHostView());
  tab->GetRenderWidgetHostView()->SetHasFocusForTesting(true);

  content::WebContentsDelegate* delegate = tab->GetDelegate();
  ASSERT_TRUE(delegate);

  Profile* profile = chrome_test_utils::GetProfile(this);
  ASSERT_TRUE(profile);
  PrefService* prefs = profile->GetPrefs();
  ASSERT_TRUE(prefs);

  // When `FullscreenAllowed` is unset, web content can enter and exit
  // fullscreen mode.
  EXPECT_FALSE(prefs->IsManagedPreference(prefs::kFullscreenAllowed));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kFullscreenAllowed));
  EXPECT_TRUE(
      delegate->CanEnterFullscreenModeForTab(tab->GetPrimaryMainFrame()));
  EXPECT_EQ("resolved", content::EvalJs(tab, kRequestFullscreenScript));
  EXPECT_EQ(
      true,
      content::EvalJs(
          tab, "document.fullscreenElement === document.documentElement"));
  EXPECT_TRUE(tab->IsFullscreen());
  EXPECT_EQ("resolved", content::EvalJs(tab, kExitFullscreenScript));
  EXPECT_EQ(true, content::EvalJs(tab, "document.fullscreenElement === null"));
  EXPECT_FALSE(tab->IsFullscreen());

  // Setting `FullscreenAllowed` to `false` blocks `requestFullscreen()` with a
  // `TypeError`.
  PolicyMap policies;
  SetPolicy(&policies, key::kFullscreenAllowed, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_TRUE(prefs->IsManagedPreference(prefs::kFullscreenAllowed));
  EXPECT_FALSE(prefs->GetBoolean(prefs::kFullscreenAllowed));
  EXPECT_FALSE(
      delegate->CanEnterFullscreenModeForTab(tab->GetPrimaryMainFrame()));
  EXPECT_EQ("rejected: TypeError",
            content::EvalJs(tab, kRequestFullscreenScript));
  EXPECT_EQ(true, content::EvalJs(tab, "document.fullscreenElement === null"));
  EXPECT_FALSE(tab->IsFullscreen());

  // Dynamically updating `FullscreenAllowed` to `true` allows entering
  // fullscreen again.
  SetPolicy(&policies, key::kFullscreenAllowed, base::Value(true));
  UpdateProviderPolicy(policies);
  EXPECT_TRUE(prefs->GetBoolean(prefs::kFullscreenAllowed));
  EXPECT_TRUE(
      delegate->CanEnterFullscreenModeForTab(tab->GetPrimaryMainFrame()));
  EXPECT_EQ("resolved", content::EvalJs(tab, kRequestFullscreenScript));
  EXPECT_TRUE(tab->IsFullscreen());

  // Flipping `FullscreenAllowed` back to `false` while fullscreen updates
  // `CanEnterFullscreenModeForTab()` while still allowing `exitFullscreen()` to
  // exit cleanly, and rejects subsequent `requestFullscreen()` calls.
  SetPolicy(&policies, key::kFullscreenAllowed, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(prefs->GetBoolean(prefs::kFullscreenAllowed));
  EXPECT_FALSE(
      delegate->CanEnterFullscreenModeForTab(tab->GetPrimaryMainFrame()));
  EXPECT_EQ("resolved", content::EvalJs(tab, kExitFullscreenScript));
  EXPECT_EQ(true, content::EvalJs(tab, "document.fullscreenElement === null"));
  EXPECT_FALSE(tab->IsFullscreen());
  EXPECT_EQ("rejected: TypeError",
            content::EvalJs(tab, kRequestFullscreenScript));
  EXPECT_FALSE(tab->IsFullscreen());
}

// Browser-window fullscreen toggling and Chrome Apps are desktop-only.
#if !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(ENABLE_PLATFORM_APPS)
using FullscreenPolicyTest = ExtensionPolicyTestBase;
#else
using FullscreenPolicyTest = PolicyTest;
#endif

IN_PROC_BROWSER_TEST_F(FullscreenPolicyTest, FullscreenAllowedBrowser) {
  PolicyMap policies;
  policies.Set(key::kFullscreenAllowed, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD, base::Value(false),
               nullptr);
  UpdateProviderPolicy(policies);

  BrowserWindow* browser_window = BrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(browser_window);

  EXPECT_FALSE(browser_window->IsFullscreen());
  chrome::ToggleFullscreenMode(browser());
  EXPECT_FALSE(browser_window->IsFullscreen());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_PLATFORM_APPS)
IN_PROC_BROWSER_TEST_F(FullscreenPolicyTest, FullscreenAllowedApp) {
  base::AutoReset<bool> allow_chrome_apps(
      &extensions::testing::g_enable_chrome_apps_for_testing, true);
  PolicyMap policies;
  policies.Set(key::kFullscreenAllowed, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD, base::Value(false),
               nullptr);
  UpdateProviderPolicy(policies);

  scoped_refptr<const extensions::Extension> extension =
      LoadUnpackedExtension(kUnpackedFullscreenAppName);
  ASSERT_TRUE(extension);

  // Launch an app that tries to open a fullscreen window.
  TestAddAppWindowObserver add_window_observer(
      extensions::AppWindowRegistry::Get(browser()->GetProfile()));
  apps::AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
      ->BrowserAppLauncher()
      ->LaunchAppWithParamsForTesting(apps::AppLaunchParams(
          extension->id(), apps::LaunchContainer::kLaunchContainerNone,
          ui::mojom::WindowOpenDisposition::kNewWindow,
          apps::LaunchSource::kFromTest));
  extensions::AppWindow* window = add_window_observer.WaitForAppWindow();
  ASSERT_TRUE(window);

  // Verify that the window is not in fullscreen mode.
  EXPECT_FALSE(window->GetBaseWindow()->IsFullscreen());

  // We have to wait for the navigation to commit since the JS object
  // registration is delayed (see AppWindowCreateFunction::RunAsync).
  EXPECT_TRUE(content::WaitForLoadStop(window->web_contents()));

  // Verify that the window cannot be toggled into fullscreen mode via apps
  // APIs.
  EXPECT_TRUE(content::ExecJs(window->web_contents(),
                              "chrome.app.window.current().fullscreen();"));
  EXPECT_FALSE(window->GetBaseWindow()->IsFullscreen());

  // Verify that the window cannot be toggled into fullscreen mode from within
  // Chrome (e.g., using keyboard accelerators).
  window->Fullscreen();
  EXPECT_FALSE(window->GetBaseWindow()->IsFullscreen());
}
#endif  // !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_PLATFORM_APPS)

}  // namespace policy
