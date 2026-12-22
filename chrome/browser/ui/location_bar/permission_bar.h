// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_LOCATION_BAR_PERMISSION_BAR_H_
#define CHROME_BROWSER_UI_LOCATION_BAR_PERMISSION_BAR_H_

#include <optional>
#include <string>

#include "ui/base/interaction/element_identifier.h"

class ChipController;
class PageInfoBubbleSpecification;
class PermissionDashboardController;

namespace bubble_anchor_util {
struct AnchorConfiguration;
}

namespace content {
class WebContents;
}

namespace ui {
class TrackedElement;
}  // namespace ui

namespace views {
class BubbleAnchor;
}  // namespace views

// The PermissionBar class is a virtual interface, defining access to a UI
// surface's permission chips, indicators, and anchored permission or Page Info
// bubbles. This class exists so that shared permission components can talk to
// both the main LocationBar and non-tab surfaces without depending on omnibox
// or browser-window APIs.
class PermissionBar {
 public:
  PermissionBar(const PermissionBar&) = delete;
  PermissionBar& operator=(const PermissionBar&) = delete;

  // Updates the state of the images showing the content settings status.
  virtual void UpdateContentSettingsIcons() = 0;

  // Returns the `WebContents` associated with this permission bar.
  virtual content::WebContents* GetWebContents() = 0;

  // If chip is visible in this PermissionBar, return a bubble anchor config
  // that can be used to anchor to the chip.
  virtual std::optional<bubble_anchor_util::AnchorConfiguration>
  GetChipAnchor() = 0;

  // Controls the permission chip in this bar.
  virtual ChipController* GetChipController() = 0;

  // Announces an alert for accessibility screen readers.
  virtual void AnnounceAlert(const std::u16string& announcement) = 0;

  // Called when anything affecting the bar's layout or contents changes
  // (such as permission chip/dashboard state, or edit/hint state in an
  // address bar).
  virtual void OnChanged() = 0;

  // Warning: this may be null if the permission bar is not visible.
  // Gets an anchor for the entire permission bar.
  virtual ui::TrackedElement* GetAnchorOrNull() = 0;

  // Returns true if the permission bar finished initializing --- it's linked to
  // the UI and has the subobjects all created.
  virtual bool IsInitialized() const = 0;

  // True if the permission bar is drawn on screen, checking both this bar and
  // its parent UI elements.
  virtual bool IsDrawn() const = 0;

  // Tells whatever UI system is used that it should recompute sizes of things.
  virtual void InvalidateLayout() = 0;

  // Controls the permission dashboard in this bar.
  virtual PermissionDashboardController* GetPermissionDashboardController();

  // Returns whether accessibility alerts sent through `AnnounceAlert()` have a
  // live accessible surface that can deliver them. Returns false on stub or
  // unmounted surfaces so callers do not mark one-shot announcements as sent
  // when the alert would be dropped.
  virtual bool CanAnnounceAlert() const;

  // Returns whether screen reader announcements for permission indicators in
  // this permission bar should append the "Change this setting in the address
  // bar." hint (`IDS_A11Y_OMNIBOX_CHIP_HINT`). Defaults to false; address bars
  // override this to true.
  virtual bool ShouldAnnounceAddressBarHint() const;

  // Called to notify the bar whether a permission prompt is currently showing.
  virtual void SetPermissionPromptShowing(bool showing);

  // Returns true if a permission prompt chip is currently visible in this
  // permission bar.
  virtual bool IsPermissionPromptChipVisible() const;

  // Returns the `ElementContext` used to look up tracked elements in this bar.
  virtual ui::ElementContext GetElementContext() const;

  // Allows custom surfaces to customize Page Info bubble specs (such as UMA
  // surface attribution) opened from permission chips.
  virtual void ConfigurePageInfoBubbleSpecification(
      PageInfoBubbleSpecification& specification);

  // True if the window this permission bar is in is in a full-screen mode.
  // Defaults to false.
  virtual bool IsFullscreen() const;

  // Returns true if the user is typing in an omnibox associated with this bar.
  // Defaults to false.
  virtual bool IsUserInputInProgress() const;

  // Returns whether this bar may open a permission prompt bubble. Defaults to
  // false.
  virtual bool CanShowPermissionPromptBubble();

  // Returns a fallback bubble anchor when no chip or bar element is tracked
  // yet, or a null anchor to fail closed. Defaults to a null anchor.
  virtual views::BubbleAnchor GetFallbackBubbleAnchor();

  // Returns whether permission requests without a user gesture should still use
  // a request chip. Defaults to false.
  virtual bool ShouldAllowChipWithoutUserGesture() const;

  // Returns whether permission prompts should be suppressed while a tab overlay
  // is showing on the active tab. Defaults to true.
  virtual bool ShouldSuppressPromptsForTabOverlay() const;

 protected:
  PermissionBar() = default;
  virtual ~PermissionBar();
};

#endif  // CHROME_BROWSER_UI_LOCATION_BAR_PERMISSION_BAR_H_
