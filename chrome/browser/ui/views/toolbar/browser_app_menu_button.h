// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TOOLBAR_BROWSER_APP_MENU_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_TOOLBAR_BROWSER_APP_MENU_BUTTON_H_

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/toolbar/app_menu_icon_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/views/frame/app_menu_button.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

class ToolbarView;

// The app menu button in the main browser window (as opposed to web app
// windows, which is implemented in WebAppMenuButton).
class BrowserAppMenuButton : public AppMenuButton {
  METADATA_HEADER(BrowserAppMenuButton, AppMenuButton)

 public:
  explicit BrowserAppMenuButton(ToolbarView* toolbar_view);
  BrowserAppMenuButton(const BrowserAppMenuButton&) = delete;
  BrowserAppMenuButton& operator=(const BrowserAppMenuButton&) = delete;
  ~BrowserAppMenuButton() override;

  // Returns true if a text is set and is visible.
  bool IsLabelPresentAndVisible() const;

  // AppMenuControl:
  void ShowMenuWithFlags(int run_types) override;

  void UpdateThemeBasedState();

  // Updates the inkdrop highlight and ripple properties depending on whether
  // the chip is expanded.
  void UpdateInkdrop();

  // AppMenuButton:
  void SetTypeAndSeverity(
      AppMenuIconController::TypeAndSeverity type_and_severity) override;
  void OnMenuClosed() override;
  void OnThemeChanged() override;
  // Updates the presentation according to |severity_| and the theme provider.
  void UpdateIcon() override;

  // ToolbarButton:
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

  // Need to override to implement the Expand and Collapse actions.
  bool HandleAccessibleAction(const ui::AXActionData& action_data) override;

  // views::View:
  gfx::Size GetMinimumSize() const override;

 private:
  void OnTouchUiChanged();

  void ButtonPressed(const ui::Event& event);

  void UpdateTextAndHighlightColor();

  bool ShouldPaintBorder() const override;
  std::optional<SkColor> GetHighlightTextColor() const override;
  std::optional<SkColor> GetHighlightColor() const;

  SkColor GetForegroundColor(ButtonState state) const override;

  // Sets the padding values depending on whether label is visible.
  void UpdateLayoutInsets();

  AppMenuIconController::TypeAndSeverity type_and_severity_{
      AppMenuIconController::IconType::kNone,
      AppMenuIconController::Severity::kNone};

  // Our owning toolbar view.
  const raw_ptr<ToolbarView> toolbar_view_;

  base::CallbackListSubscription subscription_ =
      ui::TouchUiController::Get()->RegisterCallback(
          base::BindRepeating(&BrowserAppMenuButton::OnTouchUiChanged,
                              base::Unretained(this)));
};

#endif  // CHROME_BROWSER_UI_VIEWS_TOOLBAR_BROWSER_APP_MENU_BUTTON_H_
