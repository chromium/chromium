// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_DESKTOP_WINDOW_TREE_HOST_LINUX_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_DESKTOP_WINDOW_TREE_HOST_LINUX_H_

#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "build/config/linux/dbus/buildflags.h"
#include "chrome/browser/ui/views/frame/browser_desktop_window_tree_host.h"
#include "ui/base/mojom/window_show_state.mojom-forward.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/linux/device_scale_factor_observer.h"
#include "ui/platform_window/platform_window_delegate.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_linux.h"

#if BUILDFLAG(USE_DBUS)
#include "chrome/browser/ui/views/frame/dbus_appmenu.h"
#endif

class BrowserWidget;
class BrowserView;
class BrowserNativeWidgetAuraLinux;
enum class TabDragKind;

namespace views {
class DesktopNativeWidgetAura;
}  // namespace views

namespace ui {
class LinuxUi;
}  // namespace ui

class BrowserDesktopWindowTreeHostLinux
    : public BrowserDesktopWindowTreeHost,
      public views::DesktopWindowTreeHostLinux,
      ui::DeviceScaleFactorObserver {
 public:
  BrowserDesktopWindowTreeHostLinux(
      views::internal::NativeWidgetDelegate* native_widget_delegate,
      views::DesktopNativeWidgetAura* desktop_native_widget_aura,
      BrowserView* browser_view,
      BrowserWidget* browser_widget);

  BrowserDesktopWindowTreeHostLinux(const BrowserDesktopWindowTreeHostLinux&) =
      delete;
  BrowserDesktopWindowTreeHostLinux& operator=(
      const BrowserDesktopWindowTreeHostLinux&) = delete;

  ~BrowserDesktopWindowTreeHostLinux() override;

  // Advertises the browser's org.gtk.Actions "quit" action on this window if
  // it is a normal browser window that uses the browser's own desktop entry,
  // and clears it otherwise. Called again when the profile's per-profile
  // desktop entry is installed or removed.
  void UpdateGtkApplicationDBusProperties();

  // Called when the tab drag status changes for this window.
  void TabDraggingKindChanged(TabDragKind tab_drag_kind);

  // Called when the frame insets changed without a frame type or window state
  // change, e.g. when entering or leaving unframed mode.
  void FrameInsetsChanged();

  // Returns true if the system supports client-drawn shadows.  We may still
  // choose not to draw a shadow eg. when the "system titlebar and borders"
  // setting is enabled, or when the window is maximized/fullscreen.
  bool SupportsClientFrameShadow() const;

  // Returns the insets of the parts of the window (client-drawn shadows and
  // resize borders) that the window manager does not treat as part of the
  // window. If `restored` is true, returns the insets for the normal (restored)
  // window state rather than the current state.
  gfx::Insets GetInvisibleFrameInsets(bool restored) const;

  // views::DesktopWindowTreeHostLinux:
  void UpdateFrameHints() override;

  // aura::WindowTreeHost:
  gfx::Insets GetInvisibleFrameInsetsInDIP() const override;

 private:
  // DesktopWindowTreeHostPlatform:
  void AddAdditionalInitProperties(
      const views::Widget::InitParams& params,
      ui::PlatformWindowInitProperties* properties) override;
  void SetWindowIcons(const gfx::ImageSkia& window_icon,
                      const gfx::ImageSkia& app_icon) override;

  // BrowserDesktopWindowTreeHost:
  DesktopWindowTreeHost* AsDesktopWindowTreeHost() override;
  bool UsesNativeSystemMenu() const override;

  // views::DesktopWindowTreeHostLinux:
  void Init(const views::Widget::InitParams& params) override;
  void OnWidgetInitDone() override;
  void CloseNow() override;
  void Show(ui::mojom::WindowShowState show_state,
            const gfx::Rect& restore_bounds) override;
  void ClientDestroyedWidget() override;

  // ui::X11ExtensionDelegate:
  bool IsOverrideRedirect(const ui::X11Extension& x11_extension) const override;

  // ui::PlatformWindowDelegate
  gfx::Insets CalculateInsetsInDIP(
      ui::PlatformWindowState window_state) const override;
  void OnWindowStateChanged(ui::PlatformWindowState old_state,
                            ui::PlatformWindowState new_state) override;
  void OnWindowTiledStateChanged(ui::WindowTiledEdges new_tiled_edges) override;
  void OnWindowManagerCapabilitiesChanged(
      ui::WindowManagerCapabilities new_capabilities) override;

  // ui::NativeThemeObserver:
  void OnNativeThemeUpdated(ui::NativeTheme* observed_theme) override;

  // views::OnDeviceScaleFactorChanged:
  void OnDeviceScaleFactorChanged() override;

#if BUILDFLAG(USE_DBUS)
  bool ShouldAdvertiseDbusAppQuitAction() const;
  void OnDbusAppQuitActionExported(const std::string& unique_bus_name);
#endif

  // Returns the invisible frame insets for the normal window state, i.e. the
  // insets that are published as _GTK_FRAME_EXTENTS while the window is in
  // that state.
  gfx::Insets GetNormalStateInvisibleFrameInsets() const;

  raw_ptr<BrowserView> browser_view_ = nullptr;
  raw_ptr<BrowserWidget> browser_widget_ = nullptr;
  raw_ptr<BrowserNativeWidgetAuraLinux> native_widget_ = nullptr;

  // The window state before the window was minimized.
  ui::PlatformWindowState state_before_minimized_ =
      ui::PlatformWindowState::kNormal;

  // The normal state invisible frame insets when the window last left the
  // normal state. The restored bounds of a maximized or fullscreen window are
  // the bounds from before it left the normal state, so they include these
  // insets.
  std::optional<gfx::Insets> restored_invisible_frame_insets_;

#if BUILDFLAG(USE_DBUS)
  // Each browser frame maintains its own menu bar object because the lower
  // level dbus protocol associates a xid to a menu bar; we can't map multiple
  // xids to the same menu bar.
  std::unique_ptr<DbusAppmenu> dbus_appmenu_;

  // Whether the window advertises the org.gtk.Actions "quit" action.
  bool gtk_application_dbus_properties_set_ = false;
#endif

  base::ScopedObservation<ui::LinuxUi, ui::DeviceScaleFactorObserver>
      scale_observation_{this};

  base::WeakPtrFactory<BrowserDesktopWindowTreeHostLinux> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_DESKTOP_WINDOW_TREE_HOST_LINUX_H_
