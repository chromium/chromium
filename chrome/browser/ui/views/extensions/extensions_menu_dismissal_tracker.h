// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_DISMISSAL_TRACKER_H_
#define CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_DISMISSAL_TRACKER_H_

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;

// Tracks an open Extensions menu widget and emits
// `kExtensionsMenuDismissedEventId` on `kBrowserViewElementId` when the user
// dismisses the menu without opening an extension's side panel.
class ExtensionsMenuDismissalTracker : public views::WidgetObserver {
 public:
  explicit ExtensionsMenuDismissalTracker(BrowserWindowInterface* browser);
  ExtensionsMenuDismissalTracker(const ExtensionsMenuDismissalTracker&) =
      delete;
  ExtensionsMenuDismissalTracker& operator=(
      const ExtensionsMenuDismissalTracker&) = delete;
  ~ExtensionsMenuDismissalTracker() override;

  // Starts observing `widget` for user-initiated dismissal. Replaces any prior
  // widget observation.
  void Observe(views::Widget* widget);

  // Stops observing the current menu widget without emitting a dismissal event.
  void Reset();

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

 private:
  bool IsExtensionSidePanelShowing() const;
  void OnSidePanelShown();

  const raw_ptr<BrowserWindowInterface> browser_;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  base::CallbackListSubscription side_panel_shown_subscription_;
  bool was_extension_side_panel_showing_ = false;
  bool extension_side_panel_opened_ = false;
};

#endif  // CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_DISMISSAL_TRACKER_H_
