// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <utility>

#include "ash/constants/ash_features.h"
#include "ash/webui/boca_ui/url_constants.h"
#include "ash/wm/window_pin_util.h"
#include "base/files/file_path.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/extensions/window_controller_list.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/extensions/extension_action_view_model.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/views/extensions/extension_keybinding_registry_views.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ui/base/window_pin_type.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/permissions/active_tab_permission_granter.h"
#include "extensions/browser/test_event_router_observer.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/aura/window.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/media_keys_listener.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

using ::testing::NotNull;

namespace extensions {
namespace {

class LockedFullscreenWindowApiTestBase : public ExtensionApiTest {
 protected:
  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }
};

#if !BUILDFLAG(IS_CHROMEOS)
using LockedFullscreenWindowApiTestNonChromeOS =
    LockedFullscreenWindowApiTestBase;

// Loading an extension requiring the 'lockWindowFullscreenPrivate' permission
// on non Chrome OS platforms should always fail since the API is available only
// on Chrome OS.
IN_PROC_BROWSER_TEST_F(LockedFullscreenWindowApiTestNonChromeOS,
                       OpenLockedFullscreenWindow) {
  const extensions::Extension* extension = LoadExtension(
      test_data_dir_.AppendASCII("locked_fullscreen/with_permission"),
      {.ignore_manifest_warnings = true});
  ASSERT_TRUE(extension);
  ASSERT_EQ(1u, extension->install_warnings().size());
  EXPECT_EQ(std::string("'lockWindowFullscreenPrivate' "
                        "is not allowed for specified platform."),
            extension->install_warnings()[0].message);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
class LockedFullscreenWindowApiTestChromeOS
    : public LockedFullscreenWindowApiTestBase,
      public testing::WithParamInterface<bool> {
 public:
  LockedFullscreenWindowApiTestChromeOS(
      const LockedFullscreenWindowApiTestChromeOS&) = delete;
  LockedFullscreenWindowApiTestChromeOS& operator=(
      const LockedFullscreenWindowApiTestChromeOS&) = delete;

 protected:
  LockedFullscreenWindowApiTestChromeOS() {
    // TODO(crbug.com/438844429): Remove `kBoca` and `kBocaConsumer` feature
    // flags once Boca SWA is installed even when Class Tools policy is not set.
    scoped_feature_list_.InitWithFeatureStates(
        {{ash::features::kBoca, true},
         {ash::features::kBocaConsumer, true},
         {features::kUseUnifiedLockedStateController, GetParam()}});
  }
  ~LockedFullscreenWindowApiTestChromeOS() override = default;

  void SetUpOnMainThread() override {
    LockedFullscreenWindowApiTestBase::SetUpOnMainThread();
    ash::SystemWebAppManager::GetForTest(browser()->GetProfile())
        ->InstallSystemAppsForTesting();
  }

  // Launch Boca app and wait for it to open.
  void LaunchBocaAppAndWait() {
    content::TestNavigationObserver observer(
        (GURL(ash::boca::kChromeBocaAppUntrustedIndexURL)));
    observer.StartWatchingNewWebContents();
    ash::LaunchSystemWebAppAsync(browser()->GetProfile(),
                                 ash::SystemWebAppType::BOCA);
    observer.Wait();
  }

  chromeos::WindowPinType GetCurrentWindowPinType() {
    chromeos::WindowPinType type = ash::GetWindowPinType(GetCurrentWindow());
    return type;
  }

  void LockBrowser(BrowserWindowInterface* target_browser,
                   chromeos::LockedState state) {
    if (features::IsUseUnifiedLockedStateControllerEnabled()) {
      ASSERT_TRUE(
          chromeos::LockedStateController::From(target_browser)->Lock(state));
      return;
    }

    if (state == chromeos::LockedState::kOnTaskLocked ||
        state == chromeos::LockedState::kOnTaskLockedPaused) {
      ash::boca::OnTaskLockedController::From(target_browser)
          ->set_locked_for_on_task(true);
    }
    ash::PinWindow(target_browser->GetWindow()->GetNativeWindow(),
                   /*trusted=*/true);
    chrome::BrowserCommandController::From(target_browser)
        ->LockedFullscreenStateChanged();
  }

  void UnlockBrowser(BrowserWindowInterface* target_browser,
                     chromeos::LockedState state) {
    if (features::IsUseUnifiedLockedStateControllerEnabled()) {
      ASSERT_TRUE(
          chromeos::LockedStateController::From(target_browser)->Unlock(state));
      return;
    }

    if (state == chromeos::LockedState::kOnTaskLocked ||
        state == chromeos::LockedState::kOnTaskLockedPaused) {
      ash::boca::OnTaskLockedController::From(target_browser)
          ->set_locked_for_on_task(false);
    }
    ash::UnpinWindow(target_browser->GetWindow()->GetNativeWindow());
    chrome::BrowserCommandController::From(target_browser)
        ->LockedFullscreenStateChanged();
  }

  void VerifyRemoveWithoutPermission(chromeos::LockedState state) {
    BrowserWindowInterface* current_browser = browser();
    ASSERT_THAT(current_browser, NotNull());

    LockBrowser(current_browser, state);

    ASSERT_TRUE(
        RunExtensionTest("locked_fullscreen/without_permission",
                         {.custom_arg = "removeLockedFullscreenFromWindow"}))
        << message_;

    // The current window is still trusted-pinned.
    EXPECT_EQ(chromeos::WindowPinType::kTrustedPinned,
              GetCurrentWindowPinType());
  }

  BrowserWindowInterface* FindBocaSystemWebAppBrowser() {
    ash::BrowserDelegate* delegate = ash::FindSystemWebAppBrowser(
        browser()->GetProfile(), ash::SystemWebAppType::BOCA,
        ash::BrowserType::kApp);
    return delegate ? &delegate->GetBrowser() : nullptr;
  }

 private:
  aura::Window* GetCurrentWindow() {
    extensions::WindowController* controller = nullptr;
    for (extensions::WindowController* window :
         *extensions::WindowControllerList::GetInstance()) {
      if (window->window()->IsActive()) {
        controller = window;
        break;
      }
    }

    EXPECT_TRUE(controller);
    return controller->window()->GetNativeWindow();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       OpenLockedFullscreenWindow) {
  ASSERT_TRUE(RunExtensionTest("locked_fullscreen/with_permission",
                               {.custom_arg = "openLockedFullscreenWindow"}))
      << message_;

  // Make sure the newly created window is locked fullscreen mode.
  EXPECT_EQ(chromeos::WindowPinType::kTrustedPinned, GetCurrentWindowPinType());
}

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       UpdateWindowToLockedFullscreen) {
  ASSERT_TRUE(
      RunExtensionTest("locked_fullscreen/with_permission",
                       {.custom_arg = "updateWindowToLockedFullscreen"}))
      << message_;

  // Make sure the current window is put into the "locked fullscreen" state.
  EXPECT_EQ(chromeos::WindowPinType::kTrustedPinned, GetCurrentWindowPinType());
}

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       RemoveLockedFullscreenFromWindow) {
  BrowserWindowInterface* current_browser = browser();
  ASSERT_THAT(current_browser, NotNull());

  LockBrowser(current_browser, chromeos::LockedState::kExtensionLocked);

  ASSERT_TRUE(
      RunExtensionTest("locked_fullscreen/with_permission",
                       {.custom_arg = "removeLockedFullscreenFromWindow"}))
      << message_;

  // Make sure the current window is removed from locked-fullscreen state.
  EXPECT_EQ(chromeos::WindowPinType::kNone, GetCurrentWindowPinType());
}

// Make sure that commands disabling code works in locked fullscreen mode.
IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       VerifyCommandsInLockedFullscreen) {
  BrowserWindowInterface* current_browser = browser();
  ASSERT_THAT(current_browser, NotNull());

  // IDC_EXIT is always enabled in regular mode so it's a perfect candidate for
  // testing.
  EXPECT_TRUE(chrome::BrowserCommandController::From(current_browser)
                  ->IsCommandEnabled(IDC_EXIT));
  ASSERT_TRUE(
      RunExtensionTest("locked_fullscreen/with_permission",
                       {.custom_arg = "updateWindowToLockedFullscreen"}))
      << message_;

  // Verify some disabled commands.
  EXPECT_FALSE(chrome::BrowserCommandController::From(current_browser)
                   ->IsCommandEnabled(IDC_EXIT));
  EXPECT_FALSE(chrome::BrowserCommandController::From(current_browser)
                   ->IsCommandEnabled(IDC_ZOOM_PLUS));

  // Verify some allowlisted commands.
  EXPECT_TRUE(chrome::BrowserCommandController::From(current_browser)
                  ->IsCommandEnabled(IDC_COPY));
  EXPECT_TRUE(chrome::BrowserCommandController::From(current_browser)
                  ->IsCommandEnabled(IDC_PASTE));

  EXPECT_FALSE(chrome::BrowserCommandController::From(current_browser)
                   ->IsCommandEnabled(IDC_FIND));
}

// Extension keyboard shortcuts (window-scoped, media-key, and action) should
// not dispatch commands while a browser window is in locked fullscreen mode.
IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       VerifyExtensionCommandsInLockedFullscreen) {
  ASSERT_TRUE(embedded_test_server()->Start());

  static constexpr char kManifest[] = R"({
    "name": "Named and action commands",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["activeTab"],
    "action": {},
    "background": {"service_worker": "background.js"},
    "commands": {
      "toggle-feature": {
        "suggested_key": {"default": "Ctrl+Shift+Y"},
        "description": "Toggle feature"
      },
      "media-command": {
        "suggested_key": {"default": "MediaNextTrack"},
        "description": "Media command"
      },
      "_execute_action": {
        "suggested_key": {"default": "Ctrl+Shift+U"}
      }
    }
  })";
  static constexpr char kBackgroundScript[] = R"(
    chrome.commands.onCommand.addListener((command) => {
      chrome.test.sendMessage('command:' + command);
    });
    chrome.action.onClicked.addListener(() => {
      chrome.test.sendMessage('action:clicked');
    });
    chrome.test.sendMessage('ready');
  )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundScript);

  ExtensionTestMessageListener ready_listener("ready");
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      web_contents,
      embedded_test_server()->GetURL("/extensions/test_file.txt")));

  BrowserWindowInterface* current_browser = browser();
  ASSERT_THAT(current_browser, NotNull());
  ExtensionKeybindingRegistryViews* registry =
      ExtensionKeybindingRegistryViews::From(current_browser);
  ASSERT_THAT(registry, NotNull());
  auto* action_view_model = static_cast<ExtensionActionViewModel*>(
      ExtensionsContainer::From(*current_browser)
          ->GetActionForId(extension->id()));
  ASSERT_THAT(action_view_model, NotNull());
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      current_browser->GetWindow()->GetNativeWindow());
  ASSERT_THAT(widget, NotNull());
  views::FocusManager* focus_manager = widget->GetFocusManager();
  ASSERT_THAT(focus_manager, NotNull());

  const ui::Accelerator window_accel(ui::VKEY_Y,
                                     ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  const ui::Accelerator media_accel(ui::VKEY_MEDIA_NEXT_TRACK, ui::EF_NONE);
  const ui::Accelerator action_accel(ui::VKEY_U,
                                     ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  ASSERT_TRUE(registry->IsAcceleratorRegistered(window_accel));
  ASSERT_TRUE(registry->IsAcceleratorRegistered(media_accel));

  ActiveTabPermissionGranter* granter =
      ActiveTabPermissionGranter::FromWebContents(web_contents);
  ASSERT_THAT(granter, NotNull());
  EXPECT_FALSE(granter->IsGranted(extension));

  LockBrowser(current_browser, chromeos::LockedState::kExtensionLocked);

  // While locked fullscreen is active, window-scoped, media-key, and action
  // extension shortcuts must not dispatch or grant `activeTab`.
  TestEventRouterObserver event_observer(EventRouter::Get(profile()));

  EXPECT_FALSE(registry->CanHandleAccelerators());
  EXPECT_FALSE(registry->AcceleratorPressed(window_accel));
  static_cast<ui::MediaKeysListener::Delegate*>(registry)
      ->OnMediaKeysAccelerator(media_accel);
  EXPECT_FALSE(action_view_model->CanHandleAccelerators());
  EXPECT_FALSE(focus_manager->ProcessAccelerator(action_accel));

  EXPECT_FALSE(event_observer.events().contains("commands.onCommand"));
  EXPECT_FALSE(event_observer.events().contains("action.onClicked"));
  EXPECT_FALSE(granter->IsGranted(extension));

  UnlockBrowser(current_browser, chromeos::LockedState::kExtensionLocked);

  // Once the window leaves locked fullscreen, extension shortcuts work again.
  ExtensionTestMessageListener window_listener("command:toggle-feature");
  ExtensionTestMessageListener media_listener("command:media-command");
  ExtensionTestMessageListener action_listener("action:clicked");

  EXPECT_TRUE(registry->CanHandleAccelerators());
  EXPECT_TRUE(registry->AcceleratorPressed(window_accel));
  EXPECT_TRUE(window_listener.WaitUntilSatisfied());
  EXPECT_TRUE(granter->IsGranted(extension));

  static_cast<ui::MediaKeysListener::Delegate*>(registry)
      ->OnMediaKeysAccelerator(media_accel);
  EXPECT_TRUE(media_listener.WaitUntilSatisfied());

  EXPECT_TRUE(action_view_model->CanHandleAccelerators());
  EXPECT_TRUE(focus_manager->ProcessAccelerator(action_accel));
  EXPECT_TRUE(action_listener.WaitUntilSatisfied());
}

// Media-key commands routed to a non-locked window's registry must still be
// suppressed when another browser window is in locked fullscreen mode.
IN_PROC_BROWSER_TEST_P(
    LockedFullscreenWindowApiTestChromeOS,
    VerifyMediaKeySuppressedWhenAnotherWindowIsLockedFullscreen) {
  static constexpr char kManifest[] = R"({
    "name": "Media command",
    "version": "1.0",
    "manifest_version": 3,
    "background": {"service_worker": "background.js"},
    "commands": {
      "media-command": {
        "suggested_key": {"default": "MediaNextTrack"},
        "description": "Media command"
      }
    }
  })";
  static constexpr char kBackgroundScript[] = R"(
    chrome.commands.onCommand.addListener((command) => {
      chrome.test.sendMessage('command:' + command);
    });
    chrome.test.sendMessage('ready');
  )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundScript);

  ExtensionTestMessageListener ready_listener("ready");
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  BrowserWindowInterface* normal_browser = browser();
  ASSERT_THAT(normal_browser, NotNull());
  // Use an incognito window to avoid the pre-existing `MediaClientImpl`
  // single-delegate-per-`BrowserContext` DCHECK while still verifying
  // cross-window (including OTR) suppression.
  BrowserWindowInterface* locked_browser = CreateIncognitoBrowser(profile());
  ASSERT_THAT(locked_browser, NotNull());

  ExtensionKeybindingRegistryViews* normal_registry =
      ExtensionKeybindingRegistryViews::From(normal_browser);
  ASSERT_THAT(normal_registry, NotNull());
  const ui::Accelerator media_accel(ui::VKEY_MEDIA_NEXT_TRACK, ui::EF_NONE);
  ASSERT_TRUE(normal_registry->IsAcceleratorRegistered(media_accel));

  LockBrowser(locked_browser, chromeos::LockedState::kExtensionLocked);

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));
  EXPECT_FALSE(normal_registry->CanHandleAccelerators());
  static_cast<ui::MediaKeysListener::Delegate*>(normal_registry)
      ->OnMediaKeysAccelerator(media_accel);
  EXPECT_FALSE(event_observer.events().contains("commands.onCommand"));

  UnlockBrowser(locked_browser, chromeos::LockedState::kExtensionLocked);

  ExtensionTestMessageListener media_listener("command:media-command");
  EXPECT_TRUE(normal_registry->CanHandleAccelerators());
  static_cast<ui::MediaKeysListener::Delegate*>(normal_registry)
      ->OnMediaKeysAccelerator(media_accel);
  EXPECT_TRUE(media_listener.WaitUntilSatisfied());
}

// Media-key commands routed to a browser registry must be suppressed when a
// non-browser window is trusted-pinned, while untrusted pinning does not block
// extension shortcuts.
IN_PROC_BROWSER_TEST_P(
    LockedFullscreenWindowApiTestChromeOS,
    VerifyMediaKeySuppressedWhenNonBrowserWindowIsLockedFullscreen) {
  static constexpr char kManifest[] = R"({
    "name": "Media command",
    "version": "1.0",
    "manifest_version": 3,
    "background": {"service_worker": "background.js"},
    "commands": {
      "media-command": {
        "suggested_key": {"default": "MediaNextTrack"},
        "description": "Media command"
      }
    }
  })";
  static constexpr char kBackgroundScript[] = R"(
    chrome.commands.onCommand.addListener((command) => {
      chrome.test.sendMessage('command:' + command);
    });
    chrome.test.sendMessage('ready');
  )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundScript);

  ExtensionTestMessageListener ready_listener("ready");
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  ExtensionKeybindingRegistryViews* normal_registry =
      ExtensionKeybindingRegistryViews::From(browser());
  ASSERT_THAT(normal_registry, NotNull());
  const ui::Accelerator media_accel(ui::VKEY_MEDIA_NEXT_TRACK, ui::EF_NONE);
  ASSERT_TRUE(normal_registry->IsAcceleratorRegistered(media_accel));

  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(0, 0, 200, 200);
  views::Widget non_browser_widget;
  non_browser_widget.Init(std::move(params));
  non_browser_widget.Show();
  aura::Window* non_browser_window = non_browser_widget.GetNativeWindow();
  ASSERT_THAT(non_browser_window, NotNull());

  // Untrusted pinning (`kPinned`) is not locked fullscreen.
  ash::PinWindow(non_browser_window, /*trusted=*/false);
  EXPECT_FALSE(platform_util::IsSessionLockedFullscreen());
  EXPECT_TRUE(normal_registry->CanHandleAccelerators());
  ash::UnpinWindow(non_browser_window);

  // Trusted pinning (`kTrustedPinned`) suppresses extension shortcuts even when
  // the pinned window is not a `BrowserWindowInterface`.
  ash::PinWindow(non_browser_window, /*trusted=*/true);
  EXPECT_TRUE(platform_util::IsSessionLockedFullscreen());

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));
  EXPECT_FALSE(normal_registry->CanHandleAccelerators());
  static_cast<ui::MediaKeysListener::Delegate*>(normal_registry)
      ->OnMediaKeysAccelerator(media_accel);
  EXPECT_FALSE(event_observer.events().contains("commands.onCommand"));

  ash::UnpinWindow(non_browser_window);
  non_browser_widget.CloseNow();

  ExtensionTestMessageListener media_listener("command:media-command");
  EXPECT_FALSE(platform_util::IsSessionLockedFullscreen());
  EXPECT_TRUE(normal_registry->CanHandleAccelerators());
  static_cast<ui::MediaKeysListener::Delegate*>(normal_registry)
      ->OnMediaKeysAccelerator(media_accel);
  EXPECT_TRUE(media_listener.WaitUntilSatisfied());
}

// Extension action shortcuts must stay suppressed in a `TYPE_APP_POPUP` window
// (such as an OnTask OAuth popup) while another browser window is in locked
// fullscreen mode.
IN_PROC_BROWSER_TEST_P(
    LockedFullscreenWindowApiTestChromeOS,
    VerifyActionShortcutSuppressedInAppPopupOverLockedFullscreen) {
  ASSERT_TRUE(embedded_test_server()->Start());

  static constexpr char kManifest[] = R"({
    "name": "Action command",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["activeTab"],
    "action": {},
    "background": {"service_worker": "background.js"},
    "commands": {
      "_execute_action": {
        "suggested_key": {"default": "Ctrl+Shift+U"}
      }
    }
  })";
  static constexpr char kBackgroundScript[] = R"(
    chrome.action.onClicked.addListener(() => {
      chrome.test.sendMessage('action:clicked');
    });
    chrome.test.sendMessage('ready');
  )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundScript);

  ExtensionTestMessageListener ready_listener("ready");
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  LaunchBocaAppAndWait();
  BrowserWindowInterface* boca_browser = FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_browser, NotNull());

  std::optional<webapps::AppId> boca_app_id =
      ash::GetAppIdForSystemWebApp(profile(), ash::SystemWebAppType::BOCA);
  ASSERT_TRUE(boca_app_id.has_value());

  BrowserWindowInterface* popup_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForAppPopup(
          web_app::GenerateApplicationNameFromAppId(*boca_app_id),
          /*trusted_source=*/true, gfx::Rect(), profile(),
          /*user_gesture=*/true));
  ASSERT_THAT(popup_browser, NotNull());

  NavigateParams navigate_params(
      popup_browser,
      embedded_test_server()->GetURL("/extensions/test_file.txt"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);

  tabs::TabInterface* active_tab =
      TabListInterface::From(popup_browser)->GetActiveTab();
  ASSERT_THAT(active_tab, NotNull());
  content::WebContents* popup_web_contents = active_tab->GetContents();
  ASSERT_THAT(popup_web_contents, NotNull());
  ActiveTabPermissionGranter* popup_granter =
      ActiveTabPermissionGranter::FromWebContents(popup_web_contents);
  ASSERT_THAT(popup_granter, NotNull());
  EXPECT_FALSE(popup_granter->IsGranted(extension));

  ExtensionsContainer* popup_extensions_container =
      ExtensionsContainer::From(*popup_browser);
  ASSERT_THAT(popup_extensions_container, NotNull());
  auto* popup_action_view_model = static_cast<ExtensionActionViewModel*>(
      popup_extensions_container->GetActionForId(extension->id()));
  ASSERT_THAT(popup_action_view_model, NotNull());

  views::Widget* popup_widget = views::Widget::GetWidgetForNativeWindow(
      popup_browser->GetWindow()->GetNativeWindow());
  ASSERT_THAT(popup_widget, NotNull());
  views::FocusManager* popup_focus_manager = popup_widget->GetFocusManager();
  ASSERT_THAT(popup_focus_manager, NotNull());

  const ui::Accelerator action_accel(ui::VKEY_U,
                                     ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);

  LockBrowser(boca_browser, chromeos::LockedState::kOnTaskLocked);
  EXPECT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_browser));
  EXPECT_FALSE(platform_util::IsBrowserLockedFullscreen(popup_browser));
  EXPECT_TRUE(platform_util::IsSessionLockedFullscreen());

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));
  EXPECT_FALSE(popup_action_view_model->CanHandleAccelerators());
  EXPECT_FALSE(popup_focus_manager->ProcessAccelerator(action_accel));
  EXPECT_FALSE(event_observer.events().contains("action.onClicked"));
  EXPECT_FALSE(popup_granter->IsGranted(extension));

  UnlockBrowser(boca_browser, chromeos::LockedState::kOnTaskLocked);
  EXPECT_FALSE(platform_util::IsSessionLockedFullscreen());

  ExtensionTestMessageListener action_listener("action:clicked");
  EXPECT_TRUE(popup_action_view_model->CanHandleAccelerators());
  EXPECT_TRUE(popup_focus_manager->ProcessAccelerator(action_accel));
  EXPECT_TRUE(action_listener.WaitUntilSatisfied());
  EXPECT_TRUE(popup_granter->IsGranted(extension));
}

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       OpenLockedFullscreenWindowWithoutPermission) {
  ASSERT_TRUE(RunExtensionTest("locked_fullscreen/without_permission",
                               {.custom_arg = "openLockedFullscreenWindow"}))
      << message_;

  // Make sure no new windows get created (so only the one created by default
  // exists) since the call to chrome.windows.create fails on the javascript
  // side.
  EXPECT_EQ(1u, extensions::WindowControllerList::GetInstance()->size());
}

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       UpdateWindowToLockedFullscreenWithoutPermission) {
  ASSERT_TRUE(
      RunExtensionTest("locked_fullscreen/without_permission",
                       {.custom_arg = "updateWindowToLockedFullscreen"}))
      << message_;

  // chrome.windows.update call fails since this extension doesn't have the
  // correct permission and hence the current window has NONE as WindowPinType.
  EXPECT_EQ(chromeos::WindowPinType::kNone, GetCurrentWindowPinType());
}

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       RemoveLockedFullscreenFromWindowWithoutPermission) {
  VerifyRemoveWithoutPermission(chromeos::LockedState::kExtensionLocked);
}

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       RemoveOnTaskLockedWindowWithoutPermission) {
  VerifyRemoveWithoutPermission(chromeos::LockedState::kOnTaskLocked);
}

IN_PROC_BROWSER_TEST_P(LockedFullscreenWindowApiTestChromeOS,
                       RemoveOnTaskPausedWindowWithoutPermission) {
  VerifyRemoveWithoutPermission(chromeos::LockedState::kOnTaskLockedPaused);
}

INSTANTIATE_TEST_SUITE_P(All,
                         LockedFullscreenWindowApiTestChromeOS,
                         testing::Bool());
#endif  // BUILDFLAG (IS_CHROMEOS)

}  // namespace
}  // namespace extensions
