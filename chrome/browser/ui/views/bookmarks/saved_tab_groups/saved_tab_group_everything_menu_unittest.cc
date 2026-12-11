// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_everything_menu.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/tab_groups/tab_group_color.h"
#include "content/public/browser/browser_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace tab_groups {
namespace {

using ::testing::NiceMock;
using ::testing::Return;

class STGEverythingMenuTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        TabGroupSyncServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<FakeTabGroupSyncService>();
        }));
    profile_ = profile_builder.Build();

    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile_.get()));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(browser_, GetWindow()).WillByDefault(Return(nullptr));
    ON_CALL(std::as_const(browser_), GetWindow())
        .WillByDefault(Return(nullptr));

    parent_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);
    parent_widget_->SetBounds(gfx::Rect(100, 100, 800, 600));
    parent_widget_->Show();
  }

  void TearDown() override {
    if (auto* controller = views::MenuController::GetActiveInstance()) {
      controller->Cancel(views::MenuController::ExitType::kAll);
    }
    parent_widget_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void AddTestSavedGroup() {
    auto* service = static_cast<FakeTabGroupSyncService*>(
        TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
    const base::Uuid id = base::Uuid::GenerateRandomV4();
    SavedTabGroupTab tab(GURL("https://example.com"), u"Example", id,
                         /*position=*/0);
    SavedTabGroup group(u"Work", TabGroupColorId::kBlue, {tab},
                        /*position=*/std::nullopt, id);
    service->AddGroup(group);
  }

 protected:
  std::unique_ptr<TestingProfile> profile_;
  NiceMock<MockBrowserWindowInterface> browser_;
  std::unique_ptr<views::Widget> parent_widget_;
};

TEST_F(STGEverythingMenuTest,
       RunMenuAtVerticalRecordsActionPrefAndInvokesOnClosed) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  AddTestSavedGroup();

  base::UserActionTester user_action_tester;
  ASSERT_TRUE(profile_->GetPrefs()
                  ->GetTime(prefs::kVerticalTabsEverythingMenuLastPressed)
                  .is_null());

  auto menu = std::make_unique<STGEverythingMenu>(
      /*menu_button_controller=*/nullptr, &browser_,
      STGEverythingMenu::MenuContext::kVerticalTabStrip);

  base::MockOnceClosure on_closed;
  EXPECT_CALL(on_closed, Run()).Times(0);

  menu->RunMenuAt(parent_widget_.get(), gfx::Rect(120, 140, 28, 28),
                  on_closed.Get());

  EXPECT_TRUE(menu->IsShowing());
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Vertical"));
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Horizontal"));
  EXPECT_FALSE(profile_->GetPrefs()
                   ->GetTime(prefs::kVerticalTabsEverythingMenuLastPressed)
                   .is_null());

  testing::Mock::VerifyAndClearExpectations(&on_closed);
  EXPECT_CALL(on_closed, Run()).Times(1);
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  EXPECT_FALSE(menu->IsShowing());
}

TEST_F(STGEverythingMenuTest,
       RunMenuAtHorizontalRecordsActionWithoutUpdatingVerticalPref) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  AddTestSavedGroup();

  base::UserActionTester user_action_tester;
  auto menu = std::make_unique<STGEverythingMenu>(
      /*menu_button_controller=*/nullptr, &browser_,
      STGEverythingMenu::MenuContext::kSavedTabGroupBar);

  base::MockOnceClosure on_closed;
  menu->RunMenuAt(parent_widget_.get(), gfx::Rect(120, 140, 28, 28),
                  on_closed.Get());

  EXPECT_TRUE(menu->IsShowing());
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Vertical"));
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Horizontal"));
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetTime(prefs::kVerticalTabsEverythingMenuLastPressed)
                  .is_null());

  EXPECT_CALL(on_closed, Run()).Times(1);
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  EXPECT_FALSE(menu->IsShowing());
}

TEST_F(STGEverythingMenuTest, OnClosedCallbackMayDestroyMenu) {
  auto menu = std::make_unique<STGEverythingMenu>(
      /*menu_button_controller=*/nullptr, &browser_,
      STGEverythingMenu::MenuContext::kVerticalTabStrip);

  bool destroyed = false;
  menu->RunMenuAt(parent_widget_.get(), gfx::Rect(120, 140, 28, 28),
                  base::BindOnce(
                      [](std::unique_ptr<STGEverythingMenu>* menu_ptr,
                         bool* destroyed_flag) {
                        menu_ptr->reset();
                        *destroyed_flag = true;
                      },
                      &menu, &destroyed));

  ASSERT_TRUE(menu->IsShowing());
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);

  EXPECT_TRUE(destroyed);
  EXPECT_EQ(nullptr, menu);
}

TEST_F(STGEverythingMenuTest, RunMenuAtWhileAlreadyShowingDoesNotLeakCallback) {
  base::UserActionTester user_action_tester;
  auto menu = std::make_unique<STGEverythingMenu>(
      /*menu_button_controller=*/nullptr, &browser_,
      STGEverythingMenu::MenuContext::kVerticalTabStrip);

  base::MockOnceClosure first_on_closed;
  base::MockOnceClosure second_on_closed;

  menu->RunMenuAt(parent_widget_.get(), gfx::Rect(120, 140, 28, 28),
                  first_on_closed.Get());
  ASSERT_TRUE(menu->IsShowing());
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Vertical"));

  // Second invocation while already showing invokes the second callback
  // immediately without recording a second action and keeps the first callback
  // armed until the active menu closes.
  EXPECT_CALL(first_on_closed, Run()).Times(0);
  EXPECT_CALL(second_on_closed, Run()).Times(1);
  menu->RunMenuAt(parent_widget_.get(), gfx::Rect(120, 140, 28, 28),
                  second_on_closed.Get());
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Vertical"));

  testing::Mock::VerifyAndClearExpectations(&first_on_closed);
  testing::Mock::VerifyAndClearExpectations(&second_on_closed);

  EXPECT_CALL(first_on_closed, Run()).Times(1);
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  EXPECT_FALSE(menu->IsShowing());
}

TEST_F(STGEverythingMenuTest, RunMenuAtWithNullWidgetInvokesOnClosed) {
  base::UserActionTester user_action_tester;
  auto menu = std::make_unique<STGEverythingMenu>(
      /*menu_button_controller=*/nullptr, &browser_,
      STGEverythingMenu::MenuContext::kVerticalTabStrip);

  base::MockOnceClosure on_closed;
  EXPECT_CALL(on_closed, Run()).Times(1);
  menu->RunMenuAt(/*parent_widget=*/nullptr, gfx::Rect(120, 140, 28, 28),
                  on_closed.Get());
  EXPECT_FALSE(menu->IsShowing());
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Vertical"));
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_EverythingButtonPressed_Horizontal"));
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetTime(prefs::kVerticalTabsEverythingMenuLastPressed)
                  .is_null());
}

TEST_F(STGEverythingMenuTest,
       RunMenuAtWhileAnotherMenuActiveInvokesOnClosedWithoutLeaking) {
  ui::SimpleMenuModel other_model(/*delegate=*/nullptr);
  other_model.AddItem(/*command_id=*/1, u"Other item");
  views::MenuRunner other_runner(&other_model, views::MenuRunner::NO_FLAGS);
  other_runner.RunMenuAt(parent_widget_.get(), /*button_controller=*/nullptr,
                         gfx::Rect(10, 10, 20, 20),
                         views::MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(other_runner.IsRunning());
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());

  auto menu = std::make_unique<STGEverythingMenu>(
      /*menu_button_controller=*/nullptr, &browser_,
      STGEverythingMenu::MenuContext::kVerticalTabStrip);

  // When another non-nested MenuRunner is active, MenuRunner::RunMenuAt()
  // cancels the active menu and declines to open the new one without invoking
  // MenuDelegate::OnMenuClosed(). STGEverythingMenu must still run `on_closed`
  // (and survive if `on_closed` destroys `menu`).
  bool on_closed_called = false;
  menu->RunMenuAt(
      parent_widget_.get(), gfx::Rect(120, 140, 28, 28),
      base::BindOnce(
          [](std::unique_ptr<STGEverythingMenu>* menu_ptr, bool* called) {
            *called = true;
            menu_ptr->reset();
          },
          &menu, &on_closed_called));

  EXPECT_TRUE(on_closed_called);
  EXPECT_EQ(nullptr, menu);
}

TEST_F(STGEverythingMenuTest, SecondRunMenuAtAfterClosingPopulatesMenuItems) {
  auto menu = std::make_unique<STGEverythingMenu>(
      /*menu_button_controller=*/nullptr, &browser_,
      STGEverythingMenu::MenuContext::kVerticalTabStrip);

  // First run with no saved tab groups: only "Create new tab group" is shown.
  base::MockOnceClosure first_on_closed;
  menu->RunMenuAt(parent_widget_.get(), gfx::Rect(120, 140, 28, 28),
                  first_on_closed.Get());
  ASSERT_TRUE(menu->IsShowing());
  EXPECT_NE(nullptr,
            ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                STGEverythingMenu::kCreateNewTabGroup));
  EXPECT_EQ(nullptr,
            ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                STGEverythingMenu::kTabGroup));

  EXPECT_CALL(first_on_closed, Run()).Times(1);
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  ASSERT_FALSE(menu->IsShowing());

  // Add a saved tab group before running a second time on the same instance.
  AddTestSavedGroup();

  base::MockOnceClosure second_on_closed;
  menu->RunMenuAt(parent_widget_.get(), gfx::Rect(140, 160, 28, 28),
                  second_on_closed.Get());
  ASSERT_TRUE(menu->IsShowing());
  EXPECT_NE(nullptr,
            ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                STGEverythingMenu::kCreateNewTabGroup));
  EXPECT_NE(nullptr,
            ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                STGEverythingMenu::kTabGroup));

  EXPECT_CALL(second_on_closed, Run()).Times(1);
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  EXPECT_FALSE(menu->IsShowing());
}

}  // namespace
}  // namespace tab_groups
