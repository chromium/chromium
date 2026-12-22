// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_PRIVACY_OVERLAY_MAC_H_
#define REMOTING_HOST_PRIVACY_OVERLAY_MAC_H_

#import <Cocoa/Cocoa.h>
#include <CoreGraphics/CoreGraphics.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/apple/scoped_cftyperef.h"
#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "remoting/host/disconnect_window_base.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "ui/events/types/event_type.h"

@class PrivacyOverlayBackdropView;
@class PrivacyOverlayBackdropWindow;
@class PrivacyOverlayButtonView;
@class PrivacyOverlayButtonWindow;
@class PrivacyOverlayNotificationObserver;

namespace remoting {

class ClientSessionControl;
class LocalInputMonitor;

// Implements the macOS "Light Curtain" Privacy Overlay (`HostWindow`).
//
// Architecture:
// 1. Per-Display Backdrop Windows (`backdrop_windows_`):
//    One borderless, click-through (`ignoresMouseEvents = YES`),
//    capture-excluded (`NSWindowSharingNone` +
//    `CGSSetWindowCaptureExcludeShape`) backdrop window per active `NSScreen`
//    at `NSScreenSaverWindowLevel`.
// 2. On-Demand Floating Disconnect Button Window (`button_window_`):
//    A single borderless, non-activating (`NSPanel`), capture-excluded panel at
//    `NSScreenSaverWindowLevel + 1` wrapping the localized "Stop Sharing"
//    button. In its idle state, `button_window_` is ordered out (`orderOut:`,
//    removing it from the screen window list so `visible == NO`), and also
//    marked transparent (`alphaValue = 0`) and click-through
//    (`ignoresMouseEvents = YES`) as defense-in-depth across WindowServer
//    ordering transitions so remote clicks at the button's screen coordinates
//    pass through to underlying desktop applications. When local physical
//    pointer or keyboard input is detected via `local_input_monitor_`,
//    `button_window_` becomes visible and clickable on the target `NSScreen`
//    for `kAutoHideTimeout` (10s). Events synthesized by the CRD host process
//    (`kCGEventSourceUnixProcessID == getpid()`) never activate the button: a
//    remote button, drag, or scroll event that reaches the button makes it
//    click-through and visually hidden (ordered out while auto-hiding, or
//    `alphaValue = 0` while ordered in for VoiceOver / no-monitor) and re-posts
//    a copy to the window beneath; the next local input (or a bounded 500ms
//    timer when local monitoring failed or VoiceOver is running) restores
//    visibility and click targeting. While VoiceOver is running,
//    `button_window_` stays ordered in and auto-hide is paused so the button
//    remains reachable in the accessibility tree.
class PrivacyOverlayMac : public DisconnectWindowBase {
 public:
  // Returns active display frames in Cocoa global screen coordinates, with
  // index 0 guaranteed to be the primary (menu-bar) display (matching
  // `NSScreen.screens`).
  using ScreenFramesProvider = base::RepeatingCallback<std::vector<NSRect>()>;
  using CaptureExclusionApplier =
      base::RepeatingCallback<bool(NSWindow*, NSSize)>;
  using MouseLocationProvider = base::RepeatingCallback<NSPoint()>;
  using VoiceOverStatusProvider = base::RepeatingCallback<bool()>;
  using AccessibilityAnnouncementObserver =
      base::RepeatingCallback<void(NSString*)>;
  using AccessibilityLayoutChangedObserver = base::RepeatingClosure;
  // Posts a copy of a remote-injected pointer event so WindowServer routes it
  // to the window beneath the click-through Disconnect button.
  using RemotePointerEventReposter = base::RepeatingCallback<void(CGEventRef)>;

  explicit PrivacyOverlayMac(
      std::unique_ptr<LocalInputMonitor> local_input_monitor);

  PrivacyOverlayMac(const PrivacyOverlayMac&) = delete;
  PrivacyOverlayMac& operator=(const PrivacyOverlayMac&) = delete;

  ~PrivacyOverlayMac() override;

  // `HostWindow` implementation.
  void Start(const base::WeakPtr<ClientSessionControl>& client_session_control)
      override;

  // Notification handlers invoked by `PrivacyOverlayNotificationObserver`.
  void OnScreenParametersChanged();
  void OnButtonWindowDidMove();
  void OnAccessibilityDisplayOptionsChanged();

  // Invoked when VoiceOver starts or stops. While VoiceOver is running, the
  // Disconnect button stays ordered in (so it remains in the accessibility
  // tree) and auto-hide is paused.
  void OnVoiceOverStatusChanged();

  static base::AutoReset<ScreenFramesProvider>
  SetScreenFramesProviderForTesting(ScreenFramesProvider provider);

  static base::AutoReset<CaptureExclusionApplier>
  SetCaptureExclusionApplierForTesting(CaptureExclusionApplier applier);

  static base::AutoReset<MouseLocationProvider>
  SetMouseLocationProviderForTesting(MouseLocationProvider provider);

  static base::AutoReset<VoiceOverStatusProvider>
  SetVoiceOverStatusProviderForTesting(VoiceOverStatusProvider provider);

  static base::AutoReset<AccessibilityAnnouncementObserver>
  SetAccessibilityAnnouncementObserverForTesting(
      AccessibilityAnnouncementObserver observer);

  static base::AutoReset<AccessibilityLayoutChangedObserver>
  SetAccessibilityLayoutChangedObserverForTesting(
      AccessibilityLayoutChangedObserver observer);

  // Injects a local KVO target (in place of `NSWorkspace.sharedWorkspace`) for
  // observing the `voiceOverEnabled` key path in tests.
  static base::ScopedClosureRunner SetVoiceOverObservationTargetForTesting(
      NSObject* target);

  static base::AutoReset<RemotePointerEventReposter>
  SetRemotePointerEventReposterForTesting(RemotePointerEventReposter reposter);

  // Injects a hermetic `NSUserDefaults` suite (in place of
  // `com.apple.universalaccess`) and optional per-app `bundle_id` for testing
  // `FontSizeCategory` preference parsing.
  static base::ScopedClosureRunner SetUniversalAccessDefaultsForTesting(
      NSUserDefaults* defaults,
      NSString* bundle_id);

  static CGFloat TextScaleFactorForCategoryNameForTesting(NSString* category);

  static bool IsRemoteInjectedEventForTesting(NSEvent* event);

  NSArray<PrivacyOverlayBackdropWindow*>* backdrop_windows_for_testing() const {
    return backdrop_windows_;
  }

  bool UpdateBackdropsForTesting() { return UpdateBackdrops(); }

  PrivacyOverlayButtonWindow* button_window_for_testing() const {
    return button_window_;
  }

  bool is_button_hidden_for_testing() const { return is_button_hidden_; }

  bool is_click_targeting_restore_timer_running_for_testing() const {
    return click_targeting_restore_timer_.IsRunning();
  }

  bool is_reposition_settle_timer_running_for_testing() const {
    return reposition_settle_timer_.IsRunning();
  }

  bool is_rtl_for_testing() const { return is_rtl_; }

  void ActivateDisconnectButtonForTesting(NSPoint cocoa_screen_point) {
    ActivateDisconnectButton(cocoa_screen_point);
  }

 private:
  // Initializes localized strings, per-display backdrop windows, and the
  // floating Disconnect button window.
  bool BeginOverlay();

  // Closes and releases all overlay windows, stops the auto-hide timer, and
  // stops input monitoring.
  void EndOverlay();

  // Creates or updates one `PrivacyOverlayBackdropWindow` per active
  // `NSScreen`.
  bool UpdateBackdrops();

  // Sizes `button_window_` for `cached_text_scale_` (clamped to the target
  // display width, wrapping the title when clamped, and to the display height),
  // positions it horizontally centered and vertically below the wrapped sharing
  // message (when vertical screen space permits) in a single `setFrame:` call,
  // and updates best-effort WindowServer capture exclusion across size growth
  // (or refreshes it unconditionally when `force_capture_exclusion_refresh` is
  // true).
  void PositionDisconnectButton(const std::vector<NSRect>& screen_frames,
                                NSPoint cocoa_screen_point,
                                bool force_capture_exclusion_refresh);

  // Queries active screen frames and activates `button_window_` on the display
  // containing or nearest to `cocoa_screen_point` (in Cocoa screen coords).
  void ActivateDisconnectButton(NSPoint cocoa_screen_point);

  // Queries active screen frames once, converts `quartz_point` to Cocoa screen
  // coordinates, and activates `button_window_` on that display. Returns true
  // if `button_window_` was positioned/shown and a layout-changed notification
  // was posted.
  bool ActivateDisconnectButtonForQuartzPoint(
      const webrtc::DesktopVector& quartz_point);

  // Shows and enables click-targeting on `button_window_` on the display in
  // `screen_frames` containing or nearest to `cocoa_screen_point`, and
  // starts/resets `auto_hide_timer_` when `auto_hide_enabled_` is true and
  // VoiceOver is not running. Returns true if `button_window_` was
  // positioned/shown and a layout-changed notification was posted.
  bool ActivateDisconnectButtonWithFrames(
      const std::vector<NSRect>& screen_frames,
      NSPoint cocoa_screen_point);

  // Orders `button_window_` out (`orderOut:`) and marks it transparent and
  // click-through (`ignoresMouseEvents = YES`) when `auto_hide_timer_` expires.
  void DeactivateDisconnectButton();

  // Permanently reveals the Disconnect button if local input monitoring is
  // unavailable or encounters an error.
  void StopAutoHideBehavior();

  // Called when a local mouse event is observed by `local_input_monitor_`.
  // `position` is in Quartz global display coordinates (`(0, 0)` at top-left
  // of the primary screen).
  void OnLocalMouseEvent(const webrtc::DesktopVector& position,
                         ui::EventType type);

  // Called when a local keyboard event is observed by `local_input_monitor_`.
  void OnLocalKeyPressed(uint32_t usb_keycode);

  // Invoked when the local user clicks the Disconnect button. Hides the button
  // and disconnects the session; the backdrops stay up until session teardown
  // destroys `this`.
  void OnDisconnectButtonClicked();

  // Invoked by `button_window_` when a remote-injected button, drag, or scroll
  // event reaches it. Drops the event without mutating window state or
  // re-posting if the overlay is ending or awaiting session teardown; otherwise
  // marks the button click-through, orders it out when auto-hiding without
  // VoiceOver (or hides it visually with `alphaValue = 0` and arms
  // `click_targeting_restore_timer_` when auto-hide is disabled or VoiceOver is
  // running), and synchronously re-posts `event_copy` (when non-null).
  void OnRemotePointerPassThrough(
      base::apple::ScopedCFTypeRef<CGEventRef> event_copy);

  // Restores click targeting (`ignoresMouseEvents = NO`) and visibility
  // (`alphaValue = 1.0`) on an ordered-in `button_window_` after a remote
  // pointer pass-through, and stops `click_targeting_restore_timer_`.
  void RestoreButtonClickTargeting();

  // Resets consecutive reposition attempts after `kRepositionSettleDelay`
  // elapses with `button_window_` remaining at its expected origin.
  void OnRepositionSettled();

  // Monitors local hardware mouse and keyboard input to wake the Disconnect
  // button on demand.
  std::unique_ptr<LocalInputMonitor> local_input_monitor_;

  // Re-entrancy guard preventing `EndOverlay()` from running twice.
  bool is_ending_ = false;

  // True while the Disconnect button should auto-hide after
  // `kAutoHideTimeout`. Set to false by `StopAutoHideBehavior()` if
  // `local_input_monitor_` is unavailable or reports an error.
  bool auto_hide_enabled_ = true;

  // Guard suppressing nested `NSWindowDidMoveNotification` re-entrancy in
  // `OnButtonWindowDidMove()` during `setFrameOrigin:` snap-backs.
  bool is_repositioning_button_ = false;

  // True when `button_window_` is ordered out in its idle state.
  bool is_button_hidden_ = true;

  // True while VoiceOver is running. Sampled in `BeginOverlay()` and updated by
  // `OnVoiceOverStatusChanged()`. While true, `auto_hide_timer_` is not armed.
  bool voice_over_running_ = false;

  // True if the localized message or process UI language uses a right-to-left
  // (RTL) reading layout.
  bool is_rtl_ = false;

  // Cached OS Accessibility text scale factor read in `BeginOverlay()` so
  // backdrop drawing, hit rects, button sizing, and button placement share one
  // consistent snapshot without per-paint `cfprefsd` queries.
  CGFloat cached_text_scale_ = 1.0;

  // Timer that returns the Disconnect button to its hidden click-through state
  // after `kAutoHideTimeout` of local input inactivity.
  base::OneShotTimer auto_hide_timer_;

  // Restores visibility and click targeting on an ordered-in `button_window_`
  // after a bounded delay from the first remote pointer pass-through (not
  // extended by subsequent pass-throughs). Used when `auto_hide_enabled_` is
  // false or `voice_over_running_` is true.
  base::OneShotTimer click_targeting_restore_timer_;

  // Delays resetting `consecutive_reposition_attempts_` after a snap-back lands
  // so out-of-process window managers reacting asynchronously over AX / Mach
  // IPC still trip `kMaxRepositionAttempts`.
  base::OneShotTimer reposition_settle_timer_;

  // Last observed local cursor position in Quartz global display coordinates.
  webrtc::DesktopVector mouse_position_;

  // Screen frame (in Cocoa global coordinates) on which `button_window_` was
  // most recently positioned, used to avoid redundant text layout and
  // displacement-counter resets when pointer events stay on the same display.
  std::optional<NSRect> active_button_screen_frame_;

  // Localized strings and icon displayed on the overlay windows.
  NSString* __strong product_name_text_;
  NSString* __strong sharing_with_text_;
  NSString* __strong button_text_;
  NSImage* __strong icon_image_;

  // Topmost click-through backdrop windows, one per active `NSScreen`.
  NSMutableArray<PrivacyOverlayBackdropWindow*>* __strong backdrop_windows_;

  // Floating Disconnect button window at `NSScreenSaverWindowLevel + 1`.
  PrivacyOverlayButtonWindow* __strong button_window_;

  // Observer for display configuration, window movement, and accessibility
  // contrast notifications.
  PrivacyOverlayNotificationObserver* __strong notification_observer_;

  base::WeakPtrFactory<PrivacyOverlayMac> weak_factory_{this};
};

// Bounding rectangles of `PrivacyOverlayBackdropView`'s stacked elements in the
// view's flipped coordinate system (`y = 0` at top).
struct BackdropContentLayout {
  NSRect icon_rect = NSZeroRect;
  NSRect title_rect = NSZeroRect;
  NSRect sharing_rect = NSZeroRect;
};

}  // namespace remoting

// Custom `NSView` that renders the branded Google Blue (or High Contrast)
// privacy curtain with centered icon, localized product title, and localized
// sharing message.
@interface PrivacyOverlayBackdropView : NSView

@property(nonatomic, copy) NSString* titleText;
@property(nonatomic, copy) NSString* sharingText;
@property(nonatomic, strong) NSImage* iconImage;
@property(nonatomic, assign) BOOL isRTL;
@property(nonatomic, assign) CGFloat textScale;

- (void)setHighContrastOverrideForTesting:(std::optional<bool>)highContrast;

// Computes the bounding rectangles of the centered icon, wrapped `titleText`,
// and wrapped `sharingText` in the view's flipped coordinate system (`y = 0` at
// top) for `bounds`.
- (remoting::BackdropContentLayout)contentLayoutForBounds:(NSRect)bounds;

@end

// Borderless, click-through, capture-excluded `NSWindow` covering a single
// display frame.
@interface PrivacyOverlayBackdropWindow : NSWindow

- (instancetype)initWithScreenFrame:(NSRect)screenFrame
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithContentRect:(NSRect)contentRect
                          styleMask:(NSWindowStyleMask)style
                            backing:(NSBackingStoreType)backingStoreType
                              defer:(BOOL)flag NS_UNAVAILABLE;

@end

// Custom `NSView` that draws the rounded background and contrasting border of
// the floating Disconnect button window.
@interface PrivacyOverlayButtonView : NSView

- (void)setHighContrastOverrideForTesting:(std::optional<bool>)highContrast;

@end

// Floating, non-activating (`NSWindowStyleMaskNonactivatingPanel`),
// capture-excluded `NSPanel` hosting the "Stop Sharing" button above the
// backdrop windows.
@interface PrivacyOverlayButtonWindow : NSPanel

@property(nonatomic, strong, readonly) NSButton* disconnectButton;
@property(nonatomic, strong, readonly) PrivacyOverlayButtonView* buttonView;

- (instancetype)initWithTitle:(NSString*)buttonTitle
                   windowTitle:(NSString*)windowTitle
                         isRTL:(BOOL)isRTL
                     textScale:(CGFloat)textScale
                  onDisconnect:(base::RepeatingClosure)onDisconnect
    onRemotePointerPassThrough:(base::RepeatingCallback<void(
                                    base::apple::ScopedCFTypeRef<CGEventRef>)>)
                                   onRemotePointerPassThrough
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithContentRect:(NSRect)contentRect
                          styleMask:(NSWindowStyleMask)style
                            backing:(NSBackingStoreType)backingStoreType
                              defer:(BOOL)flag NS_UNAVAILABLE;

// Updates `_disconnectButton`'s font when `textScale` changes and computes the
// window size needed to fit the button. When the natural width exceeds
// `maxWindowWidth` (if > 0), the window is clamped to it and the button title
// wraps onto additional lines, growing the height. The height is then clamped
// to `maxWindowHeight` (if > 0).
- (NSSize)updateFontAndComputeWindowSizeForTextScale:(CGFloat)textScale
                                      maxWindowWidth:(CGFloat)maxWindowWidth
                                     maxWindowHeight:(CGFloat)maxWindowHeight;

// Applies `targetFrame` (origin and size) in a single `setFrame:` call and,
// when `applyCaptureExclusion` is YES, expands best-effort capture exclusion
// to the union size before growing and tightens/refreshes it afterward
// (always refreshing when `forceCaptureExclusionRefresh` is YES). Returns NO
// only if `targetFrame` or button subviews are invalid.
- (BOOL)applyWindowFrame:(NSRect)targetFrame
           applyCaptureExclusion:(BOOL)applyCaptureExclusion
    forceCaptureExclusionRefresh:(BOOL)forceCaptureExclusionRefresh;

@end

#endif  // REMOTING_HOST_PRIVACY_OVERLAY_MAC_H_
