// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/voice/overflow_menu_button.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "build/build_config.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button_controller.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_closure_animation_mac.h"
#include "ui/views/test/menu_test_utils.h"
#endif

namespace voice {

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kItemElementId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCheckItemElementId);

constexpr char16_t kAccessibleName[] = u"More options";

class OverflowMenuButtonTest : public ChromeViewsTestBase,
                               public ui::SimpleMenuModel::Delegate {
 public:
  // ChromeViewsTestBase:
  void TearDown() override {
    widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override {
    ++command_runs_;
  }

 protected:
  OverflowMenuButton* CreateButton() {
    auto model = std::make_unique<ui::SimpleMenuModel>(this);
    model->AddItem(/*command_id=*/1, u"Item");
    model->SetElementIdentifierAt(0, kItemElementId);
    model->AddCheckItem(/*command_id=*/2, u"Check item");
    model->SetElementIdentifierAt(1, kCheckItemElementId);
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    OverflowMenuButton* const button =
        widget_->SetContentsView(std::make_unique<OverflowMenuButton>(
            std::move(model), kAccessibleName,
            views::MenuAnchorPosition::kTopLeft));
    widget_->Show();
    return button;
  }

  views::MenuItemView* GetRow(ui::ElementIdentifier id) {
    return views::ElementTrackerViews::GetInstance()
        ->GetFirstMatchingViewAs<views::MenuItemView>(
            id, views::ElementTrackerViews::GetContextForWidget(widget_.get()));
  }

  void PressKey(ui::KeyboardCode key) {
    ui::KeyEvent event(ui::EventType::kKeyPressed, key, ui::EF_NONE);
    views::MenuController::GetActiveInstance()->OnWillDispatchKeyEvent(&event);
  }

#if BUILDFLAG(IS_MAC)
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_menu_closure_animations_;
#endif
  int command_runs_ = 0;
  std::unique_ptr<views::Widget> widget_;
};

TEST_F(OverflowMenuButtonTest, SetsAccessibleNameAndTooltip) {
  OverflowMenuButton* const button = CreateButton();
  EXPECT_EQ(button->GetViewAccessibility().GetCachedName(), kAccessibleName);
  EXPECT_EQ(button->GetTooltipText(), kAccessibleName);
}

TEST_F(OverflowMenuButtonTest, PressingShowsMenuWithSwitches) {
  OverflowMenuButton* const button = CreateButton();
  EXPECT_EQ(GetRow(kItemElementId), nullptr);

  button->button_controller()->NotifyClick();
  EXPECT_NE(GetRow(kItemElementId), nullptr);
  views::MenuItemView* const row = GetRow(kCheckItemElementId);
  ASSERT_NE(row, nullptr);
  EXPECT_TRUE(std::ranges::any_of(row->children(), [](views::View* child) {
    return views::IsViewClass<views::ToggleButton>(child);
  }));
}

TEST_F(OverflowMenuButtonTest, PressingAgainKeepsOpenMenu) {
  OverflowMenuButton* const button = CreateButton();
  button->button_controller()->NotifyClick();
  views::ViewTracker item(GetRow(kItemElementId));
  ASSERT_NE(item.view(), nullptr);

  button->button_controller()->NotifyClick();
  EXPECT_NE(item.view(), nullptr);
  EXPECT_EQ(GetRow(kItemElementId), item.view());
}

TEST_F(OverflowMenuButtonTest, PressingAfterMenuClosedReopensIt) {
  OverflowMenuButton* const button = CreateButton();
  button->button_controller()->NotifyClick();
  ASSERT_NE(GetRow(kItemElementId), nullptr);

  PressKey(ui::VKEY_ESCAPE);
  EXPECT_EQ(GetRow(kItemElementId), nullptr);

  button->button_controller()->NotifyClick();
  EXPECT_NE(GetRow(kItemElementId), nullptr);
}

TEST_F(OverflowMenuButtonTest, DestroyingWidgetWithOpenMenuRunsNothing) {
  OverflowMenuButton* const button = CreateButton();
  button->button_controller()->NotifyClick();
  ASSERT_NE(GetRow(kItemElementId), nullptr);

  widget_.reset();
  EXPECT_EQ(command_runs_, 0);
}

#if BUILDFLAG(IS_MAC)
// On Mac, a picked item runs only after the menu's closing animation.
TEST_F(OverflowMenuButtonTest, DestroyingWidgetWhileMenuClosesRunsNothing) {
  OverflowMenuButton* const button = CreateButton();
  button->button_controller()->NotifyClick();
  PressKey(ui::VKEY_DOWN);
  PressKey(ui::VKEY_RETURN);

  widget_.reset();
  views::test::WaitForMenuClosureAnimation();
  EXPECT_EQ(command_runs_, 0);
}
#endif

}  // namespace

}  // namespace voice
