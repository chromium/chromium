// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/voice/overflow_menu_button.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/voice/overflow_menu_model_adapter.h"
#include "ui/base/menu_source_utils.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/widget/widget.h"

namespace voice {

struct OverflowMenuButton::ActiveMenu {
  explicit ActiveMenu(ui::MenuModel& model) : adapter(model) {}

  OverflowMenuModelAdapter adapter;
  // Destroyed before `adapter`, which the menu uses.
  std::unique_ptr<views::MenuRunner> runner;
};

OverflowMenuButton::OverflowMenuButton(
    std::unique_ptr<ui::MenuModel> model,
    const std::u16string& accessible_name,
    views::MenuAnchorPosition anchor_position)
    : anchor_position_(anchor_position), model_(std::move(model)) {
  CHECK(model_);
  views::ConfigureVectorImageButton(this);
  views::SetImageFromVectorIconWithColor(
      this,
      features::IsRoundedIconsEnabled() ? kMoreVertIcon
                                        : kBrowserToolsChromeRefreshOldIcon,
      ChromeLayoutProvider::Get()->GetDistanceMetric(
          DISTANCE_TOAST_BUBBLE_ICON_SIZE),
      views::IconColors(ui::kColorSysOnSurface, ui::kColorIconDisabled));
  views::InstallCircleHighlightPathGenerator(this);

  auto menu_button_controller = std::make_unique<views::MenuButtonController>(
      this,
      base::BindRepeating(&OverflowMenuButton::ShowMenu,
                          base::Unretained(this)),
      std::make_unique<views::Button::DefaultButtonControllerDelegate>(this));
  menu_button_controller_ = menu_button_controller.get();
  SetButtonController(std::move(menu_button_controller));

  SetTooltipText(accessible_name);
}

OverflowMenuButton::~OverflowMenuButton() = default;

void OverflowMenuButton::AddedToWidget() {
  // Observing the widget before any menu's views::MenuController does lets
  // OnWidgetDestroying() close the menu first, so a command picked during
  // Mac's closing animation can't run mid-teardown.
  widget_observation_.Observe(GetWidget());
}

void OverflowMenuButton::RemovedFromWidget() {
  widget_observation_.Reset();
  active_menu_.reset();
}

void OverflowMenuButton::OnWidgetDestroying(views::Widget* widget) {
  widget_observation_.Reset();
  active_menu_.reset();
}

void OverflowMenuButton::ShowMenu(const ui::Event& event) {
  if (active_menu_ && active_menu_->runner->IsRunning()) {
    return;
  }
  active_menu_.reset();
  active_menu_ = std::make_unique<ActiveMenu>(*model_);
  active_menu_->runner = std::make_unique<views::MenuRunner>(
      active_menu_->adapter.CreateMenu(), views::MenuRunner::NO_FLAGS);
  active_menu_->runner->RunMenuAt(GetWidget(), menu_button_controller_,
                                  GetAnchorBoundsInScreen(), anchor_position_,
                                  ui::GetMenuSourceTypeForEvent(event));
}

BEGIN_METADATA(OverflowMenuButton)
END_METADATA

}  // namespace voice
