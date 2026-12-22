// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_REMOTE_COCOA_APP_SHIM_IMMERSIVE_MODE_TABBED_CONTROLLER_COCOA_H_
#define COMPONENTS_REMOTE_COCOA_APP_SHIM_IMMERSIVE_MODE_TABBED_CONTROLLER_COCOA_H_

#import <AppKit/AppKit.h>

#include <cstddef>

#include "base/memory/raw_ref.h"
#include "components/remote_cocoa/common/native_widget_ns_window.mojom-shared.h"

@class BridgedContentView;
@class NativeWidgetMacOverlayNSWindow;

namespace gfx {
class Rect;
}

namespace remote_cocoa {

class ImmersiveModeControllerCocoa;

// Manages the tab strip overlay titlebar accessory owned by an
// ImmersiveModeControllerCocoa session.
class ImmersiveModeTabbedControllerCocoa {
 public:
  // Both `controller` and `tab_window` must be non-null. `controller` is
  // retained as a raw_ref and must outlive this object; `tab_window` is held
  // weakly.
  ImmersiveModeTabbedControllerCocoa(
      ImmersiveModeControllerCocoa* controller,
      NativeWidgetMacOverlayNSWindow* tab_window);
  ImmersiveModeTabbedControllerCocoa(
      const ImmersiveModeTabbedControllerCocoa&) = delete;
  ImmersiveModeTabbedControllerCocoa& operator=(
      const ImmersiveModeTabbedControllerCocoa&) = delete;
  ~ImmersiveModeTabbedControllerCocoa();

  // TODO(crbug.com/40261565): Init() does not add the controller. It
  // will be added / removed from the view controller tree during
  // UpdateToolbarVisibility(). Remove this comment once the bug has been
  // resolved.
  void Init();

  // Prepares the tab overlay for detachment while `controller_` still treats
  // this helper as active (so child-window removal callbacks ignore
  // `tab_window_`). Returns the number of reveal locks released from child
  // windows of `tab_window_` when `!for_destruction`.
  size_t PrepareForDetach(bool for_destruction);

  void UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle style);
  void OnTopViewBoundsChanged(const gfx::Rect& bounds);
  void RevealLocked();
  void RevealUnlocked();
  void Reanchor();

  // Ensures `tab_window_` is z-order on top of any siblings when already
  // parented to `overlay_window_` on the active space.
  void OrderTabWindowZOrderOnTop();

  NativeWidgetMacOverlayNSWindow* tab_window() { return tab_window_; }
  bool is_reordering_tab_window() const { return is_reordering_tab_window_; }

 private:
  // Moves `tab_window_`'s content view into `tab_titlebar_view_controller_`
  // with matching size constraints and installs an opaque placeholder view.
  void ReparentTabContentViewToTitlebar();

  // Reattaches `tab_window_` to `overlay_window` if needed.
  void AttachTabWindow();

  // Attaches and styles `browser_window`'s NSToolbar and applies the active
  // toolbar visibility style when attaching mid-fullscreen.
  void ConfigureToolbar();

  void TitlebarReveal();
  void TitlebarHide();
  void AddController();
  void RemoveController();

  const raw_ref<ImmersiveModeControllerCocoa> controller_;
  bool prepared_for_detach_ = false;
  bool is_reordering_tab_window_ = false;
  NativeWidgetMacOverlayNSWindow* __weak tab_window_;
  BridgedContentView* __weak tab_content_view_;
  NSTitlebarAccessoryViewController* __strong tab_titlebar_view_controller_;
};

}  // namespace remote_cocoa

#endif  // COMPONENTS_REMOTE_COCOA_APP_SHIM_IMMERSIVE_MODE_TABBED_CONTROLLER_COCOA_H_
