// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/browser_native_widget_aura_linux.h"

#include <optional>
#include <string>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration_linux.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_desktop_window_tree_host_linux.h"
#include "chrome/browser/ui/views/frame/browser_native_widget_factory.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/common/pref_names.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/platform_window/platform_window.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

bool ShouldUseAppIdentity(BrowserWindowInterface& browser) {
  if (browser.GetType() == BrowserWindowInterface::Type::TYPE_APP) {
    return true;
  }
  if (browser.GetType() != BrowserWindowInterface::Type::TYPE_APP_POPUP) {
    return false;
  }
  const std::string app_id = web_app::GetAppIdFromApplicationName(
      BrowserInitState::From(&browser)->create_params().app_name);
  const extensions::Extension* extension =
      (!app_id.empty() && browser.GetProfile())
          ? extensions::ExtensionRegistry::Get(browser.GetProfile())
                ->GetInstalledExtension(app_id)
          : nullptr;
  if (extension && !extension->is_app()) {
    content::WebContents* contents =
        browser.GetTabStripModel()->GetActiveWebContents();
    if (!contents) {
      return false;
    }
    const GURL& url = contents->GetVisibleURL();
    return url.SchemeIs(extensions::kExtensionScheme) &&
           url.host() == extension->id();
  }
  return true;
}

}  // namespace

BrowserNativeWidgetAuraLinux::BrowserNativeWidgetAuraLinux(
    BrowserWidget* browser_widget,
    BrowserView* browser_view)
    : BrowserNativeWidgetAura(browser_widget, browser_view) {
  use_custom_frame_pref_.Init(
      prefs::kUseCustomChromeFrame,
      browser_view->browser()->GetProfile()->GetPrefs(),
      base::BindRepeating(
          &BrowserNativeWidgetAuraLinux::OnUseCustomChromeFrameChanged,
          base::Unretained(this)));
  desktop_entry_subscription_ =
      shell_integration_linux::RegisterPerProfileDesktopEntryChangedCallback(
          base::BindRepeating(
              &BrowserNativeWidgetAuraLinux::OnPerProfileDesktopEntryChanged,
              weak_ptr_factory_.GetWeakPtr()));
}

BrowserNativeWidgetAuraLinux::~BrowserNativeWidgetAuraLinux() = default;

void BrowserNativeWidgetAuraLinux::OnHostClosed() {
  host_ = nullptr;
  BrowserNativeWidgetAura::OnHostClosed();
}

views::Widget::InitParams BrowserNativeWidgetAuraLinux::GetWidgetParams(
    views::Widget::InitParams::Ownership ownership) {
  views::Widget::InitParams params(ownership);
  params.native_widget = this;

  window_class_ = GetWindowClass();
  params.wm_class_name = window_class_.wm_class_name;
  params.wm_class_class = window_class_.wm_class_class;
  params.wayland_app_id = window_class_.wayland_app_id;
  const char kX11WindowRoleBrowser[] = "browser";
  const char kX11WindowRolePopup[] = "pop-up";
  params.wm_role_name = browser_view()->browser()->GetType() ==
                                BrowserWindowInterface::Type::TYPE_NORMAL
                            ? std::string(kX11WindowRoleBrowser)
                            : std::string(kX11WindowRolePopup);
  params.remove_standard_frame = ShouldRequestCustomFrame();
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;

  return params;
}

BrowserNativeWidgetAuraLinux::WindowClass
BrowserNativeWidgetAuraLinux::GetWindowClass() const {
  WindowClass window_class;
  // Set up a custom WM_CLASS for some sorts of window types. This allows
  // task switchers in X11 environments to distinguish between main browser
  // windows and e.g app windows.
  BrowserWindowInterface& browser = *browser_view()->browser();
  const bool is_app = ShouldUseAppIdentity(browser);
  window_class.wm_class_name =
      is_app ? shell_integration_linux::GetWMClassFromAppName(
                   BrowserInitState::From(&browser)->create_params().app_name)
             // This window is a hosted app or v1 packaged app.
             // NOTE: v2 packaged app windows are created by
             // ChromeNativeAppWindowViews.
             : shell_integration_linux::GetProgramClassName();
  window_class.wm_class_class = shell_integration_linux::GetProgramClassClass();

  if (is_app && browser.GetProfile()) {
    const std::string& app_name =
        BrowserInitState::From(&browser)->create_params().app_name;
    CHECK(!app_name.empty());
    CHECK(!browser.GetProfile()->GetPath().empty());
    const std::string desktop_id =
        shell_integration_linux::GetXdgAppIdForWebApp(
            app_name, browser.GetProfile()->GetPath());
    // --class overrides the app ID, like it overrides the X11 res_class.
    window_class.wayland_app_id =
        shell_integration_linux::GetProgramClassClassForDesktopId(desktop_id);
    if (base::StartsWith(app_name, web_app::kCrxAppPrefix)) {
      window_class.wm_class_name = desktop_id;
      window_class.wm_class_class = window_class.wayland_app_id;
    }
  } else {
    window_class.wayland_app_id = window_class.wm_class_class;
    // Give windows of non-default profiles their own identity if a matching
    // desktop entry is installed, so the desktop environment can show them
    // with the profile's own launcher and icon. Off-the-record windows use the
    // identity of their original profile.
    if (!is_app && browser.GetProfile()) {
      const std::string desktop_id =
          shell_integration_linux::GetInstalledPerProfileDesktopId(
              browser.GetProfile()->GetOriginalProfile()->GetPath());
      if (!desktop_id.empty()) {
        window_class.wm_class_name = desktop_id;
        window_class.wm_class_class =
            shell_integration_linux::GetProgramClassClassForDesktopId(
                desktop_id);
        window_class.wayland_app_id = window_class.wm_class_class;
      }
    }
  }
  return window_class;
}

void BrowserNativeWidgetAuraLinux::UpdateWindowClass() {
  if (!host_ || !browser_view() || !browser_view()->browser()) {
    return;
  }
  const WindowClass window_class = GetWindowClass();
  if (window_class == window_class_) {
    return;
  }
  window_class_ = window_class;
  host_->platform_window()->SetWindowClass(window_class.wm_class_name,
                                           window_class.wm_class_class,
                                           window_class.wayland_app_id);
}

void BrowserNativeWidgetAuraLinux::OnPerProfileDesktopEntryChanged(
    const base::FilePath& profile_path) {
  const BrowserWindowInterface* browser =
      browser_view() ? browser_view()->browser() : nullptr;
  if (!host_ || !browser || !browser->GetProfile() ||
      browser->GetProfile()->GetOriginalProfile()->GetPath() != profile_path) {
    return;
  }
  // The profile's desktop entry was installed or removed while this window
  // was open, so switch the window to the identity new windows of the profile
  // get. When an entry is removed, this runs before the file is deleted, so
  // the window never refers to a missing entry.
  UpdateWindowClass();
  host_->UpdateGtkApplicationDBusProperties();
}

bool BrowserNativeWidgetAuraLinux::UseCustomFrame() const {
  // Follow the compositor if it enforces a decoration mode.
  if (host_ && host_->platform_window()) {
    if (std::optional<bool> enforced_native_frame =
            host_->platform_window()->GetCompositorEnforcedNativeFrame()) {
      return !*enforced_native_frame;
    }
  }
  return ShouldRequestCustomFrame();
}

bool BrowserNativeWidgetAuraLinux::ShouldRequestCustomFrame() const {
  if (!browser_view()) {
    return false;
  }

  // If the platform does not support server side decorations, ignore the user
  // preference and return true.
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformRuntimeProperties()
           .supports_server_side_window_decorations) {
    return true;
  }

  // Floating windows always get a custom frame.
  if (browser_view()->GetIsFloatingType()) {
    return true;
  }

  // Web apps that draw into the title bar area need a custom frame.
  if (browser_view()->AppUsesWindowControlsOverlay() ||
      browser_view()->AppUsesUnframedMode()) {
    return true;
  }

  // Normal browser windows and web app windows get a custom frame per the
  // user's preference.
  return use_custom_frame_pref_.GetValue() &&
         (browser_view()->GetIsNormalType() ||
          browser_view()->GetIsWebAppType());
}

void BrowserNativeWidgetAuraLinux::TabDraggingKindChanged(
    TabDragKind tab_drag_kind) {
  host_->TabDraggingKindChanged(tab_drag_kind);
}

void BrowserNativeWidgetAuraLinux::FrameInsetsChanged() {
  if (host_) {
    host_->FrameInsetsChanged();
  }
}

gfx::Insets BrowserNativeWidgetAuraLinux::GetInvisibleFrameInsets(
    bool restored) const {
  return host_ ? host_->GetInvisibleFrameInsets(restored) : gfx::Insets();
}

void BrowserNativeWidgetAuraLinux::ClientDestroyedWidget() {
  use_custom_frame_pref_.Destroy();
  BrowserNativeWidgetAura::ClientDestroyedWidget();
}

bool BrowserNativeWidgetAuraLinux::ShouldDrawRestoredFrameShadow() const {
  return host_->SupportsClientFrameShadow() && UseCustomFrame();
}

void BrowserNativeWidgetAuraLinux::OnUseCustomChromeFrameChanged() {
  if (!browser_widget()) {
    return;
  }

  // Tell the window manager to add or remove system borders.
  browser_widget()->set_frame_type(
      ShouldRequestCustomFrame() ? views::Widget::FrameType::kForceCustom
                                 : views::Widget::FrameType::kForceNative);
  browser_widget()->FrameTypeChanged();
  host_->UpdateFrameHints();
}

BrowserNativeWidget* BrowserNativeWidgetFactory::Create(
    BrowserWidget* browser_widget,
    BrowserView* browser_view) {
  return new BrowserNativeWidgetAuraLinux(browser_widget, browser_view);
}
