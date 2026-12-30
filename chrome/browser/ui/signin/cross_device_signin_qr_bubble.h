// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_CROSS_DEVICE_SIGNIN_QR_BUBBLE_H_
#define CHROME_BROWSER_UI_SIGNIN_CROSS_DEVICE_SIGNIN_QR_BUBBLE_H_

#include <memory>

#include "base/functional/callback.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "ui/base/interaction/element_identifier.h"
#include "url/gurl.h"

class BrowserWindowInterface;

namespace views {
class Widget;
}  // namespace views

DECLARE_ELEMENT_IDENTIFIER_VALUE(kCrossDeviceSigninQrBubbleWebViewElementId);

// Owns one cross-device sign-in QR code bubble: its anchor resolution (the
// avatar button for standard entry points, or an omnibox page action for
// post-save promos), its widget, and any omnibox anchor cleanup deferred by a
// focus-loss close until the widget is destroyed.
//
// Destroying the handle closes the bubble with `ClosedReason::kUnspecified` (or
// cancels its pending anchor resolution, running `closing_callback`) and
// synchronously flushes any deferred anchor cleanup, so a replacement bubble
// opened in the same task keeps its own anchor state.
//
// Implemented in
// chrome/browser/ui/views/profiles/cross_device_signin_qr_bubble_views.cc
class CrossDeviceSigninQrBubbleHandle {
 public:
  // Resolves the anchor for `entry_point` in `browser` and shows the bubble
  // for `qr_code_url` once the WebUI has loaded. If the anchor resolves to
  // nothing (e.g. in a popup window without a toolbar), the bubble floats
  // centered on `browser`'s window. `browser` must be non-null and outlive the
  // returned handle.
  //
  // `closing_callback` runs when the bubble closes for any reason (including
  // failing to show), and may run synchronously before `Show()` returns.
  // `explicit_dismissal_callback` runs only if the user explicitly dismisses
  // the bubble (close button or Escape key).
  //
  // Returns nullptr if showing the bubble failed synchronously (after running
  // `closing_callback`).
  [[nodiscard]] static std::unique_ptr<CrossDeviceSigninQrBubbleHandle> Show(
      BrowserWindowInterface* browser,
      GURL qr_code_url,
      base::OnceClosure closing_callback,
      CrossDeviceSigninPromoEntryPoint entry_point,
      base::OnceClosure explicit_dismissal_callback);

  CrossDeviceSigninQrBubbleHandle(const CrossDeviceSigninQrBubbleHandle&) =
      delete;
  CrossDeviceSigninQrBubbleHandle& operator=(
      const CrossDeviceSigninQrBubbleHandle&) = delete;

  virtual ~CrossDeviceSigninQrBubbleHandle();

  // Returns whether this handle is still resolving its anchor or owns an open
  // (not yet closing) bubble widget.
  virtual bool IsShowingOrPending() const = 0;

  // Returns whether `widget` is this handle's open (not yet closing) bubble
  // widget.
  virtual bool IsShowingWidget(const views::Widget* widget) const = 0;

  // Returns whether this handle's bubble widget is visible and hovered by the
  // mouse.
  virtual bool IsMouseHovered() const = 0;

 protected:
  CrossDeviceSigninQrBubbleHandle() = default;
};

#endif  // CHROME_BROWSER_UI_SIGNIN_CROSS_DEVICE_SIGNIN_QR_BUBBLE_H_
