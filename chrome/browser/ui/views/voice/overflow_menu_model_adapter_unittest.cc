// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/voice/overflow_menu_model_adapter.h"

#include <memory>

#include "build/build_config.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/menu_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_closure_animation_mac.h"
#endif

namespace voice {

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kItemElementId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCheckItemElementId);

enum Command {
  kItemCommand = 1,
  kCheckItemCommand,
};

class OverflowMenuModelAdapterTest : public ChromeViewsTestBase,
                                     public ui::SimpleMenuModel::Delegate {
 public:
  // ChromeViewsTestBase:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetContentsView(std::make_unique<views::View>());
    widget_->Show();

    model_.AddItem(kItemCommand, u"Item");
    model_.SetElementIdentifierAt(0, kItemElementId);
    model_.AddCheckItem(kCheckItemCommand, u"Check item");
    model_.SetElementIdentifierAt(1, kCheckItemElementId);
  }

  void TearDown() override {
    menu_runner_.reset();
    widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override { return checked_; }
  void ExecuteCommand(int command_id, int event_flags) override {
    if (destroy_adapter_on_execute_) {
      menu_runner_.reset();
      adapter_.reset();
    } else if (command_id == kCheckItemCommand) {
      checked_ = !checked_;
    } else {
      ++item_runs_;
    }
  }

 protected:
  void ShowMenu() {
    menu_runner_ = std::make_unique<views::MenuRunner>(
        adapter_->CreateMenu(), views::MenuRunner::NO_FLAGS);
    menu_runner_->RunMenuAt(widget_.get(), /*button_controller=*/nullptr,
                            widget_->GetWindowBoundsInScreen(),
                            views::MenuAnchorPosition::kTopLeft,
                            ui::mojom::MenuSourceType::kNone);
  }

  views::MenuItemView* GetRow(ui::ElementIdentifier id) {
    return views::ElementTrackerViews::GetInstance()
        ->GetFirstMatchingViewAs<views::MenuItemView>(
            id, views::ElementTrackerViews::GetContextForWidget(widget_.get()));
  }

  views::ToggleButton* GetSwitch(views::MenuItemView& row) {
    for (views::View* child : row.children()) {
      if (auto* toggle = views::AsViewClass<views::ToggleButton>(child)) {
        return toggle;
      }
    }
    return nullptr;
  }

  void PressKey(ui::KeyboardCode key) {
    ui::KeyEvent event(ui::EventType::kKeyPressed, key, ui::EF_NONE);
    views::MenuController::GetActiveInstance()->OnWillDispatchKeyEvent(&event);
  }

  void ClickOverSwitch(views::MenuItemView& row) {
    views::View* const toggle = GetSwitch(row);
    gfx::Point point = toggle->GetLocalBounds().CenterPoint();
    views::View::ConvertPointToTarget(
        toggle, toggle->GetWidget()->GetRootView(), &point);
    const ui::MouseEvent press(ui::EventType::kMousePressed, point, point,
                               ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                               ui::EF_LEFT_MOUSE_BUTTON);
    const ui::MouseEvent release(
        ui::EventType::kMouseReleased, point, point, ui::EventTimeForNow(),
        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    views::SubmenuView* const submenu = row.GetParentMenuItem()->GetSubmenu();
    views::MenuController* const controller =
        views::MenuController::GetActiveInstance();
    controller->OnMousePressed(submenu, press);
    controller->OnMouseReleased(submenu, release);
  }

#if BUILDFLAG(IS_MAC)
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_menu_closure_animations_;
#endif
  bool checked_ = false;
  int item_runs_ = 0;
  bool destroy_adapter_on_execute_ = false;
  ui::SimpleMenuModel model_{this};
  std::unique_ptr<OverflowMenuModelAdapter> adapter_ =
      std::make_unique<OverflowMenuModelAdapter>(model_);
  std::unique_ptr<views::Widget> widget_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
};

TEST_F(OverflowMenuModelAdapterTest, ShowsCheckItemsAsSwitches) {
  ShowMenu();

  views::MenuItemView* const item = GetRow(kItemElementId);
  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(item, nullptr);
  ASSERT_NE(row, nullptr);
  EXPECT_EQ(GetSwitch(*item), nullptr);
  ASSERT_NE(GetSwitch(*row), nullptr);
  EXPECT_FALSE(GetSwitch(*row)->GetIsOn());
  EXPECT_EQ(row->GetViewAccessibility().GetCachedRole(),
            ax::mojom::Role::kMenuItemCheckBox);
  EXPECT_EQ(row->GetViewAccessibility().GetCheckedState(),
            ax::mojom::CheckedState::kFalse);
  EXPECT_EQ(row->GetViewAccessibility().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kCheck);
}

TEST_F(OverflowMenuModelAdapterTest, SwitchShowsCheckedStateWhenShown) {
  checked_ = true;
  ShowMenu();

  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(row, nullptr);
  ASSERT_NE(GetSwitch(*row), nullptr);
  EXPECT_TRUE(GetSwitch(*row)->GetIsOn());
  EXPECT_EQ(row->GetViewAccessibility().GetCheckedState(),
            ax::mojom::CheckedState::kTrue);
  EXPECT_EQ(row->GetViewAccessibility().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kUncheck);
}

TEST_F(OverflowMenuModelAdapterTest, DisabledSwitchRowHasNoActionVerb) {
  model_.SetEnabledAt(1, false);
  ShowMenu();

  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(row, nullptr);
  ASSERT_NE(GetSwitch(*row), nullptr);
  EXPECT_EQ(GetSwitch(*row)->GetState(), views::Button::STATE_DISABLED);
  EXPECT_EQ(row->GetViewAccessibility().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kNone);
}

TEST_F(OverflowMenuModelAdapterTest, ReturnOnItemRunsCommandAndClosesMenu) {
  ShowMenu();
  PressKey(ui::VKEY_DOWN);
  PressKey(ui::VKEY_RETURN);
  views::test::WaitForMenuClosureAnimation();

  EXPECT_EQ(item_runs_, 1);
  EXPECT_FALSE(menu_runner_->IsRunning());
}

TEST_F(OverflowMenuModelAdapterTest,
       ReturnOnSwitchRowFlipsSwitchAndKeepsMenuOpen) {
  ShowMenu();
  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(row, nullptr);
  views::ToggleButton* const toggle = GetSwitch(*row);
  ASSERT_NE(toggle, nullptr);

  PressKey(ui::VKEY_UP);
  PressKey(ui::VKEY_RETURN);
  EXPECT_TRUE(checked_);
  EXPECT_TRUE(toggle->GetIsOn());
  EXPECT_EQ(row->GetViewAccessibility().GetCheckedState(),
            ax::mojom::CheckedState::kTrue);
  EXPECT_EQ(row->GetViewAccessibility().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kUncheck);
  EXPECT_TRUE(menu_runner_->IsRunning());

  PressKey(ui::VKEY_RETURN);
  EXPECT_FALSE(checked_);
  EXPECT_FALSE(toggle->GetIsOn());
  EXPECT_EQ(row->GetViewAccessibility().GetCheckedState(),
            ax::mojom::CheckedState::kFalse);
  EXPECT_EQ(row->GetViewAccessibility().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kCheck);
  EXPECT_TRUE(menu_runner_->IsRunning());
}

TEST_F(OverflowMenuModelAdapterTest, ClickOverSwitchFlipsItAndKeepsMenuOpen) {
  ShowMenu();
  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(row, nullptr);
  ASSERT_NE(GetSwitch(*row), nullptr);

  ClickOverSwitch(*row);
  EXPECT_TRUE(checked_);
  EXPECT_TRUE(GetSwitch(*row)->GetIsOn());
  EXPECT_TRUE(menu_runner_->IsRunning());
}

TEST_F(OverflowMenuModelAdapterTest, SelectedSwitchRowIsHighlighted) {
  ShowMenu();
  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(row, nullptr);

  PressKey(ui::VKEY_UP);
  EXPECT_TRUE(row->IsSelected());
  EXPECT_TRUE(row->last_paint_as_selected_for_testing());
}

TEST_F(OverflowMenuModelAdapterTest, SwitchShowsNoHoverHighlight) {
  ShowMenu();
  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(row, nullptr);
  views::ToggleButton* const toggle = GetSwitch(*row);
  ASSERT_NE(toggle, nullptr);

  views::InkDrop::Get(toggle)->GetInkDrop()->SetHovered(true);
  EXPECT_FALSE(views::InkDrop::Get(toggle)
                   ->GetInkDrop()
                   ->IsHighlightFadingInOrVisible());
}

TEST_F(OverflowMenuModelAdapterTest, RebuildForgetsRemovedSwitches) {
  ShowMenu();
  model_.RemoveItemAt(1);
  model_.AddItem(kCheckItemCommand, u"Check item");
  adapter_->OnMenuStructureChanged();

  PressKey(ui::VKEY_UP);
  PressKey(ui::VKEY_RETURN);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(menu_runner_->IsRunning());
}

TEST_F(OverflowMenuModelAdapterTest, CommandCanDestroyAdapter) {
  ShowMenu();
  destroy_adapter_on_execute_ = true;

  PressKey(ui::VKEY_UP);
  PressKey(ui::VKEY_RETURN);
  EXPECT_FALSE(adapter_);
}

}  // namespace

}  // namespace voice
