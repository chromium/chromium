// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extensions_menu_dismissal_tracker.h"

#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"

ExtensionsMenuDismissalTracker::ExtensionsMenuDismissalTracker(
    BrowserWindowInterface* browser)
    : browser_(browser) {}

ExtensionsMenuDismissalTracker::~ExtensionsMenuDismissalTracker() = default;

void ExtensionsMenuDismissalTracker::Observe(views::Widget* widget) {
  Reset();
  if (!widget) {
    return;
  }

  was_extension_side_panel_showing_ = IsExtensionSidePanelShowing();
  if (SidePanelUI* const side_panel_ui =
          browser_ ? SidePanelUI::From(browser_) : nullptr) {
    side_panel_shown_subscription_ = side_panel_ui->RegisterSidePanelShown(
        base::BindRepeating(&ExtensionsMenuDismissalTracker::OnSidePanelShown,
                            base::Unretained(this)));
  }
  widget_observation_.Observe(widget);
}

void ExtensionsMenuDismissalTracker::Reset() {
  widget_observation_.Reset();
  side_panel_shown_subscription_ = {};
  was_extension_side_panel_showing_ = false;
  extension_side_panel_opened_ = false;
}

void ExtensionsMenuDismissalTracker::OnWidgetDestroying(views::Widget* widget) {
  // Opening an extension's side panel from the menu steals focus to the side
  // panel (where the user can click the side panel pin button to complete
  // `PinExtensionJourney`); do not count that `kLostFocus` transition as a
  // menu dismissal.
  const bool transitioned_to_extension_side_panel =
      extension_side_panel_opened_ ||
      (!was_extension_side_panel_showing_ && IsExtensionSidePanelShowing());
  const views::Widget::ClosedReason reason = widget->closed_reason();
  Reset();

  const bool user_dismissed =
      reason == views::Widget::ClosedReason::kEscKeyPressed ||
      reason == views::Widget::ClosedReason::kCloseButtonClicked ||
      reason == views::Widget::ClosedReason::kCancelButtonClicked ||
      (reason == views::Widget::ClosedReason::kLostFocus &&
       !transitioned_to_extension_side_panel);
  if (!user_dismissed || !browser_ ||
      (widget->parent() && widget->parent()->IsClosed())) {
    return;
  }

  // Emit on `kBrowserViewElementId` so dismissals are recorded across both
  // Views and WebUI toolbars as well as `DisplayMode::kAutoHide` PWA windows
  // where the toolbar button hides on menu close.
  if (auto* browser_elements = BrowserElements::From(browser_)) {
    browser_elements->NotifyEvent(kBrowserViewElementId,
                                  kExtensionsMenuDismissedEventId);
  }
}

bool ExtensionsMenuDismissalTracker::IsExtensionSidePanelShowing() const {
  const SidePanelUI* const side_panel_ui =
      browser_ ? SidePanelUI::From(browser_) : nullptr;
  return side_panel_ui &&
         side_panel_ui->GetCurrentEntryId() == SidePanelEntryId::kExtension;
}

void ExtensionsMenuDismissalTracker::OnSidePanelShown() {
  if (IsExtensionSidePanelShowing()) {
    extension_side_panel_opened_ = true;
  }
}
