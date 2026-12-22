// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/remote_cocoa/app_shim/immersive_mode_tabbed_controller_cocoa.h"

#include <cstddef>

#include "base/apple/foundation_util.h"
#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#import "components/remote_cocoa/app_shim/NSToolbar+Private.h"
#import "components/remote_cocoa/app_shim/bridged_content_view.h"
#import "components/remote_cocoa/app_shim/browser_native_widget_window_mac.h"
#include "components/remote_cocoa/app_shim/features.h"
#include "components/remote_cocoa/app_shim/immersive_mode_controller_cocoa.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_overlay_nswindow.h"
#import "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#include "components/remote_cocoa/app_shim/override_ns_next_step_frame_hit_test.h"
#include "ui/gfx/geometry/rect.h"

@interface TabTitlebarView : NSView
@end

@implementation TabTitlebarView
- (NSView*)tabContentView {
  CHECK(self.subviews.count > 0);
  return base::apple::ObjCCastStrict<BridgedContentView>(self.subviews[0]);
}

- (void)viewDidMoveToWindow {
  // During transition from regular to fullscreen, the TabTitlebarView is first
  // added to the main browser's NSWindow, then moved to
  // NSToolbarFullscreenWindow. Only NSToolbarFullscreenWindow needs hit test
  // overriding.
  if (remote_cocoa::IsNSToolbarFullScreenWindow(self.window)) {
    remote_cocoa::SetNSNextStepFrameHitTestTargetView(self.window,
                                                      self.tabContentView);
  }
}

- (void)viewWillMoveToWindow:(NSWindow*)newWindow {
  // Removing from NSToolbarFullscreenWindow, hence reset hit test overriding.
  if (newWindow != self.window &&
      remote_cocoa::IsNSToolbarFullScreenWindow(self.window)) {
    remote_cocoa::SetNSNextStepFrameHitTestTargetView(self.window, nil);
  }
}
@end

namespace {
void SetAlwaysShowTrafficLights(NSWindow* browser_window, bool always_show) {
  [base::apple::ObjCCast<BrowserNativeWidgetWindow>(browser_window)
      setAlwaysShowTrafficLights:always_show];
}
}  // namespace

namespace remote_cocoa {

ImmersiveModeTabbedControllerCocoa::ImmersiveModeTabbedControllerCocoa(
    ImmersiveModeControllerCocoa* controller,
    NativeWidgetMacOverlayNSWindow* tab_window)
    : controller_(CHECK_DEREF(controller)) {
  CHECK(tab_window);

  // MacOS 26 has event routing issues with right-mouse events and needs to be
  // worked around by swizzling internal AppKit methods.
  OverrideNSNextStepFrameHitTest();

  tab_window_ = tab_window;
#ifndef NDEBUG
  tab_window_.title = @"tab overlay";
#endif  // NDEBUG

  controller_->browser_window().titleVisibility = NSWindowTitleHidden;

  tab_titlebar_view_controller_ =
      [[NSTitlebarAccessoryViewController alloc] init];
  tab_titlebar_view_controller_.view = [[TabTitlebarView alloc] init];

  // The view is pinned to the opposite side of the traffic lights. A view long
  // enough is able to paint underneath the traffic lights. This also works with
  // RTL setups.
  tab_titlebar_view_controller_.layoutAttribute = NSLayoutAttributeTrailing;
}

size_t ImmersiveModeTabbedControllerCocoa::PrepareForDetach(
    bool for_destruction) {
  CHECK(!prepared_for_detach_);
  prepared_for_detach_ = true;

  SetAlwaysShowTrafficLights(controller_->browser_window(), false);

  size_t dropped_locks = 0;
  if (tab_window_) {
    if (!for_destruction) {
      // Release any reveal locks held by child windows of `tab_window_` before
      // stopping child window observation so those locks are not leaked.
      for (NSWindow* child in [tab_window_.childWindows copy]) {
        if (controller_->window_lock_received_.erase(child) > 0) {
          ++dropped_locks;
        }
      }
    }
    controller_->StopObservingChildWindows(tab_window_);
    if (!for_destruction &&
        tab_window_.parentWindow == controller_->overlay_window()) {
      // Detach while `tab_controller_` is still active on `controller_` so
      // OnChildWindowRemoved() ignores it instead of checking
      // `window_lock_received_`.
      [controller_->overlay_window() removeChildWindow:tab_window_];
    }
  }
  return dropped_locks;
}

ImmersiveModeTabbedControllerCocoa::~ImmersiveModeTabbedControllerCocoa() {
  CHECK(prepared_for_detach_);
  [tab_titlebar_view_controller_ removeFromParentViewController];
  NSWindow* browser_window = controller_->browser_window();
  browser_window.toolbar = nil;
  browser_window.toolbarStyle = NSWindowToolbarStyleAutomatic;
  BridgedContentView* tab_content_view = tab_content_view_;
  [tab_content_view removeFromSuperview];
  if (tab_window_) {
    tab_window_.contentView = tab_content_view;
    tab_window_.ignoresMouseEvents = NO;
  }
  tab_titlebar_view_controller_ = nil;
}

void ImmersiveModeTabbedControllerCocoa::Init() {
  SetAlwaysShowTrafficLights(controller_->browser_window(), true);
  ReparentTabContentViewToTitlebar();
  AttachTabWindow();
  ConfigureToolbar();
  if (controller_->fullscreen_transition_complete_) {
    controller_->ObserveChildWindows(tab_window_);
  }
}

void ImmersiveModeTabbedControllerCocoa::ReparentTabContentViewToTitlebar() {
  BridgedContentView* tab_content_view =
      base::apple::ObjCCastStrict<BridgedContentView>(tab_window_.contentView);
  [tab_content_view removeFromSuperview];
  tab_content_view_ = tab_content_view;

  // Use a placeholder view since the content has been moved to the
  // NSTitlebarAccessoryViewController.
  tab_window_.contentView = [[OpaqueView alloc] init];
  if (base::FeatureList::IsEnabled(
          remote_cocoa::features::kImmersiveFullscreenOverlayWindowDebug)) {
    [tab_window_ debugWithColor:NSColor.redColor];
  }

  // This will allow the NSToolbarFullScreenWindow to become key when
  // interacting with the tab strip.
  // The `overlay_window_` is handled the same way in ImmersiveModeController.
  // See the comment there for more details.
  tab_window_.ignoresMouseEvents = YES;

  [tab_titlebar_view_controller_.view addSubview:tab_content_view];
  [tab_titlebar_view_controller_.view setFrameSize:tab_window_.frame.size];
  tab_titlebar_view_controller_.fullScreenMinHeight =
      tab_window_.frame.size.height;

  // Keep the tab content view's size in sync with its parent view.
  tab_content_view_.translatesAutoresizingMaskIntoConstraints = NO;
  [tab_content_view_.heightAnchor
      constraintEqualToAnchor:tab_content_view_.superview.heightAnchor]
      .active = YES;
  [tab_content_view_.widthAnchor
      constraintEqualToAnchor:tab_content_view_.superview.widthAnchor]
      .active = YES;
  [tab_content_view_.centerXAnchor
      constraintEqualToAnchor:tab_content_view_.superview.centerXAnchor]
      .active = YES;
  [tab_content_view_.centerYAnchor
      constraintEqualToAnchor:tab_content_view_.superview.centerYAnchor]
      .active = YES;
}

void ImmersiveModeTabbedControllerCocoa::AttachTabWindow() {
  // During fullscreen restore or split screen restore tab window can be left
  // without a parent, leading to the window being hidden which causes
  // compositing to stop (crbug.com/367713542). Check `wants_to_be_visible()`
  // rather than `tab_window_.visible` so restored windows are reattached, while
  // still skipping windows that have not yet been shown (e.g. mid-fullscreen
  // V->H before Show()) or when off the active space (crbug.com/40549198).
  NativeWidgetMacOverlayNSWindow* overlay_window =
      controller_->overlay_window();
  NativeWidgetNSWindowBridge* tab_bridge =
      NativeWidgetNSWindowBridge::GetFromNSWindow(tab_window_);
  if (!tab_window_.parentWindow &&
      (!tab_bridge || tab_bridge->wants_to_be_visible()) &&
      overlay_window.visible && overlay_window.onActiveSpace) {
    [overlay_window addChildWindow:tab_window_ ordered:NSWindowAbove];
  }
}

void ImmersiveModeTabbedControllerCocoa::ConfigureToolbar() {
  NSWindow* browser_window = controller_->browser_window();

  // The presence of a visible NSToolbar causes the titlebar to be revealed.
  NSToolbar* toolbar = [[NSToolbar alloc] init];
  if (controller_->last_used_style().has_value()) {
    // Start hidden when attaching mid-fullscreen so UpdateToolbarVisibility()
    // applies the active visibility style cleanly without flashing the titlebar
    // in content fullscreen, and ensures TitlebarReveal() runs its z-order
    // adjustment.
    toolbar.visible = NO;
  }
  browser_window.toolbar = toolbar;
  // Since macOS 26, a titlebar accessory of type NSLayoutAttributeTrailing can
  // only customize its height when using UnifiedCompat toolbar style.
  // This style is available since macOS 11.0. It is a no-op for Chrome on
  // pre-macOS 26. However, if Chrome starts using NSToolbarItem in the future,
  // their height will be affected by this style.
  browser_window.toolbarStyle = NSWindowToolbarStyleUnifiedCompact;

  // Apply the active toolbar visibility style (including refreshing the base
  // controller's autohide/thin-controller state) when attaching mid-fullscreen.
  if (controller_->last_used_style().has_value()) {
    controller_->ForceToolbarVisibilityUpdate();
  }
}

void ImmersiveModeTabbedControllerCocoa::UpdateToolbarVisibility(
    mojom::ToolbarVisibilityStyle style) {
  // TODO(crbug.com/40261565): A NSTitlebarAccessoryViewController hosted
  // in the titlebar, as opposed to above or below it, does not hide/show when
  // using the `hidden` property. Instead we must entirely remove the view
  // controller to make the view hide. Switch to using the `hidden` property
  // once Apple resolves this bug.
  switch (style) {
    case mojom::ToolbarVisibilityStyle::kAlways:
      AddController();
      TitlebarReveal();
      break;
    case mojom::ToolbarVisibilityStyle::kAutohide: {
      NSWindow* browser_window = controller_->browser_window();
      const bool needs_add = ![browser_window.titlebarAccessoryViewControllers
          containsObject:tab_titlebar_view_controller_];
      if (needs_add && controller_->reveal_lock_count() == 0 &&
          browser_window.toolbar && !browser_window.toolbar.visible) {
        // Ensure TitlebarHide() below transitions `toolbar.visible` from YES
        // to NO after AddController() so AppKit collapses the newly-added tab
        // titlebar accessory instead of leaving it visible without the toolbar.
        browser_window.toolbar.visible = YES;
      }
      AddController();
      // An outstanding reveal lock keeps top chrome on screen. The titlebar is
      // hidden later, once the last lock is released and RevealUnlocked() runs.
      if (controller_->reveal_lock_count() > 0) {
        TitlebarReveal();
      } else {
        TitlebarHide();
      }
      break;
    }
    case mojom::ToolbarVisibilityStyle::kNone:
      RemoveController();
      TitlebarHide();
      break;
  }
}

void ImmersiveModeTabbedControllerCocoa::AddController() {
  NSWindow* window = controller_->browser_window();
  if (![window.titlebarAccessoryViewControllers
          containsObject:tab_titlebar_view_controller_]) {
    [window addTitlebarAccessoryViewController:tab_titlebar_view_controller_];
  }
}

void ImmersiveModeTabbedControllerCocoa::RemoveController() {
  [tab_titlebar_view_controller_ removeFromParentViewController];
}

void ImmersiveModeTabbedControllerCocoa::OnTopViewBoundsChanged(
    const gfx::Rect& bounds) {
  NSRect frame = bounds.ToCGRect();
  [tab_titlebar_view_controller_.view
      setFrameSize:NSMakeSize(
                       frame.size.width,
                       tab_titlebar_view_controller_.view.frame.size.height)];
}

void ImmersiveModeTabbedControllerCocoa::RevealLocked() {
  AddController();
  TitlebarReveal();
}

void ImmersiveModeTabbedControllerCocoa::RevealUnlocked() {
  if (controller_->last_used_style() ==
      mojom::ToolbarVisibilityStyle::kAutohide) {
    TitlebarHide();
  }
}

void ImmersiveModeTabbedControllerCocoa::TitlebarReveal() {
  NSToolbar* toolbar = controller_->browser_window().toolbar;
  if (!toolbar || toolbar.visible) {
    return;
  }
  toolbar.visible = YES;

  // The tab controller and toolbar views are siblings. When the toolbar view
  // is removed then re-added it becomes z-order on top of the tab controller
  // view. This becomes an issue when the window is not active but we want to
  // handle the first click. The toolbar view returns NO for
  // -acceptsFirstMouse:. Prefer to send the toolbar view to the back of the
  // siblings list. If we are unable to get a handle on the toolbar view remove
  // and re-add the tab controller so its view is z-order above the toolbar
  // view. See http://crbug/40283902 for details.
  // TODO(http://crbug.com/40261565): Remove when FB12010731 is fixed in AppKit.
  if (NSView* toolbar_view = toolbar.privateToolbarView) {
    [toolbar_view.superview addSubview:toolbar_view
                            positioned:NSWindowBelow
                            relativeTo:nil];
  } else {
    // We want to know if the toolbar no longer responds to _toolbarView but
    // since we have a backup workaround DumpWithoutCrashing();
    base::debug::DumpWithoutCrashing();
    RemoveController();
    AddController();
  }
}

void ImmersiveModeTabbedControllerCocoa::TitlebarHide() {
  controller_->browser_window().toolbar.visible = NO;
}

void ImmersiveModeTabbedControllerCocoa::Reanchor() {
  if (tab_window_ && tab_content_view_) {
    controller_->LayoutWindowWithAnchorView(tab_window_, tab_content_view_);
  }
}

void ImmersiveModeTabbedControllerCocoa::OrderTabWindowZOrderOnTop() {
  // Keep the tab window on top of its siblings. This will allow children of tab
  // window to always be z-order on top of overlay window children.
  // Practically this allows for the tab preview hover card to be z-order on top
  // of omnibox results popup.
  // If the tab window does not have a parent, the parent is not the overlay
  // window, or the overlay window is not on the active space, do not perform
  // the shuffle (to avoid throwing off child window counts during fullscreen
  // exit or triggering an unwanted Space switch).
  NativeWidgetMacOverlayNSWindow* overlay_window =
      controller_->overlay_window();
  if (!tab_window_ || !overlay_window.onActiveSpace) {
    return;
  }
  if (tab_window_.parentWindow == overlay_window &&
      overlay_window.childWindows.lastObject != tab_window_) {
    base::AutoReset<bool> reordering(&is_reordering_tab_window_, true);
    [overlay_window removeChildWindow:tab_window_];
    [overlay_window addChildWindow:tab_window_ ordered:NSWindowAbove];
  }
}

}  // namespace remote_cocoa
