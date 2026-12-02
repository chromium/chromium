// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_TOOLBAR_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_TOOLBAR_BUTTON_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/extensions/extensions_toolbar_view_model.h"
#include "chrome/browser/ui/views/toolbar/toolbar_chip_button.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;
class ExtensionsToolbarDesktop;
class ExtensionsMenuCoordinator;

// Button in the toolbar that provides access to the corresponding extensions
// menu.
class ExtensionsToolbarButton : public ToolbarChipButton,
                                public views::WidgetObserver {
  METADATA_HEADER(ExtensionsToolbarButton, ToolbarChipButton)

 public:
  ExtensionsToolbarButton(BrowserWindowInterface* browser,
                          ExtensionsToolbarDesktop* extensions_container,
                          ExtensionsMenuCoordinator* coordinator);
  ExtensionsToolbarButton(const ExtensionsToolbarButton&) = delete;
  ExtensionsToolbarButton& operator=(const ExtensionsToolbarButton&) = delete;
  ~ExtensionsToolbarButton() override;

  // Toggle the Extensions menu. If the ExtensionsToolbarDesktop is in
  // kAutoHide mode and hidden this will cause it to show.
  void ToggleExtensionsMenu();

  bool GetExtensionsMenuShowing() const;

  void UpdateState(
      ExtensionsToolbarViewModel::ExtensionsToolbarButtonState state);

  ExtensionsToolbarViewModel::ExtensionsToolbarButtonState button_state()
      const {
    return button_state_;
  }

  // ToolbarButton:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  gfx::Size GetMinimumSize() const override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

  void UpdateCachedTooltipText(
      ExtensionsToolbarViewModel::ExtensionsToolbarButtonState state);

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

 private:
  int GetIconSize() const override;

  ExtensionsToolbarViewModel::ExtensionsToolbarButtonState button_state_ =
      ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::kDefault;

  // A lock to keep the button pressed when a popup is visible.
  std::unique_ptr<views::MenuButtonController::PressedLock> pressed_lock_;

  const raw_ptr<BrowserWindowInterface> browser_;
  raw_ptr<views::MenuButtonController> menu_button_controller_;
  const raw_ptr<ExtensionsToolbarDesktop> extensions_toolbar_;
  // This can be nullptr before `kExtensionsMenuAccessControl` feature is fully
  // rolled out.
  // TODO(crbug.com/40811196): Remove this disclaimer once feature is rolled
  // out.
  const raw_ptr<ExtensionsMenuCoordinator> extensions_menu_coordinator_;

  // The button's menu widget.
  base::WeakPtr<views::Widget> extensions_menu_widget_;

  // Observation over the menu widget.
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      extension_menu_observation_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_TOOLBAR_BUTTON_H_
