// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_NATIVE_WIDGET_MAC_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_NATIVE_WIDGET_MAC_H_

#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/command_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_native_widget.h"
#include "chrome/browser/ui/views/frame/glass_frame_service.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/base/mojom/window_show_state.mojom-forward.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/widget/native_widget_mac.h"

class BrowserWidget;
class BrowserView;
@class BrowserWindowTouchBarController;
@class BrowserWindowTouchBarViewsDelegate;

namespace tabs {
enum class VerticalTabStripCollapseState;
class VerticalTabStripStateController;
}  // namespace tabs

namespace viz {
class FrameTimingDetails;
}  // namespace viz

////////////////////////////////////////////////////////////////////////////////
//  BrowserNativeWidgetMac is a NativeWidgetMac subclass that provides
//  the window frame for the Chrome browser window.
//
class BrowserNativeWidgetMac : public views::NativeWidgetMac,
                               public BrowserNativeWidget,
                               public CommandObserver {
 public:
  BrowserNativeWidgetMac(BrowserWidget* browser_widget,
                         BrowserView* browser_view);

  BrowserNativeWidgetMac(const BrowserNativeWidgetMac&) = delete;
  BrowserNativeWidgetMac& operator=(const BrowserNativeWidgetMac&) = delete;

  BrowserWindowTouchBarController* GetTouchBarController() const;

  // Overridden from views::NativeWidgetMac:
  int32_t SheetOffsetY() override;
  void GetWindowFrameTitlebarHeight(bool* override_titlebar_height,
                                    float* titlebar_height) override;
  void OnFocusWindowToolbar() override;
  void OnWindowFullscreenTransitionStart() override;
  void OnWindowFullscreenTransitionComplete() override;
  void OnWindowWillStartLiveResize() override;
  void OnWindowDidEndLiveResize() override;
  void OnWidgetDestroyed(views::Widget* widget) override;

  // Overridden from BrowserNativeWidget:
  views::Widget::InitParams GetWidgetParams(
      views::Widget::InitParams::Ownership ownership) override;
  bool UseCustomFrame() const override;
  bool UsesNativeSystemMenu() const override;
  bool ShouldSaveWindowPlacement() const override;
  void GetWindowPlacement(
      gfx::Rect* bounds,
      ui::mojom::WindowShowState* show_state) const override;
  content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
      const input::NativeWebKeyboardEvent& event) override;
  bool HandleKeyboardEvent(const input::NativeWebKeyboardEvent& event) override;
  bool ShouldRestorePreviousBrowserWidgetState() const override;
  bool ShouldUseInitialVisibleOnAllWorkspaces() const override;
  void AnnounceTextInInProcessWindow(const std::u16string& text) override;

 protected:
  ~BrowserNativeWidgetMac() override;

  // Overridden from views::NativeWidgetMac:
  void ValidateUserInterfaceItem(
      int32_t command,
      remote_cocoa::mojom::ValidateUserInterfaceItemResult* result) override;
  bool WillExecuteCommand(
      int32_t command,
      ui::mojom::WindowOpenDisposition window_open_disposition,
      bool is_before_first_responder) override;
  bool ExecuteCommand(int32_t command,
                      ui::mojom::WindowOpenDisposition window_open_disposition,
                      bool is_before_first_responder) override;
  void PopulateCreateWindowParams(
      const views::Widget::InitParams& widget_params,
      remote_cocoa::mojom::CreateWindowParams* params) override;
  void CreateInProcessNSWindow(
      const remote_cocoa::mojom::CreateWindowParams* params) override;
  remote_cocoa::ApplicationHost* GetRemoteCocoaApplicationHost() override;
  void OnWindowInitialized() override;
  void OnWidgetInitDone() override;
  void OnWidgetThemeChanged(views::Widget* widget) override;
  void OnWindowDestroying(gfx::NativeWindow window) override;
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override;

  // Overridden from CommandObserver:
  void EnabledStateChangedForCommand(int id, bool enabled) override;

 private:
  bool IsGlassEligible() const;
  void UpdateGlassEligibility(bool is_glass_eligible);
  void UpdateBackgroundGeometry();
  void UpdateBackgroundColor();
  std::optional<int> GetGlassFrameHeight() const;
  std::optional<int> GetGlassFrameWidth() const;
  void OnVerticalTabStripModeChanged(
      tabs::VerticalTabStripStateController* controller);
  void OnVerticalTabStripCollapseChanged(
      tabs::VerticalTabStripCollapseState state);
  void OnVerticalTabStripResizingChanged(bool is_resizing);
  void RemoveGlassBackground(
      const viz::FrameTimingDetails& frame_timing_details);
  // Called when the window's first frame is on screen. Posts
  // EndInputContextDeferral().
  void OnFirstFramePresented(
      const viz::FrameTimingDetails& frame_timing_details);
  // Ends the input-context deferral set up in OnWidgetInitDone().
  void EndInputContextDeferral();

  raw_ptr<BrowserView> browser_view_;  // Weak. Our ClientView.
  BrowserWindowTouchBarViewsDelegate* __strong touch_bar_delegate_;
  NSView* __strong glass_background_view_;
  NSView* __strong tint_view_;
  NSView* __strong opaque_background_view_;

  std::optional<SkColor> last_theme_color_;
  std::optional<bool> last_is_vertical_tabs_;
  // Carries the validated key timestamp across HandleKeyboardEvent() ->
  // RedispatchKeyEvent() -> ExecuteCommand() (std::nullopt outside redispatch
  // so ExecuteCommand() falls back to [NSApp currentEvent] for in-process
  // windows).
  std::optional<base::TimeTicks> redispatched_event_time_;
  bool has_multiple_profiles_open_ = false;
  bool last_is_glass_eligible_ = false;
  bool is_window_live_resizing_ = false;
  base::CallbackListSubscription vertical_tab_subscription_;
  base::CallbackListSubscription vertical_tab_collapse_subscription_;
  base::CallbackListSubscription vertical_tab_resizing_subscription_;
  base::CallbackListSubscription glass_eligibility_subscription_;
  base::CallbackListSubscription multiple_open_profiles_subscription_;
  base::CallbackListSubscription paint_as_active_subscription_;

  // Kept apart from `weak_ptr_factory_`, which UpdateGlassEligibility()
  // invalidates, so a glass eligibility change does not cancel the
  // first-frame callback that ends the input-context deferral.
  base::WeakPtrFactory<BrowserNativeWidgetMac> input_context_weak_ptr_factory_{
      this};
  // Never invalidated early; tracks `this` lifetime across
  // HandleKeyboardEvent()'s synchronous RedispatchKeyEvent() call.
  base::WeakPtrFactory<BrowserNativeWidgetMac> redispatch_weak_ptr_factory_{
      this};
  base::WeakPtrFactory<BrowserNativeWidgetMac> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_NATIVE_WIDGET_MAC_H_
