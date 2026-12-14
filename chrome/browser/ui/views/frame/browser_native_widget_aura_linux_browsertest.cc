// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "chrome/browser/extensions/api/tabs/windows_api.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration_linux.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_native_widget.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/display/screen.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/wm_sync.h"
#include "ui/gfx/x/xproto.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

// Returns the res_name and res_class of the X11 WM_CLASS property of the
// window of `browser`.
std::vector<std::string> GetWmClass(BrowserWindowInterface* browser) {
  const x11::Window window =
      static_cast<x11::Window>(browser->GetWindow()
                                   ->GetNativeWindow()
                                   ->GetHost()
                                   ->GetAcceleratedWidget());
  std::vector<char> data;
  if (!x11::Connection::Get()->GetArrayProperty(window, x11::Atom::WM_CLASS,
                                                &data)) {
    return {};
  }
  // WM_CLASS is two consecutive NUL-terminated strings.
  return base::SplitString(std::string(data.begin(), data.end()),
                           std::string(1, '\0'), base::KEEP_WHITESPACE,
                           base::SPLIT_WANT_ALL);
}

class BrowserNativeWidgetAuraLinuxWmClassTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    if (ui::OzonePlatform::GetPlatformNameForTest() != "x11") {
      GTEST_SKIP() << "WM_CLASS only exists on X11";
    }
  }

 protected:
  // Installs and launches a web app, and returns its window.
  BrowserWindowInterface* LaunchWebApp(std::string* desktop_id) {
    Profile* const profile = browser()->GetProfile();
    const webapps::AppId app_id = web_app::test::InstallDummyWebApp(
        profile, "Test App", GURL("https://app.test/"));
    *desktop_id = shell_integration_linux::GetXdgAppIdForWebApp(
        web_app::GenerateApplicationNameFromAppId(app_id), profile->GetPath());
    return web_app::LaunchWebAppBrowser(profile, app_id);
  }

 private:
  web_app::OsIntegrationTestOverrideBlockingRegistration faked_os_integration_;
};

// Browser windows of the default profile keep the browser's WM_CLASS, so
// window manager rules that match it keep working.
IN_PROC_BROWSER_TEST_F(BrowserNativeWidgetAuraLinuxWmClassTest, BrowserWindow) {
  EXPECT_EQ(GetWmClass(browser()),
            (std::vector<std::string>{
                shell_integration_linux::GetProgramClassName(),
                shell_integration_linux::GetProgramClassClass(), ""}));
}

// Both parts of the WM_CLASS of installed web app windows are the ID of the
// app's desktop entry, so taskbars that group windows by res_class show them
// separately from the browser.
IN_PROC_BROWSER_TEST_F(BrowserNativeWidgetAuraLinuxWmClassTest, WebAppWindow) {
  std::string desktop_id;
  BrowserWindowInterface* const app_browser = LaunchWebApp(&desktop_id);
  ASSERT_TRUE(app_browser);
  EXPECT_EQ(GetWmClass(app_browser),
            (std::vector<std::string>{desktop_id, desktop_id, ""}));
}

class BrowserNativeWidgetAuraLinuxWmClassSwitchTest
    : public BrowserNativeWidgetAuraLinuxWmClassTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    BrowserNativeWidgetAuraLinuxWmClassTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kWmClass, "CustomClass");
  }
};

// --class sets the res_class of all windows, including web app windows.
IN_PROC_BROWSER_TEST_F(BrowserNativeWidgetAuraLinuxWmClassSwitchTest,
                       WebAppWindow) {
  std::string desktop_id;
  BrowserWindowInterface* const app_browser = LaunchWebApp(&desktop_id);
  ASSERT_TRUE(app_browser);
  EXPECT_EQ(GetWmClass(app_browser),
            (std::vector<std::string>{desktop_id, "CustomClass", ""}));
  EXPECT_EQ(
      GetWmClass(browser()),
      (std::vector<std::string>{shell_integration_linux::GetProgramClassName(),
                                "CustomClass", ""}));
}

class BrowserNativeWidgetAuraLinuxWebAppFrameTest
    : public InProcessBrowserTest {
 private:
  web_app::OsIntegrationTestOverrideBlockingRegistration faked_os_integration_;
};

// Web app windows follow the "Use system title bar and borders" preference,
// like browser windows.
IN_PROC_BROWSER_TEST_F(BrowserNativeWidgetAuraLinuxWebAppFrameTest,
                       FollowsCustomFramePref) {
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformRuntimeProperties()
           .supports_server_side_window_decorations) {
    GTEST_SKIP() << "The platform does not support system decorations";
  }
  Profile* const profile = browser()->GetProfile();
  const webapps::AppId app_id = web_app::test::InstallDummyWebApp(
      profile, "Test App", GURL("https://app.test/"));
  BrowserWindowInterface* const app_browser =
      web_app::LaunchWebAppBrowser(profile, app_id);
  ASSERT_TRUE(app_browser);
  const BrowserNativeWidget* const native_widget =
      BrowserView::GetBrowserViewForBrowser(app_browser)
          ->browser_widget()
          ->browser_native_widget();

  for (const bool use_custom_frame : {false, true}) {
    profile->GetPrefs()->SetBoolean(prefs::kUseCustomChromeFrame,
                                    use_custom_frame);
    EXPECT_EQ(native_widget->UseCustomFrame(), use_custom_frame);
  }
}

std::vector<gfx::Size> GetNetWmIconSizes(BrowserWindowInterface* browser) {
  const x11::Window window =
      static_cast<x11::Window>(browser->GetWindow()
                                   ->GetNativeWindow()
                                   ->GetHost()
                                   ->GetAcceleratedWidget());
  std::vector<uint32_t> data;
  if (!x11::Connection::Get()->GetArrayProperty(
          window, x11::Connection::Get()->GetAtom("_NET_WM_ICON"), &data)) {
    return {};
  }
  std::vector<gfx::Size> sizes;
  for (size_t i = 0; i + 1 < data.size();) {
    const uint32_t w = data[i];
    const uint32_t h = data[i + 1];
    if (w == 0 || h == 0 || i + 2 + size_t{w} * h > data.size()) {
      break;
    }
    sizes.emplace_back(w, h);
    i += 2 + size_t{w} * h;
  }
  return sizes;
}

BrowserWindowInterface* OpenExtensionPopup(
    Profile* profile,
    const extensions::Extension* extension,
    const GURL& url) {
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  auto function = base::MakeRefCounted<extensions::WindowsCreateFunction>();
  function->set_extension(extension);
  const std::string args = base::StringPrintf(
      R"([{"type": "popup", "url": "%s"}])", url.spec().c_str());
  EXPECT_TRUE(extensions::api_test_utils::RunFunctionAndReturnSingleResult(
      function.get(), args, profile));
  BrowserWindowInterface* popup = browser_created_observer.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(
      popup->GetTabStripModel()->GetActiveWebContents()));
  return popup;
}

using BrowserNativeWidgetAuraLinuxExtensionPopupTest = InProcessBrowserTest;

// Extension popups on chrome-extension://<ext_id>/... get the 128px manifest
// icon and extension WM_CLASS, while external web popups keep browser identity
// and page favicon (crbug.com/40805844, crbug.com/469000733).
IN_PROC_BROWSER_TEST_F(BrowserNativeWidgetAuraLinuxExtensionPopupTest,
                       ExtensionOriginOnlyIconAndIdentity) {
  ASSERT_TRUE(embedded_test_server()->Start());

  extensions::TestExtensionDir ext_dir;
  SkBitmap icon128;
  icon128.allocN32Pixels(128, 128);
  icon128.eraseColor(SK_ColorGREEN);
  std::optional<std::vector<uint8_t>> png_bytes =
      gfx::PNGCodec::EncodeBGRASkBitmap(icon128,
                                        /*discard_transparency=*/false);
  ASSERT_TRUE(png_bytes.has_value());
  ext_dir.WriteFile(FILE_PATH_LITERAL("icon128.png"),
                    std::string(png_bytes->begin(), png_bytes->end()));
  ext_dir.WriteFile(FILE_PATH_LITERAL("popup.html"),
                    "<html><title>Ext Popup</title></html>");
  ext_dir.WriteManifest(R"({
    "name": "Test Shell Extension",
    "version": "1.0",
    "manifest_version": 3,
    "icons": {"128": "icon128.png"}
  })");

  Profile* const profile = browser()->GetProfile();
  scoped_refptr<const extensions::Extension> extension =
      extensions::ChromeTestExtensionLoader(profile).LoadExtension(
          ext_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  BrowserWindowInterface* const ext_popup = OpenExtensionPopup(
      profile, extension.get(), extension->GetResourceURL("popup.html"));
  // The manifest icon loads asynchronously.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return BrowserView::GetBrowserViewForBrowser(ext_popup)
               ->GetWindowAppIcon()
               .Size() == gfx::Size(128, 128);
  }));

  BrowserWindowInterface* const web_popup = OpenExtensionPopup(
      profile, extension.get(), embedded_test_server()->GetURL("/title1.html"));
  EXPECT_NE(BrowserView::GetBrowserViewForBrowser(web_popup)
                ->GetWindowAppIcon()
                .Size(),
            gfx::Size(128, 128));

  if (ui::OzonePlatform::GetPlatformNameForTest() == "x11") {
    const std::string desktop_id =
        shell_integration_linux::GetXdgAppIdForWebApp(
            web_app::GenerateApplicationNameFromAppId(extension->id()),
            profile->GetPath());
    EXPECT_EQ(GetWmClass(ext_popup),
              (std::vector<std::string>{desktop_id, desktop_id, ""}));
    EXPECT_TRUE(base::test::RunUntil([&] {
      return std::ranges::contains(GetNetWmIconSizes(ext_popup),
                                   gfx::Size(128, 128));
    }));
    EXPECT_EQ(GetWmClass(web_popup),
              (std::vector<std::string>{
                  shell_integration_linux::GetProgramClassName(),
                  shell_integration_linux::GetProgramClassClass(), ""}));
  }
}

class BrowserNativeWidgetAuraLinuxWorkspaceTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    if (ui::OzonePlatform::GetPlatformNameForTest() != "x11") {
      GTEST_SKIP() << "Workspaces are only known on X11";
    }
  }

  void TearDownOnMainThread() override {
    auto* connection = x11::Connection::Get();
    connection->DeleteProperty(connection->default_root(),
                               connection->GetAtom("_NET_CURRENT_DESKTOP"));
    connection->Flush();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  // Sets the workspace of the window of `browser()` and the current workspace,
  // as a window manager would, and waits until Chrome sees both.
  void SetWorkspaces(uint32_t window_workspace, uint32_t current_workspace) {
    auto* connection = x11::Connection::Get();
    BrowserWindow* const window = BrowserWindow::FromBrowser(browser());
    const auto xwindow = static_cast<x11::Window>(
        window->GetNativeWindow()->GetHost()->GetAcceleratedWidget());
    connection->SetProperty(xwindow, connection->GetAtom("_NET_WM_DESKTOP"),
                            x11::Atom::CARDINAL, window_workspace);
    connection->SetProperty(connection->default_root(),
                            connection->GetAtom("_NET_CURRENT_DESKTOP"),
                            x11::Atom::CARDINAL, current_workspace);
    connection->Flush();
    ASSERT_TRUE(base::test::RunUntil([&] {
      return window->GetWorkspace() == base::NumberToString(window_workspace) &&
             display::Screen::Get()->GetCurrentWorkspace() ==
                 base::NumberToString(current_workspace);
    }));
  }
};

// A browser window on another workspace is not reused, e.g. when switching
// to its profile from the profile menu (https://crbug.com/41378918).
IN_PROC_BROWSER_TEST_F(BrowserNativeWidgetAuraLinuxWorkspaceTest,
                       FindTabbedBrowserOnCurrentWorkspace) {
  ProfileBrowserCollection* const browsers =
      ProfileBrowserCollection::GetForProfile(browser()->GetProfile());

  ASSERT_NO_FATAL_FAILURE(SetWorkspaces(0, 1));
  EXPECT_FALSE(BrowserWindow::FromBrowser(browser())->IsOnCurrentWorkspace());
  EXPECT_FALSE(browsers->FindTabbedBrowser(/*match_original_profiles=*/false));

  ASSERT_NO_FATAL_FAILURE(SetWorkspaces(1, 1));
  EXPECT_TRUE(BrowserWindow::FromBrowser(browser())->IsOnCurrentWorkspace());
  EXPECT_EQ(browsers->FindTabbedBrowser(/*match_original_profiles=*/false),
            browser());
}

class BrowserDesktopWindowTreeHostLinuxX11Test : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    if (ui::OzonePlatform::GetPlatformNameForTest() != "x11") {
      GTEST_SKIP() << "Requires Ozone X11";
    }
  }
};

// Minimizing a custom-framed browser window on X11 must preserve both
// _GTK_FRAME_EXTENTS and _NET_WM_OPAQUE_REGION from the pre-minimize state
// (normal vs maximized). https://crbug.com/40848605, https://crbug.com/40811985
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxX11Test,
                       MinimizePreservesFrameHints) {
  // Without compositing there are no shadow frame extents to preserve.
  if (!views::Widget::IsWindowCompositingSupported()) {
    GTEST_SKIP() << "Requires window compositing";
  }
  auto* connection = x11::Connection::Get();
  auto supported_hints = connection->SetExtraWmSupportedHintsForTesting(
      {connection->GetAtom("_GTK_FRAME_EXTENTS")});

  BrowserWindowInterface* test_browser = CreateBrowser(browser()->GetProfile());
  {
    base::RunLoop run_loop;
    x11::WmSync wm_sync(connection, run_loop.QuitClosure(),
                        /*sync_with_wm=*/true);
    run_loop.Run();
  }
  connection->Sync();
  connection->DispatchAll();
  const auto xwindow = static_cast<x11::Window>(test_browser->GetWindow()
                                                    ->GetNativeWindow()
                                                    ->GetHost()
                                                    ->GetAcceleratedWidget());
  auto get_cardinals = [&](const char* name) {
    std::vector<uint32_t> values;
    connection->GetArrayProperty(xwindow, connection->GetAtom(name), &values);
    return values;
  };
  const x11::Atom net_wm_state = connection->GetAtom("_NET_WM_STATE");
  const x11::Atom hidden = connection->GetAtom("_NET_WM_STATE_HIDDEN");
  const x11::Atom max_horz =
      connection->GetAtom("_NET_WM_STATE_MAXIMIZED_HORZ");
  const x11::Atom max_vert =
      connection->GetAtom("_NET_WM_STATE_MAXIMIZED_VERT");
  auto set_wm_state = [&](const std::vector<x11::Atom>& atoms) {
    if (atoms.empty()) {
      connection->DeleteProperty(xwindow, net_wm_state);
    } else {
      connection->SetArrayProperty(xwindow, net_wm_state, x11::Atom::ATOM,
                                   atoms);
    }
    connection->Sync();
    connection->DispatchAll();
  };

  const auto normal_extents = get_cardinals("_GTK_FRAME_EXTENTS");
  const auto normal_opaque = get_cardinals("_NET_WM_OPAQUE_REGION");
  ASSERT_FALSE(normal_extents.empty());
  ASSERT_FALSE(normal_opaque.empty());

  // Normal -> Minimized -> Normal keeps the normal extents and opaque region.
  set_wm_state({hidden});
  ASSERT_TRUE(test_browser->GetWindow()->IsMinimized());
  EXPECT_EQ(normal_extents, get_cardinals("_GTK_FRAME_EXTENTS"));
  EXPECT_EQ(normal_opaque, get_cardinals("_NET_WM_OPAQUE_REGION"));

  set_wm_state({});
  ASSERT_FALSE(test_browser->GetWindow()->IsMinimized());
  EXPECT_EQ(normal_extents, get_cardinals("_GTK_FRAME_EXTENTS"));
  EXPECT_EQ(normal_opaque, get_cardinals("_NET_WM_OPAQUE_REGION"));

  // Maximized -> Minimized clears extents and uses full-window opaque region,
  // and keeps both while minimized.
  set_wm_state({max_horz, max_vert});
  ASSERT_TRUE(test_browser->GetWindow()->IsMaximized());
  const auto maximized_opaque = get_cardinals("_NET_WM_OPAQUE_REGION");
  EXPECT_TRUE(get_cardinals("_GTK_FRAME_EXTENTS").empty());
  EXPECT_NE(normal_opaque, maximized_opaque);

  set_wm_state({max_horz, max_vert, hidden});
  ASSERT_TRUE(test_browser->GetWindow()->IsMinimized());
  EXPECT_TRUE(get_cardinals("_GTK_FRAME_EXTENTS").empty());
  EXPECT_EQ(maximized_opaque, get_cardinals("_NET_WM_OPAQUE_REGION"));

  CloseBrowserSynchronously(test_browser);
}

}  // namespace
