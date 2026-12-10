// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_VOICE_OVERFLOW_MENU_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_VOICE_OVERFLOW_MENU_BUTTON_H_

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/widget/widget_observer.h"

namespace ui {
class Event;
class MenuModel;
}  // namespace ui

namespace views {
class MenuButtonController;
class Widget;
}  // namespace views

namespace voice {

// A voice feature's "more options" button - three dots that open the menu of
// `model` below them.
class OverflowMenuButton : public views::ImageButton,
                           public views::WidgetObserver {
  METADATA_HEADER(OverflowMenuButton, views::ImageButton)

 public:
  OverflowMenuButton(std::unique_ptr<ui::MenuModel> model,
                     const std::u16string& accessible_name,
                     views::MenuAnchorPosition anchor_position);
  OverflowMenuButton(const OverflowMenuButton&) = delete;
  OverflowMenuButton& operator=(const OverflowMenuButton&) = delete;
  ~OverflowMenuButton() override;

 private:
  struct ActiveMenu;

  // views::ImageButton:
  void AddedToWidget() override;
  void RemovedFromWidget() override;

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

  void ShowMenu(const ui::Event& event);

  const views::MenuAnchorPosition anchor_position_;
  std::unique_ptr<ui::MenuModel> model_;
  // Destroyed before `model_`, which it uses.
  std::unique_ptr<ActiveMenu> active_menu_;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};

  // Owned by the button.
  raw_ptr<views::MenuButtonController> menu_button_controller_ = nullptr;
};

}  // namespace voice

#endif  // CHROME_BROWSER_UI_VIEWS_VOICE_OVERFLOW_MENU_BUTTON_H_
