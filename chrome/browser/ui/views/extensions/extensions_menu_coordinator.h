// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_COORDINATOR_H_
#define CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_COORDINATOR_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_dismissal_tracker.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_tracker.h"

class BrowserWindowInterface;
class ExtensionsMenuDelegateDesktop;
class ExtensionsContainerViews;

namespace views {
class BubbleDialogDelegate;
class Widget;
}  // namespace views

// Handles the lifetime and showing/hidden state of the extensions menu bubble.
class ExtensionsMenuCoordinator : public views::ViewObserver {
 public:
  ExtensionsMenuCoordinator(BrowserWindowInterface* browser,
                            ExtensionsContainer* extensions_container);
  ExtensionsMenuCoordinator(const ExtensionsMenuCoordinator&) = delete;
  const ExtensionsMenuCoordinator& operator=(const ExtensionsMenuCoordinator&) =
      delete;
  ~ExtensionsMenuCoordinator() override;

  // Displays the extensions menu under `anchor`. If `on_back_button_clicked`
  // is non-null, renders a back button in the main page header;
  // `ExtensionsMenuDelegateDesktop` closes the bubble before invoking it.
  void Show(views::BubbleAnchor anchor,
            ExtensionsContainerViews* extensions_container_views,
            base::RepeatingClosure on_back_button_clicked = {});

  // Hides the currently-showing extensions menu, if it exists.
  void Hide();

  // Returns true if the extensions menu is showing.
  bool IsShowing() const;

  // Returns the currently-showing extensions menu widget, if it exists.
  views::Widget* GetExtensionsMenuWidget();

  // Accessors used by tests:
  ExtensionsMenuDelegateDesktop* GetDelegateForTesting() {
    return menu_delegate_.get();
  }
  std::unique_ptr<views::BubbleDialogDelegate>
  CreateExtensionsMenuBubbleDialogDelegateForTesting(
      views::BubbleAnchor anchor,
      ExtensionsContainerViews* extensions_container_views);

 private:
  // Creates the bubble contents and returns its delegate. If
  // `on_back_button_clicked` is non-null, `ExtensionsMenuDelegateDesktop`
  // closes the bubble before invoking it.
  std::unique_ptr<views::BubbleDialogDelegate>
  CreateExtensionsMenuBubbleDialogDelegate(
      views::BubbleAnchor anchor,
      ExtensionsContainerViews* extensions_container_views,
      base::RepeatingClosure on_back_button_clicked = {});

  // views::ViewObserver
  void OnViewIsDeleting(views::View* observed_view) override;

  const raw_ptr<BrowserWindowInterface> browser_;
  ExtensionsMenuDismissalTracker dismissal_tracker_{browser_};
  views::ViewTracker bubble_tracker_;

  // The `ExtensionsContainer` to use. It must outlive `this`.
  raw_ref<ExtensionsContainer> extensions_container_;

  base::ScopedObservation<views::View, views::ViewObserver>
      bubble_view_observation_{this};

  // The platform delegate for the extensions menu.
  std::unique_ptr<ExtensionsMenuDelegateDesktop> menu_delegate_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_COORDINATOR_H_
