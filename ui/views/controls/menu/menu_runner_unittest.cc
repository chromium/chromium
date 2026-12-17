// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/menu_runner.h"

#include <stdint.h>

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/simple_test_tick_clock.h"
#include "build/build_config.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/compositor/compositor.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/ax_update_observer.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_delegate.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/controls/menu/menu_runner_impl.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/controls/menu/test_menu_item_view.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/menu_test_utils.h"
#include "ui/views/test/test_views.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/native_widget_private.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/widget/widget_utils.h"

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_closure_animation_mac.h"
#include "ui/views/controls/menu/menu_cocoa_watcher_mac.h"
#endif

namespace views::test {

enum TestCommandIds {
  kItem1 = TestMenuDelegate::kInvalidExecuteCommandId + 1,
  kItem2,
  kMaxValue = kItem2,
};

class MenuRunnerTest : public ViewsTestBase {
 public:
  MenuRunnerTest()
      : ViewsTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  MenuRunnerTest(const MenuRunnerTest&) = delete;
  MenuRunnerTest& operator=(const MenuRunnerTest&) = delete;

  ~MenuRunnerTest() override = default;

  // Creates a `TestMenuItemView` and retains a raw pointer to it. Call
  // `ResetMenuItemView` if you destroy it prior to test tear-down.
  std::unique_ptr<MenuItemView> CreateMenuItemView() {
    auto menu_item_view =
        std::make_unique<TestMenuItemView>(menu_delegate_.get());
    menu_item_view->AppendMenuItem(TestCommandIds::kItem1, u"One");
    menu_item_view->AppendMenuItem(TestCommandIds::kItem2, u"\x062f\x0648");
    menu_item_view_ = menu_item_view.get();
    return menu_item_view;
  }

  void ResetMenuItemView() { menu_item_view_ = nullptr; }

  // Creates a menuRunner with `run_types`.
  void InitMenuRunner(int32_t run_types) {
    menu_runner_ =
        std::make_unique<MenuRunner>(CreateMenuItemView(), run_types);
  }

  views::TestMenuItemView* menu_item_view() { return menu_item_view_; }
  TestMenuDelegate* menu_delegate() { return menu_delegate_.get(); }
  MenuRunner* menu_runner() { return menu_runner_.get(); }
  Widget* owner() { return owner_.get(); }

  void SetUp() override {
    ViewsTestBase::SetUp();

#if BUILDFLAG(IS_MAC)
    // Ignore app activation notifications during tests (they make the tests
    // flaky).
    MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        MacNotificationFilter::IgnoreWorkspaceNotifications);
#endif

    menu_delegate_ = std::make_unique<TestMenuDelegate>();
    Widget::InitParams params = CreateParams(
        Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
    owner_ = std::make_unique<Widget>();
    owner_->Init(std::move(params));
    owner_->Show();
  }

  // ViewsTestBase:
  void TearDown() override {
    ResetMenuItemView();
    if (owner_) {
      owner_->CloseNow();
    }

#if BUILDFLAG(IS_MAC)
    MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        MacNotificationFilter::DontIgnoreNotifications);
#endif

    ViewsTestBase::TearDown();
  }

  bool IsItemSelected(int command_id) {
    MenuItemView* item = menu_item_view()->GetMenuItemByID(command_id);
    return item ? item->IsSelected() : false;
  }

  // Menus that use prefix selection don't support mnemonics - the input is
  // always part of the prefix.
  bool MenuSupportsMnemonics() {
    return !MenuConfig::instance().all_menus_use_prefix_selection;
  }

  // Captures the real-world order when a right click is made to open the
  // context menu within a browser window (and possibly other cases). The right
  // mouse click press event is propagated through the system, but doesn't open
  // the menu synchronously. The position of the mouse click is captured, and a
  // `RunMenuAt(<mouse click position>)` call is made shortly afterwards from
  // the renderer process (i.e. it's async).
  //
  // When this method returns, the context menu is open, and the right click
  // from the mouse is still in a "pressed" state.
  void OpenMenuAsyncWithRightClick(gfx::Point anchor_position,
                                   ui::test::EventGenerator& event_generator) {
    event_generator.MoveMouseTo(anchor_position);
    event_generator.PressRightButton();
    ASSERT_FALSE(menu_runner()->IsRunning());
    base::RepeatingClosure quit_closure = task_environment()->QuitClosure();
    task_environment()->GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          menu_runner()->RunMenuAt(
              owner(), nullptr, gfx::Rect(anchor_position, gfx::Size()),
              MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
          quit_closure.Run();
        }));
    task_environment()->RunUntilQuit();
  }

 private:
  // Owned by menu_runner_.
  raw_ptr<views::TestMenuItemView> menu_item_view_ = nullptr;

  std::unique_ptr<TestMenuDelegate> menu_delegate_;
  std::unique_ptr<MenuRunner> menu_runner_;
  std::unique_ptr<Widget> owner_;
};

// Tests that MenuRunner is still running after the call to RunMenuAt when
// initialized with , and that MenuDelegate is notified upon
// the closing of the menu.
TEST_F(MenuRunnerTest, AsynchronousRun) {
  InitMenuRunner(0);
  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(runner->IsRunning());

  runner->Cancel();
  EXPECT_FALSE(runner->IsRunning());
  TestMenuDelegate* delegate = menu_delegate();
  EXPECT_EQ(1, delegate->on_menu_closed_called());
  EXPECT_EQ(nullptr, delegate->on_menu_closed_menu());
}

// Tests that when a menu is run asynchronously, key events are handled properly
// by testing that Escape key closes the menu.
TEST_F(MenuRunnerTest, AsynchronousKeyEventHandling) {
  InitMenuRunner(0);
  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(runner->IsRunning());

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  generator.PressKey(ui::VKEY_ESCAPE, 0);
  EXPECT_FALSE(runner->IsRunning());
  TestMenuDelegate* delegate = menu_delegate();
  EXPECT_EQ(1, delegate->on_menu_closed_called());
  EXPECT_EQ(nullptr, delegate->on_menu_closed_menu());
}

// Tests that a key press on a US keyboard layout activates the correct menu
// item.
// This test is flaky on ozone (https://crbug.com/1197217).
#if BUILDFLAG(IS_OZONE)
#define MAYBE_LatinMnemonic DISABLED_LatinMnemonic
#else
#define MAYBE_LatinMnemonic LatinMnemonic
#endif
TEST_F(MenuRunnerTest, MAYBE_LatinMnemonic) {
  if (!MenuSupportsMnemonics()) {
    return;
  }

#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  InitMenuRunner(0);
  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(runner->IsRunning());

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  generator.PressKey(ui::VKEY_O, 0);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(runner->IsRunning());
  TestMenuDelegate* delegate = menu_delegate();
  EXPECT_EQ(TestCommandIds::kItem1, delegate->execute_command_id());
  EXPECT_EQ(1, delegate->on_menu_closed_called());
  EXPECT_NE(nullptr, delegate->on_menu_closed_menu());
}

#if !BUILDFLAG(IS_WIN)
// Tests that a key press on a non-US keyboard layout activates the correct menu
// item. Disabled on Windows because a WM_CHAR event does not activate an item.
TEST_F(MenuRunnerTest, NonLatinMnemonic) {
  if (!MenuSupportsMnemonics()) {
    return;
  }

#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  InitMenuRunner(0);
  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(runner->IsRunning());

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  ui::KeyEvent key_press =
      ui::KeyEvent::FromCharacter(0x062f, ui::VKEY_N, ui::DomCode::NONE, 0);
  generator.Dispatch(&key_press);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(runner->IsRunning());
  TestMenuDelegate* delegate = menu_delegate();
  EXPECT_EQ(TestCommandIds::kItem2, delegate->execute_command_id());
  EXPECT_EQ(1, delegate->on_menu_closed_called());
  EXPECT_NE(nullptr, delegate->on_menu_closed_menu());
}
#endif  // !BUILDFLAG(IS_WIN)

TEST_F(MenuRunnerTest, MenuItemViewShowsMnemonics) {
  if (!MenuSupportsMnemonics()) {
    return;
  }

  InitMenuRunner(MenuRunner::HAS_MNEMONICS | MenuRunner::SHOULD_SHOW_MNEMONICS);

  menu_runner()->RunMenuAt(owner(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone);

  EXPECT_TRUE(menu_item_view()->show_mnemonics());
}

TEST_F(MenuRunnerTest, MenuItemViewDoesNotShowMnemonics) {
  if (!MenuSupportsMnemonics()) {
    return;
  }

  InitMenuRunner(MenuRunner::HAS_MNEMONICS);

  menu_runner()->RunMenuAt(owner(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone);

  EXPECT_FALSE(menu_item_view()->show_mnemonics());
}

// Menus opened from the keyboard (e.g. a context menu opened with Shift+F10 or
// the Menu key) show mnemonics.
TEST_F(MenuRunnerTest, MenuItemViewShowsMnemonicsWhenOpenedFromKeyboard) {
  if (!MenuSupportsMnemonics()) {
    return;
  }

  InitMenuRunner(MenuRunner::HAS_MNEMONICS | MenuRunner::CONTEXT_MENU);

  menu_runner()->RunMenuAt(owner(), nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kKeyboard);

  EXPECT_TRUE(menu_item_view()->show_mnemonics());
}

TEST_F(MenuRunnerTest, PrefixSelect) {
  if (!MenuConfig::instance().all_menus_use_prefix_selection) {
    return;
  }

  base::SimpleTestTickClock clock;

  // This test has a menu with three items:
  //   { 1, "One" }
  //   { 2, "\x062f\x0648" }
  //   { 3, "One Two" }
  // It progressively prefix searches for "One " (note the space) and ensures
  // that the right item is found.

#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  InitMenuRunner(0);
  menu_item_view()->AppendMenuItem(3, u"One Two");

  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(runner->IsRunning());

  menu_item_view()->GetMenuController()->SetPrefixSelectorTickClockForTesting(
      &clock);

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  generator.PressKey(ui::VKEY_O, 0);
  EXPECT_TRUE(IsItemSelected(TestCommandIds::kItem1));
  generator.PressKey(ui::VKEY_N, 0);
  generator.PressKey(ui::VKEY_E, 0);
  EXPECT_TRUE(IsItemSelected(TestCommandIds::kItem1));

  generator.PressKey(ui::VKEY_SPACE, 0);
  EXPECT_TRUE(IsItemSelected(3));

  // Wait out the PrefixSelector's timeout.
  clock.Advance(base::Seconds(10));

  // Send Space to activate the selected menu item.
  generator.PressKey(ui::VKEY_SPACE, 0);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(runner->IsRunning());
  TestMenuDelegate* delegate = menu_delegate();
  EXPECT_EQ(3, delegate->execute_command_id());
  EXPECT_EQ(1, delegate->on_menu_closed_called());
  EXPECT_NE(nullptr, delegate->on_menu_closed_menu());
}

// This test is Mac-specific: Mac is the only platform where VKEY_SPACE
// activates menu items.
#if BUILDFLAG(IS_MAC)
TEST_F(MenuRunnerTest, SpaceActivatesItem) {
  if (!MenuConfig::instance().all_menus_use_prefix_selection) {
    return;
  }

#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  InitMenuRunner(0);

  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(runner->IsRunning());

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  generator.PressKey(ui::VKEY_DOWN, 0);
  EXPECT_TRUE(IsItemSelected(TestCommandIds::kItem1));
  generator.PressKey(ui::VKEY_SPACE, 0);
  views::test::WaitForMenuClosureAnimation();

  EXPECT_FALSE(runner->IsRunning());
  TestMenuDelegate* delegate = menu_delegate();
  EXPECT_EQ(TestCommandIds::kItem1, delegate->execute_command_id());
  EXPECT_EQ(1, delegate->on_menu_closed_called());
  EXPECT_NE(nullptr, delegate->on_menu_closed_menu());
}
#endif  // BUILDFLAG(IS_MAC)

// Tests that attempting to nest a menu within a drag-and-drop menu does not
// cause a crash. Instead the drag and drop action should be canceled, and the
// new menu should be openned.
TEST_F(MenuRunnerTest, NestingDuringDrag) {
  InitMenuRunner(MenuRunner::FOR_DROP);
  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(runner->IsRunning());

  auto nested_delegate = std::make_unique<TestMenuDelegate>();
  MenuRunner nested_runner(
      MenuRunner(std::make_unique<MenuItemView>(nested_delegate.get()),
                 MenuRunner::IS_NESTED));
  nested_runner.RunMenuAt(owner(), nullptr, gfx::Rect(),
                          MenuAnchorPosition::kTopLeft,
                          ui::mojom::MenuSourceType::kNone);
  EXPECT_TRUE(nested_runner.IsRunning());
  EXPECT_FALSE(runner->IsRunning());
  EXPECT_EQ(1, menu_delegate()->on_menu_closed_called());
  EXPECT_NE(nullptr, menu_delegate()->on_menu_closed_menu());
}

// Tests this sequence: A right click press opens the menu. Mouse is dragged
// over the desired item. Releasing the mouse activates the item.
TEST_F(MenuRunnerTest, RightClickAndDragSelectsMenuItem) {
  // Just makes the test run a little faster.
#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif

  InitMenuRunner(0);

  // Ensures that the command is executed and the menu is closed when the item
  // is activated, instead of opening another submenu.
  menu_delegate()->DisableContextMenuForCommandId(TestCommandIds::kItem1);

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  const gfx::Point context_menu_open_location =
      owner()->GetWindowBoundsInScreen().CenterPoint();
  OpenMenuAsyncWithRightClick(context_menu_open_location, generator);
  const MenuItemView* const item_1 =
      menu_item_view()->GetMenuItemByID(TestCommandIds::kItem1);
  ASSERT_TRUE(item_1);
  EXPECT_FALSE(item_1->IsSelected());
  generator.SetTargetWindow(item_1->GetWidget()->GetNativeWindow());
  generator.MoveMouseTo(item_1->GetBoundsInScreen().CenterPoint());
  EXPECT_TRUE(item_1->IsSelected());
  generator.ReleaseRightButton();
  EXPECT_TRUE(
      base::test::RunUntil([this]() { return !menu_runner()->IsRunning(); }));
  EXPECT_EQ(menu_delegate()->execute_command_id(), TestCommandIds::kItem1);
}

enum class MenuOpenLocation {
  kLeft,
  kRight,
};

class MenuRunnerFalseTriggerTest
    : public MenuRunnerTest,
      public testing::WithParamInterface<MenuOpenLocation> {
 protected:
  gfx::Point GetMenuOpenLocation(const gfx::Rect& screen_bounds) const {
    CHECK(!screen_bounds.IsEmpty());
    const int y = screen_bounds.CenterPoint().y();
    switch (GetParam()) {
      case MenuOpenLocation::kLeft:
        return {0, y};
      case MenuOpenLocation::kRight:
        return {screen_bounds.right() - 1, y};
    }
  }

  gfx::Vector2d GetAccidentalMouseMovement() {
    constexpr int kNumPixels = 2;
    switch (GetParam()) {
      case MenuOpenLocation::kLeft:
        // Menu should open to the right of the cursor, so displace the mouse
        // a little to the right (in direction of the menu).
        return {kNumPixels, 0};
      case MenuOpenLocation::kRight:
        // Menu should open to the left of the curosr.
        return {-kNumPixels, 0};
    }
  }
};

// Tests that an item is not selected when the user right clicks to open the
// context menu and the mouse happens to move a couple pixels over by accident,
// potentially overlapping one of the menu items. This should be detected and
// not select the closest item.
TEST_P(MenuRunnerFalseTriggerTest, DetectsRightClickAndDragFalseTrigger) {
  // Just makes the test run a little faster.
#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif

  const gfx::Rect screen_bounds =
      display::Screen::Get()->GetPrimaryDisplay().bounds();
  owner()->SetBounds(screen_bounds);

  InitMenuRunner(0);
  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());

  // This replicates a real-world case where this issue has been a problem:
  // * Make the context menu long (3/4 height of screen in this case).
  // * Open the context menu with the mouse about half-way between the top and
  //   bottom of the screen.
  // * These 2 conditions force the context menu to be opened to the side of the
  //   mouse's location, rather than on the top or bottom.
  // * Mouse accidentally drags a couple pixels in the direction of where the
  //   context menu just opened.
  // * Mouse is released, and an item is immediately selected by accident.

  // Keep adding items to the context menu until it's roughly 3/4 of the
  // screen's height.
  int command_id_assigner = TestCommandIds::kMaxValue;
  while (menu_item_view()->GetSubmenu()->GetPreferredSize().height() <
         screen_bounds.height() * 3 / 4) {
    menu_item_view()->AppendMenuItem(++command_id_assigner, u"TestItemLabel");
  }
  // Ensures that the commands are executed and the menu is closed when an item
  // is activated, instead of opening another submenu.
  for (int id = TestCommandIds::kItem1; id <= command_id_assigner; ++id) {
    menu_delegate()->DisableContextMenuForCommandId(id);
  }

  OpenMenuAsyncWithRightClick(GetMenuOpenLocation(screen_bounds), generator);
  generator.SetTargetWindow(menu_item_view()
                                ->GetMenuItemByID(TestCommandIds::kItem1)
                                ->GetWidget()
                                ->GetNativeWindow());
  generator.MoveMouseTo(GetMenuOpenLocation(screen_bounds) +
                        GetAccidentalMouseMovement());
  constexpr base::TimeDelta kMouseReleaseDelay = base::Milliseconds(50);
  task_environment()->FastForwardBy(kMouseReleaseDelay);
  generator.ReleaseRightButton();
  // Ensure there are no pending tasks that may activate the closest menu item.
  task_environment()->GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, task_environment()->QuitClosure());
  task_environment()->RunUntilQuit();

  EXPECT_EQ(menu_delegate()->execute_command_id(),
            TestMenuDelegate::kInvalidExecuteCommandId);
  EXPECT_TRUE(menu_runner()->IsRunning());

  menu_runner()->Cancel();
}

INSTANTIATE_TEST_SUITE_P(AllMenuLocations,
                         MenuRunnerFalseTriggerTest,
                         testing::Values(MenuOpenLocation::kLeft,
                                         MenuOpenLocation::kRight));

namespace {

// An EventHandler that launches a menu in response to a mouse press.
class MenuLauncherEventHandler : public ui::EventHandler {
 public:
  MenuLauncherEventHandler(MenuRunner* runner, Widget* owner)
      : runner_(runner), owner_(owner) {}

  MenuLauncherEventHandler(const MenuLauncherEventHandler&) = delete;
  MenuLauncherEventHandler& operator=(const MenuLauncherEventHandler&) = delete;

  ~MenuLauncherEventHandler() override = default;

 private:
  // ui::EventHandler:
  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() == ui::EventType::kMousePressed) {
      runner_->RunMenuAt(owner_, nullptr, gfx::Rect(),
                         MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);
      event->SetHandled();
    }
  }

  const raw_ptr<MenuRunner> runner_;
  const raw_ptr<Widget> owner_;
};

}  // namespace

// Test harness that includes a parent Widget and View invoking the menu.
class MenuRunnerWidgetTest : public MenuRunnerTest {
 public:
  static constexpr int kEventCountViewID = 123;

  MenuRunnerWidgetTest() = default;

  MenuRunnerWidgetTest(const MenuRunnerWidgetTest&) = delete;
  MenuRunnerWidgetTest& operator=(const MenuRunnerWidgetTest&) = delete;

  Widget* widget() { return widget_.get(); }
  EventCountView* event_count_view() {
    return static_cast<EventCountView*>(
        widget()->GetRootView()->GetViewByID(kEventCountViewID));
  }

  std::unique_ptr<ui::test::EventGenerator> EventGeneratorForWidget(
      Widget* widget) {
    return std::make_unique<ui::test::EventGenerator>(
        GetContext(), widget->GetNativeWindow());
  }

  void AddMenuLauncherEventHandler(Widget* widget) {
    consumer_ =
        std::make_unique<MenuLauncherEventHandler>(menu_runner(), widget);
    event_count_view()->AddPostTargetHandler(consumer_.get());
  }

  // ViewsTestBase:
  void SetUp() override {
    MenuRunnerTest::SetUp();
    widget_ = std::make_unique<Widget>();
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    widget_->Init(std::move(params));
    widget_->Show();
    widget_->SetSize(gfx::Size(300, 300));

    auto event_count_view = std::make_unique<EventCountView>();
    event_count_view->SetBounds(0, 0, 300, 300);
    event_count_view->SetID(kEventCountViewID);
    widget_->GetRootView()->AddChildView(std::move(event_count_view));

    InitMenuRunner(0);
  }

  void TearDown() override {
    consumer_.reset();
    widget_->CloseNow();
    MenuRunnerTest::TearDown();
  }

 private:
  std::unique_ptr<Widget> widget_;
  std::unique_ptr<MenuLauncherEventHandler> consumer_;
};

// Tests that when a mouse press launches a menu, that the target widget does
// not take explicit capture, nor closes the menu.
TEST_F(MenuRunnerWidgetTest, WidgetDoesntTakeCapture) {
  AddMenuLauncherEventHandler(owner());

  EXPECT_EQ(gfx::NativeView(), internal::NativeWidgetPrivate::GetGlobalCapture(
                                   widget()->GetNativeView()));
  auto generator(EventGeneratorForWidget(widget()));
  generator->MoveMouseTo(widget()->GetClientAreaBoundsInScreen().CenterPoint());
  // Implicit capture should not be held by |widget|.
  generator->PressLeftButton();
  EXPECT_EQ(1, event_count_view()->GetEventCount(ui::EventType::kMousePressed));
  EXPECT_NE(widget()->GetNativeView(),
            internal::NativeWidgetPrivate::GetGlobalCapture(
                widget()->GetNativeView()));

  // The menu should still be open.
  TestMenuDelegate* delegate = menu_delegate();
  EXPECT_TRUE(menu_runner()->IsRunning());
  EXPECT_EQ(0, delegate->on_menu_closed_called());
}

// Tests that after showing a menu on mouse press, that the subsequent mouse
// will be delivered to the correct view, and not to the one that showed the
// menu.
//
// The original bug is reproducible only when showing the menu on mouse press,
// as RootView::OnMouseReleased() doesn't have the same behavior.
TEST_F(MenuRunnerWidgetTest, ClearsMouseHandlerOnRun) {
  AddMenuLauncherEventHandler(widget());

  // Create a second view that's supposed to get the second mouse press.
  EventCountView* second_event_count_view = new EventCountView();
  widget()->GetRootView()->AddChildViewRaw(second_event_count_view);

  widget()->SetBounds(gfx::Rect(0, 0, 200, 100));
  event_count_view()->SetBounds(0, 0, 100, 100);
  second_event_count_view->SetBounds(100, 0, 100, 100);

  // Click on the first view to show the menu.
  auto generator(EventGeneratorForWidget(widget()));
  generator->MoveMouseTo(event_count_view()->GetBoundsInScreen().CenterPoint());
  generator->PressLeftButton();

  // Pretend we dismissed the menu using normal means, as it doesn't matter.
  EXPECT_TRUE(menu_runner()->IsRunning());
  menu_runner()->Cancel();

  // EventGenerator won't allow us to re-send the left button press without
  // releasing it first. We can't send the release event using the same
  // generator as it would be handled by the RootView in the main Widget.
  // In actual application the RootView doesn't see the release event.
  generator.reset();
  generator = EventGeneratorForWidget(widget());

  generator->MoveMouseTo(
      second_event_count_view->GetBoundsInScreen().CenterPoint());
  generator->PressLeftButton();
  EXPECT_EQ(
      1, second_event_count_view->GetEventCount(ui::EventType::kMousePressed));
}

class MenuRunnerImplTest : public MenuRunnerTest {
 public:
  MenuRunnerImplTest() = default;

  MenuRunnerImplTest(const MenuRunnerImplTest&) = delete;
  MenuRunnerImplTest& operator=(const MenuRunnerImplTest&) = delete;

  ~MenuRunnerImplTest() override = default;
};

// Tests that when nested menu runners are destroyed out of order, that
// MenuController is not accessed after it has been destroyed. This should not
// crash on ASAN bots.
TEST_F(MenuRunnerImplTest, NestedMenuRunnersDestroyedOutOfOrder) {
  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(CreateMenuItemView());
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  auto menu_delegate2 = std::make_unique<TestMenuDelegate>();
  auto menu_item_view2 = std::make_unique<MenuItemView>(menu_delegate2.get());
  menu_item_view2->AppendMenuItem(1, u"One");

  internal::MenuRunnerImpl* menu_runner2 =
      internal::MenuRunnerImpl::Create(std::move(menu_item_view2));
  menu_runner2->RunMenuAt(
      owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
      ui::mojom::MenuSourceType::kNone, MenuRunner::IS_NESTED);

  menu_runner->Cancel();

  // This should not access the destroyed MenuController
  menu_runner2->Release();
  ResetMenuItemView();
  menu_runner->Release();
}

// Regression test demonstrating that the host_-exists branch of
// SubmenuView::ShowAt lacks a WeakPtr liveness guard after ShowMenuHost.
// On macOS, Widget::ShowInactive() can synchronously trigger a focus change
// (NSWindowDidBecomeKey) that destroys the menu owner — and with it the
// SubmenuView that is on the stack. This test simulates that re-entrant
// destruction on all platforms by hooking the synchronous
// AnyWidgetObserver::OnAnyWidgetShown notification (fired from
// HandleShowRequested at the tail of ShowInactive) and releasing the
// MenuRunner from there. Under ASAN this triggers heap-use-after-free in
// SubmenuView::ShowAt at the GetMenuItem()/GetRowCount() calls that follow
// the unguarded ShowMenuHost.
TEST_F(MenuRunnerImplTest, SubmenuReentrantDestructionDuringReshow) {
  // Build a root menu containing one submenu item so that the nested
  // SubmenuView can be shown, hidden (host_ retained), and re-shown.
  auto root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* sub_item = root->AppendSubMenu(100, u"Sub");
  sub_item->AppendMenuItem(101, u"Leaf");
  SubmenuView* nested_submenu = sub_item->GetSubmenu();
  ASSERT_TRUE(nested_submenu);

  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(std::move(root));
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                         MenuAnchorPosition::kTopLeft);

  // Directly open the nested submenu so its MenuHost (host_) is created.
  MenuHost::InitParams params;
  params.parent = owner();
  params.context = owner();
  params.bounds = gfx::Rect(10, 10, 100, 100);
  params.do_capture = false;
  nested_submenu->ShowAt(params);
  ASSERT_TRUE(nested_submenu->host());
  Widget* nested_host = nested_submenu->host();

  // Hide the nested submenu. SubmenuView::Hide() retains host_, so the next
  // ShowAt() will take the unguarded `if (host_)` re-show branch.
  nested_submenu->Hide();
  ASSERT_TRUE(nested_submenu->host());
  ASSERT_FALSE(nested_submenu->IsShowing());

  // Arm a synchronous observer that fires from inside Widget::ShowInactive()
  // (via HandleShowRequested) on the re-show. From there, simulate the macOS
  // focus-change teardown by releasing the running MenuRunner: this drives
  // Cancel(kDestroyed) -> ExitMenu() -> MenuRunnerImpl::OnMenuClosed(),
  // which calls DestroyAllMenuHosts() (sets destroying_ on the on-stack
  // MenuHost so ShowMenuHost returns cleanly) and then `delete this`,
  // freeing the entire MenuItemView tree including `nested_submenu`.
  bool fired = false;
  AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (fired || widget != nested_host) {
          return;
        }
        fired = true;
        menu_runner->Release();
      }));

  // Re-show the nested submenu. Control flow:
  //   SubmenuView::ShowAt -> host_->ShowMenuHost -> Widget::ShowInactive ->
  //   HandleShowRequested -> AnyWidgetObserver shown_callback -> Release() ->
  //   ... -> ~SubmenuView (nested_submenu freed) ->
  //   ShowMenuHost early-returns on destroying_ ->
  //   ShowAt continues at GetMenuItem()/GetRowCount() with `this` freed.
  // ASAN reports heap-use-after-free here.
  nested_submenu->ShowAt(params);

  EXPECT_TRUE(fired);
}

// Regression test demonstrating that MenuItemView destruction during ShowAt
// is deferred and completes safely without crash.
TEST_F(MenuRunnerImplTest, NestedRunnerReleasedDuringShowAtSafe) {
  // Build a root menu containing one submenu item.
  auto root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* sub_item = root->AppendSubMenu(100, u"Sub");
  sub_item->AppendMenuItem(101, u"Leaf");

  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(std::move(root));
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                         MenuAnchorPosition::kTopLeft);

  MenuController* controller = MenuController::GetForOwnerWidget(owner());
  ASSERT_TRUE(controller);

  // We need to create a nested runner to simulate the nested menu.
  auto nested_root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* nested_sub_item = nested_root->AppendSubMenu(200, u"NestedSub");
  nested_sub_item->AppendMenuItem(201, u"NestedLeaf");

  internal::MenuRunnerImpl* nested_runner =
      internal::MenuRunnerImpl::Create(std::move(nested_root));
  nested_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone,
                           MenuRunner::IS_NESTED);

  bool fired = false;
  base::WeakPtr<Widget> host_widget;
  AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (fired || widget->GetName() != "MenuHost") {
          return;
        }
        fired = true;
        host_widget = widget->GetWeakPtr();
        // Release the runner. This should NOT crash, but defer deletion.
        nested_runner->Release();

        // The widget should still be alive because deletion is deferred.
        ASSERT_TRUE(host_widget);
      }));

  nested_sub_item->GetMenuController()->SelectItemAndOpenSubmenu(
      nested_sub_item);

  EXPECT_TRUE(fired);

  // After ShowSubmenuImmediately returns, the stack depth returns to 0.
  // But since we didn't cancel the menu, the widget should still be alive.
  EXPECT_TRUE(host_widget);

  // Now cancel the menu. This should trigger `OnMenuClosed()`, which will
  // see the runner has been released and delete it.
  controller->Cancel(MenuController::ExitType::kAll);

  // Wait for the runner to be deleted and destroy the widget.
  if (host_widget) {
    views::test::WidgetDestroyedWaiter(host_widget.get()).Wait();
  }
  EXPECT_FALSE(host_widget);

  // Clean up parent.
  menu_runner->Release();
}

// Regression test demonstrating that MenuController destruction during ShowAt
// is blocked and results in a CHECK failure.
using MenuRunnerImplDeathTest = MenuRunnerImplTest;
TEST_F(MenuRunnerImplDeathTest, MenuControllerDeletedDuringShowAtCHECK) {
  // Build a root menu containing one submenu item.
  auto root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* root_ptr = root.get();
  MenuItemView* sub_item = root->AppendSubMenu(100, u"Sub");
  sub_item->AppendMenuItem(101, u"Leaf");

  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(std::move(root));
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                         MenuAnchorPosition::kTopLeft);

  MenuController* controller = MenuController::GetForOwnerWidget(owner());
  ASSERT_TRUE(controller);
  Widget* root_widget = root_ptr->GetSubmenu()->GetWidget();
  ASSERT_TRUE(root_widget);

  // We need to create a nested runner to simulate the nested menu.
  auto nested_root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* nested_root_ptr = nested_root.get();
  MenuItemView* nested_sub_item = nested_root->AppendSubMenu(200, u"NestedSub");
  nested_sub_item->AppendMenuItem(201, u"NestedLeaf");

  internal::MenuRunnerImpl* nested_runner =
      internal::MenuRunnerImpl::Create(std::move(nested_root));
  nested_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone,
                           MenuRunner::IS_NESTED);
  Widget* nested_widget = nested_root_ptr->GetSubmenu()->GetWidget();
  ASSERT_TRUE(nested_widget);

  // We expect the deletion to crash the process.
  EXPECT_CHECK_DEATH_WITH(
      {
        AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
        bool fired = false;
        observer.set_shown_callback(
            base::BindLambdaForTesting([&](views::Widget* widget) {
              if (fired || widget->GetName() != "MenuHost") {
                return;
              }
              fired = true;
              // Fake scenario to delete the instance while blocking the
              // deletion.
              MenuController::DeleteForTesting(
                  MenuController::GetActiveInstance());
            }));
        MenuController::GetActiveInstance()->SelectItemAndOpenSubmenu(
            nested_sub_item);
      },
      "Check failed: stack_depth_ == 0");

  // Clean up in the parent process.
  base::WeakPtr<Widget> root_weak = root_widget->GetWeakPtr();
  base::WeakPtr<Widget> nested_weak = nested_widget->GetWeakPtr();

  nested_runner->Release();
  menu_runner->Release();

  if (nested_weak) {
    views::test::WidgetDestroyedWaiter(nested_weak.get()).Wait();
  }
  if (root_weak) {
    views::test::WidgetDestroyedWaiter(root_weak.get()).Wait();
  }
}

// Regression test demonstrating that MenuHost destruction during ShowAt
// is deferred and completed after ShowAt returns.
TEST_F(MenuRunnerImplTest, MenuHostDeferredDuringShowAt) {
  // Build a root menu containing one submenu item.
  auto root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* sub_item = root->AppendSubMenu(100, u"Sub");
  sub_item->AppendMenuItem(101, u"Leaf");

  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(std::move(root));
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                         MenuAnchorPosition::kTopLeft);

  MenuController* controller = MenuController::GetForOwnerWidget(owner());
  ASSERT_TRUE(controller);

  // We need to create a nested runner to simulate the nested menu.
  auto nested_root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* nested_sub_item = nested_root->AppendSubMenu(200, u"NestedSub");
  nested_sub_item->AppendMenuItem(201, u"NestedLeaf");

  internal::MenuRunnerImpl* nested_runner =
      internal::MenuRunnerImpl::Create(std::move(nested_root));
  nested_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone,
                           MenuRunner::IS_NESTED);

  bool fired = false;
  base::WeakPtr<Widget> host_widget;
  AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (fired || widget->GetName() != "MenuHost") {
          return;
        }
        fired = true;
        host_widget = widget->GetWeakPtr();

        // Cancel the menu during ShowAt. This calls DestroyMenuHost on
        // MenuHost. Since we are in ShowAt, the destruction should be deferred.
        controller->Cancel(MenuController::ExitType::kAll);

        // The widget should still be alive (destruction deferred).
        ASSERT_TRUE(host_widget);
        EXPECT_TRUE(static_cast<MenuHost*>(host_widget.get())
                        ->destroying_for_testing());
      }));

  nested_sub_item->GetMenuController()->SelectItemAndOpenSubmenu(
      nested_sub_item);

  EXPECT_TRUE(fired);
  // Wait for the deferred Widget::Close() to complete.
  if (host_widget) {
    views::test::WidgetDestroyedWaiter(host_widget.get()).Wait();
  }
  // After ShowSubmenuImmediately returns and waiter finishes, the deferred
  // close should have run, destroying the widget.
  EXPECT_FALSE(host_widget);

  // Clean up
  nested_runner->Release();
  menu_runner->Release();
}

// Regression test demonstrating that MenuController destruction during ShowAt
// is deferred and completed after ShowAt returns.
TEST_F(MenuRunnerImplTest, MenuControllerDeferredDestructionDuringShowAt) {
  // Build a root menu containing one submenu item.
  auto root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* sub_item = root->AppendSubMenu(100, u"Sub");
  sub_item->AppendMenuItem(101, u"Leaf");

  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(std::move(root));
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                         MenuAnchorPosition::kTopLeft);

  MenuController* controller = MenuController::GetForOwnerWidget(owner());
  ASSERT_TRUE(controller);
  base::WeakPtr<MenuController> controller_weak = controller->AsWeakPtr();

  // We need to create a nested runner to simulate the nested menu.
  auto nested_root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* nested_sub_item = nested_root->AppendSubMenu(200, u"NestedSub");
  nested_sub_item->AppendMenuItem(201, u"NestedLeaf");

  internal::MenuRunnerImpl* nested_runner =
      internal::MenuRunnerImpl::Create(std::move(nested_root));
  nested_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone,
                           MenuRunner::IS_NESTED);

  bool fired = false;
  AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (fired || widget->GetName() != "MenuHost") {
          return;
        }
        fired = true;

        // Cancel the menu during ShowAt. This unwinds delegate stack and
        // requests MenuController deletion.
        controller->Cancel(MenuController::ExitType::kAll);

        // The controller should still be alive (deletion deferred).
        ASSERT_TRUE(controller_weak);
      }));

  nested_sub_item->GetMenuController()->SelectItemAndOpenSubmenu(
      nested_sub_item);

  EXPECT_TRUE(fired);
  // After ShowSubmenuImmediately returns, the controller should be deleted.
  EXPECT_FALSE(controller_weak);
  EXPECT_FALSE(MenuController::GetActiveInstance());

  // Clean up
  nested_runner->Release();
  menu_runner->Release();
}

// Regression test verifying that when a new MenuController is created and run
// while an existing MenuController is on the call stack, both controllers
// co-exist safely on the single owner widget,
// MenuController::GetForOwnerWidget(owner()) resolves to the newly created
// controller, and the old controller unwinds and deletes safely.
TEST_F(MenuRunnerImplTest, MenuControllerRecreatedWhileOnCallStack) {
  auto root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* sub_item = root->AppendSubMenu(100, u"Sub");
  sub_item->AppendMenuItem(101, u"Leaf");

  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(std::move(root));
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                         MenuAnchorPosition::kTopLeft);

  MenuController* controller1 = MenuController::GetForOwnerWidget(owner());
  ASSERT_TRUE(controller1);
  base::WeakPtr<MenuController> controller1_weak = controller1->AsWeakPtr();

  // Create a nested runner to simulate a submenu open and put controller1 on
  // the call stack.
  auto nested_root = std::make_unique<TestMenuItemView>(menu_delegate());
  MenuItemView* nested_sub_item = nested_root->AppendSubMenu(200, u"NestedSub");
  nested_sub_item->AppendMenuItem(201, u"NestedLeaf");

  internal::MenuRunnerImpl* nested_runner =
      internal::MenuRunnerImpl::Create(std::move(nested_root));
  nested_runner->RunMenuAt(owner(), nullptr, gfx::Rect(gfx::Size(200, 200)),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone,
                           MenuRunner::IS_NESTED);

  bool fired = false;
  AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (fired || widget->GetName() != "MenuHost") {
          return;
        }
        fired = true;

        // While controller1 is actively on the call stack inside ShowAt /
        // OpenMenuImpl, start a new drop menu runner on the SAME owner widget.
        auto root2 = std::make_unique<TestMenuItemView>(menu_delegate());
        internal::MenuRunnerImpl* menu_runner2 =
            internal::MenuRunnerImpl::Create(std::move(root2));
        menu_runner2->RunMenuAt(
            owner(), nullptr, gfx::Rect(gfx::Size(100, 100)),
            MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone,
            MenuRunner::FOR_DROP);

        MenuController* controller2 =
            MenuController::GetForOwnerWidget(owner());

        // Verify that both MenuControllers co-exist simultaneously.
        ASSERT_TRUE(controller1_weak);
        ASSERT_TRUE(controller2);
        EXPECT_NE(controller1_weak.get(), controller2);

        // Verify that the single owner widget resolves to controller2.
        EXPECT_EQ(MenuController::GetForOwnerWidget(owner()), controller2);
        EXPECT_FALSE(controller1_weak->showing_for_testing());
        EXPECT_TRUE(controller2->showing_for_testing());

        // Release the second runner.
        menu_runner2->Release();
      }));

  nested_sub_item->GetMenuController()->SelectItemAndOpenSubmenu(
      nested_sub_item);

  EXPECT_TRUE(fired);

  // After ShowSubmenuImmediately returns, controller1 should be safely deleted.
  EXPECT_FALSE(controller1_weak);

  // Clean up.
  nested_runner->Release();
  menu_runner->Release();
}

// Tests that when a MenuRunner's MenuController becomes inactive while a
// second MenuController is active (e.g. during drag-and-drop), releasing the
// original MenuRunner after the active MenuController has already been
// destroyed still properly cleans up its own MenuController rather than
// skipping cleanup because MenuController::GetActiveInstance() is null
// (crbug.com/683087).
TEST_F(MenuRunnerImplTest, MenuRunnerDestroyedWithNoActiveController) {
  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(CreateMenuItemView());
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(),
                         MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone, 0);
  EXPECT_TRUE(menu_runner->IsRunning());

  // Simulate a drag starting from the active menu controller.
  base::WeakPtr<MenuController> controller1 =
      MenuController::GetForOwnerWidget(owner())->AsWeakPtr();
  controller1->OnDragDropWillStart();

  auto menu_delegate2 = std::make_unique<TestMenuDelegate>();
  auto menu_item_view2 = std::make_unique<MenuItemView>(menu_delegate2.get());
  menu_item_view2->AppendMenuItem(1, u"One");

  internal::MenuRunnerImpl* menu_runner2 =
      internal::MenuRunnerImpl::Create(std::move(menu_item_view2));
  menu_runner2->RunMenuAt(
      owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
      ui::mojom::MenuSourceType::kNone, MenuRunner::FOR_DROP);
  EXPECT_TRUE(menu_runner2->IsRunning());

  EXPECT_NE(controller1.get(), MenuController::GetForOwnerWidget(owner()));
  controller1->OnDragDropCompleted(true);

  // Close the runner with the active menu first.
  menu_runner2->Release();
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());

  // Even though there is no active menu, releasing menu_runner should still
  // clean up the controller that it created.
  ResetMenuItemView();
  menu_runner->Release();

  // If controller1 was not destroyed when menu_runner was released, attempting
  // to cancel it will access the deleted menu_runner delegate (UAF).
  if (controller1) {
    controller1->Cancel(MenuController::ExitType::kAll);
  }
  EXPECT_EQ(nullptr, controller1.get());
}

// Test class which overrides the ViewsDelegate. Allowing to simulate shutdown
// during its release.
class MenuRunnerDestructionTest : public MenuRunnerTest {
 public:
  MenuRunnerDestructionTest() = default;

  MenuRunnerDestructionTest(const MenuRunnerDestructionTest&) = delete;
  MenuRunnerDestructionTest& operator=(const MenuRunnerDestructionTest&) =
      delete;

  ~MenuRunnerDestructionTest() override = default;

  // ViewsTestBase:
  std::unique_ptr<TestViewsDelegate> CreateTestViewsDelegate() override;
};

std::unique_ptr<TestViewsDelegate>
MenuRunnerDestructionTest::CreateTestViewsDelegate() {
  return std::make_unique<ReleaseRefTestViewsDelegate>();
}

// Tests that when ViewsDelegate is released that a nested Cancel of the
// MenuRunner does not occur.
TEST_F(MenuRunnerDestructionTest, MenuRunnerDestroyedDuringReleaseRef) {
  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(CreateMenuItemView());
  ViewTracker menu_tracker(menu_item_view());
  menu_runner->RunMenuAt(owner(), nullptr, {}, MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone, 0);
  EXPECT_TRUE(menu_runner->IsRunning());

  base::RunLoop run_loop;
  static_cast<ReleaseRefTestViewsDelegate*>(test_views_delegate())
      ->set_release_ref_callback(base::BindLambdaForTesting([&]() {
        run_loop.Quit();
        ResetMenuItemView();
        menu_runner->Release();
      }));

  // This will release the ref on ViewsDelegate. The test version will release
  // |menu_runner| simulating device shutdown.
  menu_runner->Cancel();
  // Both the |menu_runner| and active menu controller should have been deleted.
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
  run_loop.Run();
  EXPECT_EQ(nullptr, menu_tracker.view());
}

// Tests that normally canceling a menu runner fires the kFocusAfterMenuClose
// accessibility event on the previously focused view (crbug.com/1022592).
TEST_F(MenuRunnerImplTest, FocusOnMenuClose) {
  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(CreateMenuItemView());

  // Create test button that has focus.
  auto button_managed = std::make_unique<LabelButton>();
  button_managed->SetID(1);
  button_managed->SetSize(gfx::Size(20, 20));
  LabelButton* button =
      owner()->GetRootView()->AddChildView(std::move(button_managed));

  button->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  button->GetWidget()->widget_delegate()->SetCanActivate(true);
  button->GetWidget()->Activate();
  button->RequestFocus();

  // Open the menu.
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);
  EXPECT_TRUE(menu_runner->IsRunning());

  // Test that closing the menu sends the kFocusAfterMenuClose event.
  bool focus_after_menu_close_sent = false;
  ViewAccessibility::AccessibilityEventsCallback accessibility_events_callback =
      base::BindRepeating(
          [](bool* focus_after_menu_close_sent,
             const ui::AXPlatformNodeDelegate* delegate,
             const ax::mojom::Event event_type) {
            if (event_type == ax::mojom::Event::kFocusAfterMenuClose) {
              *focus_after_menu_close_sent = true;
            }
          },
          &focus_after_menu_close_sent);
  button->GetViewAccessibility().set_accessibility_events_callback(
      std::move(accessibility_events_callback));

  menu_runner->Cancel();

  EXPECT_TRUE(focus_after_menu_close_sent);

  // Set the callback to a no-op to avoid accessing
  // "focus_after_menu_close_sent" after this test has completed.
  button->GetViewAccessibility().set_accessibility_events_callback(
      base::DoNothing());

  ResetMenuItemView();
  menu_runner->Release();
}

// Tests that releasing a running menu runner directly properly fires the
// `kFocusAfterMenuClose` accessibility event on the previously focused view
// (crbug.com/1022592).
TEST_F(MenuRunnerImplTest, FocusOnMenuCloseDeleteAfterRun) {
  // Create test button that has focus.
  LabelButton* button = new LabelButton(
      Button::PressedCallback(), std::u16string(), style::CONTEXT_BUTTON);
  button->SetID(1);
  button->SetSize(gfx::Size(20, 20));
  owner()->GetRootView()->AddChildViewRaw(button);
  button->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  button->GetWidget()->widget_delegate()->SetCanActivate(true);
  button->GetWidget()->Activate();
  button->RequestFocus();

  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(CreateMenuItemView());
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);
  EXPECT_TRUE(menu_runner->IsRunning());

  // Test that closing the menu sends the kFocusAfterMenuClose event when
  // MenuRunner is released directly.
  bool focus_after_menu_close_sent = false;
  ViewAccessibility::AccessibilityEventsCallback accessibility_events_callback =
      base::BindRepeating(
          [](bool* focus_after_menu_close_sent,
             const ui::AXPlatformNodeDelegate* delegate,
             const ax::mojom::Event event_type) {
            if (event_type == ax::mojom::Event::kFocusAfterMenuClose) {
              *focus_after_menu_close_sent = true;
            }
          },
          &focus_after_menu_close_sent);
  button->GetViewAccessibility().set_accessibility_events_callback(
      std::move(accessibility_events_callback));

  ResetMenuItemView();
  menu_runner->Release();

  EXPECT_TRUE(focus_after_menu_close_sent);

  // Set the callback to a no-op to avoid accessing
  // "focus_after_menu_close_sent" after this test has completed.
  button->GetViewAccessibility().set_accessibility_events_callback(
      base::DoNothing());

  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

// Tests that passing a histogram name to RunMenuAt records a histogram entry.
TEST_F(MenuRunnerTest, ShowMenuHostDurationMetricsDoesLog) {
  base::HistogramTester histogram_tester;
  std::string histogram_name =
      "Chrome.AppMenu.MenuHostInitToNextFramePresented";

  InitMenuRunner(0);
  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone, gfx::NativeView(),
                    std::nullopt, histogram_name);

  base::RunLoop run_loop;
  menu_item_view()
      ->GetMenuController()
      ->GetSelectedMenuItem()
      ->GetSubmenu()
      ->GetWidget()
      ->GetCompositor()
      ->RequestSuccessfulPresentationTimeForNextFrame(base::BindOnce(
          [](base::RunLoop* run_loop,
             const viz::FrameTimingDetails& frame_timing_details) {
            run_loop->Quit();
          },
          &run_loop));

  histogram_tester.ExpectTotalCount(histogram_name, 0);
  run_loop.Run();
  histogram_tester.ExpectTotalCount(histogram_name, 1);
}

// Tests that not passing a histogram name to RunMenuAt does not record a
// histogram entry.
TEST_F(MenuRunnerTest, ShowMenuHostDurationMetricsDoesNotLog) {
  base::HistogramTester histogram_tester;
  std::string histogram_name =
      "Chrome.AppMenu.MenuHostInitToNextFramePresented";

  InitMenuRunner(0);
  MenuRunner* runner = menu_runner();
  runner->RunMenuAt(owner(), nullptr, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);

  base::RunLoop run_loop;
  menu_item_view()
      ->GetMenuController()
      ->GetSelectedMenuItem()
      ->GetSubmenu()
      ->GetWidget()
      ->GetCompositor()
      ->RequestSuccessfulPresentationTimeForNextFrame(base::BindOnce(
          [](base::RunLoop* run_loop,
             const viz::FrameTimingDetails& frame_timing_details) {
            run_loop->Quit();
          },
          &run_loop));

  histogram_tester.ExpectTotalCount(histogram_name, 0);
  run_loop.Run();
  histogram_tester.ExpectTotalCount(histogram_name, 0);
}

TEST_F(MenuRunnerTest, FirstMenuItemSelectedWhenOpenedFromKeyboard) {
  if (!PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    GTEST_SKIP() << "Behavior not present on this platform";
  }
  InitMenuRunner(MenuRunner::INVOKED_FROM_KEYBOARD);

  menu_item_view()->AppendMenuItem(3, u"Three");

  // Call RunMenuAt with MenuSourceType::kNone; we should infer kKeyboard from
  // the RunType set above.
  menu_runner()->RunMenuAt(owner(),
                           /*button_controller=*/nullptr, gfx::Rect(),
                           MenuAnchorPosition::kTopLeft,
                           ui::mojom::MenuSourceType::kNone);

  EXPECT_TRUE(IsItemSelected(TestCommandIds::kItem1));
  EXPECT_FALSE(IsItemSelected(TestCommandIds::kItem2));
  EXPECT_FALSE(IsItemSelected(3));
}

// -----------------------------------------------------------------------------
// Regression / proof-of-concept tests for SubmenuView::Hide() use-after-free.
//
// SubmenuView::Hide() performs several synchronous external dispatches
// (accessibility notifications and Widget::Hide()) and then continues to
// dereference `this` (host_, parent_menu_item_, scroll_animator_) without any
// liveness re-check. The sibling method ShowAt() was previously hardened with a
// WeakPtr re-check after InitMenuHost(); Hide() was not. These tests model the
// production failure mode where a synchronous observer destroys the owning
// MenuRunner mid-dispatch, freeing the SubmenuView while Hide() is still on the
// stack.
// -----------------------------------------------------------------------------

namespace {

// Destroys the owning MenuRunnerImpl when the menu host widget is hidden.
// Models a platform activation/visibility handler closing the browser UI that
// owns the context menu (the same hazard the in-tree comment at
// menu_host.cc documents for the symmetric ShowInactive() path).
class ReleaseOnHostHidden : public WidgetObserver {
 public:
  explicit ReleaseOnHostHidden(internal::MenuRunnerImpl* runner)
      : runner_(runner) {}

  void OnWidgetVisibilityChanged(Widget* widget, bool visible) override {
    if (visible || fired_) {
      return;
    }
    fired_ = true;
    widget->RemoveObserver(this);
    // Full production destruction chain:
    //   MenuRunnerImpl::Release -> Cancel(kDestroyed) -> ExitMenu ->
    //   OnMenuClosed -> delete this -> ~MenuItemView -> ~SubmenuView.
    runner_->Release();
  }

  bool fired() const { return fired_; }

 private:
  raw_ptr<internal::MenuRunnerImpl, DisableDanglingPtrDetection> runner_;
  bool fired_ = false;
};

class ReleaseOnMenuClosedDelegate : public TestMenuDelegate {
 public:
  ReleaseOnMenuClosedDelegate() = default;
  ReleaseOnMenuClosedDelegate(const ReleaseOnMenuClosedDelegate&) = delete;
  ReleaseOnMenuClosedDelegate& operator=(const ReleaseOnMenuClosedDelegate&) =
      delete;
  ~ReleaseOnMenuClosedDelegate() override = default;

  void set_menu_runner(std::unique_ptr<MenuRunner> runner) {
    runner_ = std::move(runner);
  }

  MenuRunner* menu_runner() { return runner_.get(); }

  void OnMenuClosed(MenuItemView* menu) override {
    TestMenuDelegate::OnMenuClosed(menu);
    runner_.reset();
  }

 private:
  std::unique_ptr<MenuRunner> runner_;
};

}  // namespace

// SubmenuView::Hide() calls host_->HideMenuHost() which invokes Widget::Hide(),
// synchronously notifying WidgetObservers. If an observer destroys the
// MenuRunner, ~SubmenuView frees `this`. Hide() then resumes at the next line
// and reads this->parent_menu_item_ via GetMenuItem(), then
// this->scroll_animator_ — both from freed storage.
//
// On ASAN builds this test is expected to report heap-use-after-free with
// SubmenuView::Hide() on both the use and free stacks.
TEST_F(MenuRunnerImplTest, SubmenuHideUseAfterFreeViaWidgetHide) {
  internal::MenuRunnerImpl* menu_runner =
      internal::MenuRunnerImpl::Create(CreateMenuItemView());
  menu_runner->RunMenuAt(owner(), nullptr, gfx::Rect(),
                         MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone, 0);

  SubmenuView* submenu = menu_item_view()->GetSubmenu();
  ASSERT_TRUE(submenu);
  ASSERT_TRUE(submenu->IsShowing());
  Widget* host = submenu->GetWidget();
  ASSERT_TRUE(host);

  ReleaseOnHostHidden observer(menu_runner);
  host->AddObserver(&observer);

  // The fixture's raw_ptr to the root MenuItemView will dangle once the runner
  // is released inside the observer; clear it up-front.
  ResetMenuItemView();

  // Enters the vulnerable function. host_->HideMenuHost() -> Widget::Hide() ->
  // OnWidgetVisibilityChanged -> Release() -> ... -> ~SubmenuView frees `this`;
  // execution resumes at GetMenuItem() / scroll_animator_->is_scrolling() with
  // a freed `this`.
  submenu->Hide();

  // Only reached if Hide() has been hardened with a liveness re-check.
  EXPECT_TRUE(observer.fired());
}

// Verifies that when a MenuDelegate resets its MenuRunner inside OnMenuClosed
// while MenuController::SetSelection / MenuItemView::SetSelected is active on
// the stack, MenuRunnerImpl destruction (and thus MenuItemView destruction) is
// deferred until the active MenuController stack unwinds.
TEST_F(MenuRunnerTest,
       ReleaseInOnMenuClosedDuringSetSelectedDefersDestruction) {
  ReleaseOnMenuClosedDelegate delegate;
  auto root = std::make_unique<TestMenuItemView>(&delegate);
  MenuItemView* item1 = root->AppendMenuItem(TestCommandIds::kItem1, u"One");
  root->AppendMenuItem(TestCommandIds::kItem2, u"Two");
  ViewTracker item_tracker(item1);

  delegate.set_menu_runner(std::make_unique<MenuRunner>(std::move(root), 0));
  delegate.menu_runner()->RunMenuAt(
      /*parent=*/owner(), /*button_controller=*/nullptr, /*bounds=*/{},
      /*anchor=*/MenuAnchorPosition::kTopLeft,
      /*source_type=*/ui::mojom::MenuSourceType::kNone);

  bool selection_event_fired = false;
  item1->GetViewAccessibility().set_accessibility_events_callback(
      base::BindLambdaForTesting([&](const ui::AXPlatformNodeDelegate*,
                                     const ax::mojom::Event event_type) {
        if (event_type != ax::mojom::Event::kSelection ||
            selection_event_fired) {
          return;
        }
        selection_event_fired = true;
        MenuController::GetActiveInstance()->Cancel(
            MenuController::ExitType::kAll);
        // MenuItemView::SetSelected is still on the call stack, so `item1`
        // must remain alive until MenuController::SetSelection unwinds.
        EXPECT_NE(nullptr, item_tracker.view());
      }));

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  generator.PressKey(ui::VKEY_DOWN, 0);

  EXPECT_TRUE(selection_event_fired);
  EXPECT_EQ(1, delegate.on_menu_closed_called());
  EXPECT_EQ(nullptr, delegate.menu_runner());
  EXPECT_EQ(nullptr, item_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

namespace {

// Records the last MenuItemView that fired a kTextChanged accessibility event.
// MenuItemViews fire this event synchronously when inserted into a showing
// menu, which is where assistive technology may react (crbug.com/577364358).
class MenuItemTextChangedRecorder : public AXUpdateObserver {
 public:
  MenuItemTextChangedRecorder() {
    observation_.Observe(AXUpdateNotifier::Get());
  }

  View* last_item() { return last_item_.view(); }

  // AXUpdateObserver:
  void OnViewEvent(View* view, ax::mojom::Event event_type) override {
    if (event_type == ax::mojom::Event::kTextChanged &&
        IsViewClass<MenuItemView>(view)) {
      last_item_.SetView(view);
    }
  }

 private:
  ViewTracker last_item_;
  base::ScopedObservation<AXUpdateNotifier, AXUpdateObserver> observation_{
      this};
};

// A SimpleMenuModel that runs a callback the first time MayHaveMnemonicsAt()
// is called after the callback is set, modeling code reacting synchronously
// while MenuModelAdapter::BuildMenu() is on the stack.
class OnItemAddedMenuModel : public ui::SimpleMenuModel {
 public:
  OnItemAddedMenuModel() : ui::SimpleMenuModel(/*delegate=*/nullptr) {
    AddItem(TestCommandIds::kItem1, u"One");
    AddItem(TestCommandIds::kItem2, u"Two");
  }

  void set_on_item_added(base::OnceClosure callback) {
    on_item_added_ = std::move(callback);
  }

  bool fired() const { return fired_; }

  // ui::SimpleMenuModel:
  bool MayHaveMnemonicsAt(size_t index) const override {
    if (on_item_added_) {
      fired_ = true;
      std::move(on_item_added_).Run();
    }
    return ui::SimpleMenuModel::MayHaveMnemonicsAt(index);
  }

 private:
  mutable base::OnceClosure on_item_added_;
  mutable bool fired_ = false;
};

// Runs a one-shot callback the first time a child is added to the observed
// view (e.g. SubmenuView during MenuItemView::AddMenuItemAt()), and counts
// total child additions.
class ChildAddedCallbackObserver : public ViewObserver {
 public:
  ChildAddedCallbackObserver(View* view, base::OnceClosure callback)
      : callback_(std::move(callback)) {
    observation_.Observe(view);
  }
  ChildAddedCallbackObserver(const ChildAddedCallbackObserver&) = delete;
  ChildAddedCallbackObserver& operator=(const ChildAddedCallbackObserver&) =
      delete;

  int added_count() const { return added_count_; }

  // ViewObserver:
  void OnChildViewAdded(View* observed_view, View* child) override {
    ++added_count_;
    if (callback_) {
      std::move(callback_).Run();
    }
  }

  void OnViewIsDeleting(View* observed_view) override { observation_.Reset(); }

 private:
  base::OnceClosure callback_;
  int added_count_ = 0;
  base::ScopedObservation<View, ViewObserver> observation_{this};
};

// Runs a one-shot callback the first time a child is removed from the observed
// view (e.g. SubmenuView during MenuItemView::RemoveAllMenuItems()).
class ChildRemovedCallbackObserver : public ViewObserver {
 public:
  ChildRemovedCallbackObserver(View* view, base::OnceClosure callback)
      : callback_(std::move(callback)) {
    observation_.Observe(view);
  }
  ChildRemovedCallbackObserver(const ChildRemovedCallbackObserver&) = delete;
  ChildRemovedCallbackObserver& operator=(const ChildRemovedCallbackObserver&) =
      delete;

  // ViewObserver:
  void OnChildViewRemoved(View* observed_view, View* child) override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

  void OnViewIsDeleting(View* observed_view) override { observation_.Reset(); }

 private:
  base::OnceClosure callback_;
  base::ScopedObservation<View, ViewObserver> observation_{this};
};

}  // namespace

// Regression test for crbug.com/577364358. Releasing the MenuRunner while
// MenuModelAdapter::BuildMenu() rebuilds the showing menu must not destroy the
// menu (or the MenuModelAdapter) until the rebuild has finished.
TEST_F(MenuRunnerTest, ReleaseDuringRebuildOfShowingMenuDefersDestruction) {
  ui::SimpleMenuModel model(/*delegate=*/nullptr);
  model.AddItem(TestCommandIds::kItem1, u"One");
  model.AddItem(TestCommandIds::kItem2, u"Two");
  auto runner = std::make_unique<MenuRunner>(&model, /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  SubmenuView* submenu =
      MenuController::GetActiveInstance()->GetSelectedMenuItem()->GetSubmenu();
  ASSERT_NE(nullptr, submenu);

  MenuItemTextChangedRecorder recorder;
  ViewTracker item_tracker;
  bool callback_called = false;
  ChildAddedCallbackObserver observer(
      submenu, base::BindLambdaForTesting([&] {
        callback_called = true;
        // The item that was just inserted into the showing menu.
        item_tracker.SetView(recorder.last_item());
        ASSERT_NE(nullptr, item_tracker.view());
        runner.reset();
        // MenuModelAdapter::BuildMenu() is still on the call stack, so the item
        // must remain alive.
        EXPECT_NE(nullptr, item_tracker.view());
        // The released menu no longer observes the model.
        EXPECT_EQ(nullptr, model.menu_model_delegate());
      }));

  ASSERT_TRUE(model.menu_model_delegate());
  model.menu_model_delegate()->OnMenuStructureChanged();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(nullptr, runner);
  // The deferred destruction happens once the rebuild has unwound.
  EXPECT_EQ(nullptr, item_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
  EXPECT_EQ(nullptr, model.menu_model_delegate());
}

// Like the above, but the menu is canceled (e.g. because its owner window was
// deactivated) rather than released, and the MenuRunner is then released from
// the menu closed callback, like EditableCombobox does.
TEST_F(MenuRunnerTest, CancelDuringRebuildOfShowingMenuDefersDestruction) {
  ui::SimpleMenuModel model(/*delegate=*/nullptr);
  model.AddItem(TestCommandIds::kItem1, u"One");
  model.AddItem(TestCommandIds::kItem2, u"Two");
  std::unique_ptr<MenuRunner> runner;
  runner = std::make_unique<MenuRunner>(
      &model, /*run_types=*/0,
      base::BindLambdaForTesting([&runner] { runner.reset(); }));
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  SubmenuView* submenu =
      MenuController::GetActiveInstance()->GetSelectedMenuItem()->GetSubmenu();
  ASSERT_NE(nullptr, submenu);

  MenuItemTextChangedRecorder recorder;
  ViewTracker item_tracker;
  bool callback_called = false;
  ChildAddedCallbackObserver observer(
      submenu, base::BindLambdaForTesting([&] {
        callback_called = true;
        // The item that was just inserted into the showing menu.
        item_tracker.SetView(recorder.last_item());
        ASSERT_NE(nullptr, item_tracker.view());
        MenuController::GetActiveInstance()->Cancel(
            MenuController::ExitType::kAll);
        // The menu closed callback released the MenuRunner, but
        // MenuModelAdapter::BuildMenu() is still on the call stack, so the item
        // must remain alive.
        EXPECT_EQ(nullptr, runner);
        EXPECT_NE(nullptr, item_tracker.view());
      }));

  ASSERT_TRUE(model.menu_model_delegate());
  model.menu_model_delegate()->OnMenuStructureChanged();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(nullptr, item_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
  EXPECT_EQ(nullptr, model.menu_model_delegate());
}

// Regression test for crbug.com/580863747.
TEST_F(MenuRunnerTest, DestroyAdapterDuringRebuildOfShowingMenuCrashes) {
  OnItemAddedMenuModel model;
  auto adapter = std::make_unique<MenuModelAdapter>(&model);
  std::unique_ptr<MenuItemView> menu_view = adapter->CreateMenu();
  MenuItemView* const raw_menu_view = menu_view.get();
  auto runner =
      std::make_unique<MenuRunner>(std::move(menu_view), /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, gfx::Rect(),
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  model.set_on_item_added(base::BindLambdaForTesting([&] {
    runner.reset();
    adapter.reset();
  }));

  EXPECT_CHECK_DEATH_WITH(adapter->BuildMenu(raw_menu_view),
                          "Check failed: !is_building_");
}

// Regression test for crbug.com/580872380.
TEST_F(MenuRunnerTest, ReentrantRebuildOfShowingMenuCrashes) {
  OnItemAddedMenuModel model;
  auto adapter = std::make_unique<MenuModelAdapter>(&model);
  std::unique_ptr<MenuItemView> menu_view = adapter->CreateMenu();
  auto runner =
      std::make_unique<MenuRunner>(std::move(menu_view), /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, gfx::Rect(),
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  model.set_on_item_added(base::BindLambdaForTesting(
      [&] { model.menu_model_delegate()->OnMenuStructureChanged(); }));

  ASSERT_TRUE(model.menu_model_delegate());
  EXPECT_CHECK_DEATH_WITH(model.menu_model_delegate()->OnMenuStructureChanged(),
                          "Check failed: !is_building_");
}

// Regression test for crbug.com/594101047. Re-entrantly canceling and releasing
// the MenuRunner while MenuModelAdapter::BuildMenu() is removing existing items
// must abort the rebuild cleanly instead of calling BuildMenuImpl() with a null
// model.
TEST_F(MenuRunnerTest, CancelDuringRemoveAllMenuItemsInRebuild) {
  ui::SimpleMenuModel model(/*delegate=*/nullptr);
  model.AddItem(TestCommandIds::kItem1, u"One");
  model.AddItem(TestCommandIds::kItem2, u"Two");

  std::unique_ptr<MenuRunner> runner;
  runner = std::make_unique<MenuRunner>(
      &model, /*run_types=*/0,
      base::BindLambdaForTesting([&runner] { runner.reset(); }));
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  SubmenuView* submenu =
      MenuController::GetActiveInstance()->GetSelectedMenuItem()->GetSubmenu();
  ASSERT_NE(nullptr, submenu);
  ViewTracker submenu_tracker(submenu);

  bool callback_called = false;
  ChildRemovedCallbackObserver observer(
      submenu, base::BindLambdaForTesting([&] {
        callback_called = true;
        MenuController::GetActiveInstance()->Cancel(
            MenuController::ExitType::kAll);
        EXPECT_EQ(nullptr, runner);
        EXPECT_NE(nullptr, submenu_tracker.view());
        EXPECT_EQ(nullptr, model.menu_model_delegate());
      }));

  ASSERT_TRUE(model.menu_model_delegate());
  model.menu_model_delegate()->OnMenuStructureChanged();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(nullptr, submenu_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
  EXPECT_EQ(nullptr, model.menu_model_delegate());
}

// Regression test for crbug.com/594101047. Once the MenuRunner is released
// during BuildMenuImpl(), MenuModelAdapter should stop reading the model and
// inserting further items.
TEST_F(MenuRunnerTest, ReleaseDuringRebuildStopsIteratingModel) {
  ui::SimpleMenuModel model(/*delegate=*/nullptr);
  model.AddItem(TestCommandIds::kItem1, u"One");
  model.AddItem(TestCommandIds::kItem2, u"Two");
  auto runner = std::make_unique<MenuRunner>(&model, /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  SubmenuView* submenu =
      MenuController::GetActiveInstance()->GetSelectedMenuItem()->GetSubmenu();
  ASSERT_NE(nullptr, submenu);
  ViewTracker submenu_tracker(submenu);

  bool callback_called = false;
  ChildAddedCallbackObserver observer(
      submenu, base::BindLambdaForTesting([&] {
        callback_called = true;
        runner.reset();
        ASSERT_NE(nullptr, submenu_tracker.view());
        EXPECT_EQ(1u, submenu_tracker.view()->children().size());
      }));

  ASSERT_TRUE(model.menu_model_delegate());
  model.menu_model_delegate()->OnMenuStructureChanged();

  // Only the first item should have been inserted before aborting.
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(1, observer.added_count());
  EXPECT_EQ(nullptr, submenu_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

// Regression test for crbug.com/594101047. A MenuRunner that takes ownership of
// a caller-created MenuModelAdapter must detach it immediately on release and
// defer its destruction until an in-progress BuildMenu() unwinds.
TEST_F(MenuRunnerTest, OwnedDelegateDeferredDestructionDuringRebuild) {
  ui::SimpleMenuModel model(/*delegate=*/nullptr);
  model.AddItem(TestCommandIds::kItem1, u"One");
  model.AddItem(TestCommandIds::kItem2, u"Two");

  std::unique_ptr<MenuRunner> runner;
  auto adapter = std::make_unique<MenuModelAdapter>(
      &model, base::BindLambdaForTesting([&runner] { runner.reset(); }));
  std::unique_ptr<MenuItemView> menu_view = adapter->CreateMenu();
  SubmenuView* submenu = menu_view->GetSubmenu();
  ASSERT_NE(nullptr, submenu);
  ViewTracker submenu_tracker(submenu);

  runner = std::make_unique<MenuRunner>(std::move(menu_view), /*run_types=*/0,
                                        std::move(adapter));
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  bool callback_called = false;
  ChildRemovedCallbackObserver observer(
      submenu, base::BindLambdaForTesting([&] {
        callback_called = true;
        MenuController::GetActiveInstance()->Cancel(
            MenuController::ExitType::kAll);
        EXPECT_EQ(nullptr, runner);
        EXPECT_NE(nullptr, submenu_tracker.view());
        EXPECT_EQ(nullptr, model.menu_model_delegate());
      }));

  ASSERT_TRUE(model.menu_model_delegate());
  model.menu_model_delegate()->OnMenuStructureChanged();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(nullptr, submenu_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
  EXPECT_EQ(nullptr, model.menu_model_delegate());
}

// Regression test for crbug.com/594101047. Releasing a 2-arg MenuRunner (whose
// MenuModelAdapter is caller-owned) during BuildMenuImpl() swaps the menu's
// delegate without calling OnMenuReleased(); MenuModelAdapter must still stop
// iterating the model and mutating the released menu.
TEST_F(MenuRunnerTest, ReleaseUnownedDelegateRunnerDuringRebuildStopsRebuild) {
  ui::SimpleMenuModel model(/*delegate=*/nullptr);
  model.AddItem(TestCommandIds::kItem1, u"One");
  model.AddItem(TestCommandIds::kItem2, u"Two");

  auto adapter = std::make_unique<MenuModelAdapter>(&model);
  std::unique_ptr<MenuItemView> menu_view = adapter->CreateMenu();
  SubmenuView* submenu = menu_view->GetSubmenu();
  ASSERT_NE(nullptr, submenu);
  ViewTracker submenu_tracker(submenu);

  auto runner =
      std::make_unique<MenuRunner>(std::move(menu_view), /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  bool callback_called = false;
  ChildAddedCallbackObserver observer(
      submenu, base::BindLambdaForTesting([&] {
        callback_called = true;
        runner.reset();
        ASSERT_NE(nullptr, submenu_tracker.view());
        EXPECT_EQ(1u, submenu_tracker.view()->children().size());
      }));

  ASSERT_TRUE(model.menu_model_delegate());
  model.menu_model_delegate()->OnMenuStructureChanged();

  // Only the first item should have been inserted before aborting on the
  // delegate swap, even though `adapter` is still attached to `model`.
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(1, observer.added_count());
  EXPECT_EQ(adapter.get(), model.menu_model_delegate());
  EXPECT_EQ(nullptr, submenu_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

// Regression test for crbug.com/594101047. Destroying both the MenuRunner and
// the ui::MenuModel synchronously during item insertion (AddMenuItemAt) must
// not dereference the freed model in AddMenuItemFromModelAt() or
// BuildMenuImpl().
TEST_F(MenuRunnerTest, DestroyModelDuringItemInsertionInRebuild) {
  auto model = std::make_unique<ui::SimpleMenuModel>(/*delegate=*/nullptr);
  model->AddItem(TestCommandIds::kItem1, u"One");
  model->AddItem(TestCommandIds::kItem2, u"Two");

  auto runner = std::make_unique<MenuRunner>(model.get(), /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  SubmenuView* submenu =
      MenuController::GetActiveInstance()->GetSelectedMenuItem()->GetSubmenu();
  ASSERT_NE(nullptr, submenu);
  ViewTracker submenu_tracker(submenu);

  bool callback_called = false;
  ChildAddedCallbackObserver observer(submenu, base::BindLambdaForTesting([&] {
                                        callback_called = true;
                                        runner.reset();
                                        model.reset();
                                        EXPECT_NE(nullptr,
                                                  submenu_tracker.view());
                                      }));

  ASSERT_TRUE(model->menu_model_delegate());
  model->menu_model_delegate()->OnMenuStructureChanged();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(nullptr, runner);
  EXPECT_EQ(nullptr, model);
  EXPECT_EQ(nullptr, submenu_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

namespace {

// Mirrors `BookmarkMenuController`'s ownership model for `FOR_DROP` menus: owns
// the `MenuRunner` (and thus the `MenuItemView` tree) as well as any nested
// context menu runner, and destroys them synchronously in `GetDropCallback()`
// (for_drop path) and `OnMenuClosed()`.
class SelfDeletingForDropDelegate : public TestMenuDelegate {
 public:
  void set_menu_runner(std::unique_ptr<MenuRunner> runner) {
    runner_ = std::move(runner);
  }
  MenuRunner* menu_runner() { return runner_.get(); }
  void set_nested_menu_runner(std::unique_ptr<MenuRunner> runner) {
    nested_runner_ = std::move(runner);
  }
  MenuRunner* nested_menu_runner() { return nested_runner_.get(); }
  void set_submenu_tracker(ViewTracker* tracker) { submenu_tracker_ = tracker; }
  void set_nested_item_tracker(ViewTracker* tracker) {
    nested_item_tracker_ = tracker;
  }

  ui::mojom::DragOperation GetDropOperation(MenuItemView* item,
                                            const ui::DropTargetEvent& event,
                                            DropPosition* position) override {
    *position = DropPosition::kAfter;
    return ui::mojom::DragOperation::kCopy;
  }

  views::View::DropCallback GetDropCallback(
      MenuItemView* menu,
      DropPosition position,
      const ui::DropTargetEvent& event) override {
    auto cb = TestMenuDelegate::GetDropCallback(menu, position, event);
    runner_.reset();
    if (submenu_tracker_) {
      EXPECT_NE(nullptr, submenu_tracker_->view());
    }
    return cb;
  }

  void OnMenuClosed(MenuItemView* menu) override {
    TestMenuDelegate::OnMenuClosed(menu);
    nested_runner_.reset();
    if (nested_item_tracker_) {
      EXPECT_NE(nullptr, nested_item_tracker_->view());
    }
    runner_.reset();
  }

 private:
  std::unique_ptr<MenuRunner> runner_;
  std::unique_ptr<MenuRunner> nested_runner_;
  raw_ptr<ViewTracker> submenu_tracker_ = nullptr;
  raw_ptr<ViewTracker> nested_item_tracker_ = nullptr;
};

class CallbackMenuDelegate : public TestMenuDelegate {
 public:
  void set_execute_command_callback(base::OnceClosure callback) {
    execute_command_callback_ = std::move(callback);
  }
  void set_on_menu_closed_callback(base::OnceClosure callback) {
    on_menu_closed_callback_ = std::move(callback);
  }

  void ExecuteCommand(int id) override {
    TestMenuDelegate::ExecuteCommand(id);
    if (execute_command_callback_) {
      std::move(execute_command_callback_).Run();
    }
  }

  void OnMenuClosed(MenuItemView* menu) override {
    TestMenuDelegate::OnMenuClosed(menu);
    if (on_menu_closed_callback_) {
      std::move(on_menu_closed_callback_).Run();
    }
  }

 private:
  base::OnceClosure execute_command_callback_;
  base::OnceClosure on_menu_closed_callback_;
};

}  // namespace

TEST_F(MenuRunnerTest,
       ForDropCancelDuringDragUpdatedActiveDescendantDefersDestruction) {
  SelfDeletingForDropDelegate delegate;
  auto root = std::make_unique<TestMenuItemView>(&delegate);
  MenuItemView* item1 = root->AppendMenuItem(TestCommandIds::kItem1, u"One");

  delegate.set_menu_runner(
      std::make_unique<MenuRunner>(std::move(root), MenuRunner::FOR_DROP));
  delegate.menu_runner()->RunMenuAt(owner(), /*button_controller=*/nullptr,
                                    gfx::Rect(), MenuAnchorPosition::kTopLeft,
                                    ui::mojom::MenuSourceType::kNone);

  SubmenuView* submenu = item1->GetParentMenuItem()->GetSubmenu();
  ViewTracker submenu_tracker(submenu);

  bool active_descendant_fired = false;
  submenu->GetViewAccessibility().set_accessibility_events_callback(
      base::BindLambdaForTesting([&](const ui::AXPlatformNodeDelegate*,
                                     const ax::mojom::Event event_type) {
        if (event_type != ax::mojom::Event::kActiveDescendantChanged ||
            active_descendant_fired) {
          return;
        }
        active_descendant_fired = true;
        MenuController::GetActiveInstance()->Cancel(
            MenuController::ExitType::kAll);
        EXPECT_NE(nullptr, submenu_tracker.view());
      }));

  ui::OSExchangeData drop_data;
  const gfx::PointF location(item1->bounds().CenterPoint());
  const ui::DropTargetEvent target_event(drop_data, location, location,
                                         ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(ui::DragDropTypes::DRAG_NONE, submenu->OnDragUpdated(target_event));
  EXPECT_TRUE(active_descendant_fired);
  EXPECT_EQ(nullptr, submenu_tracker.view());
}

TEST_F(MenuRunnerTest,
       ForDropReleaseInGetDropCallbackDefersDestructionUntilUnwind) {
  SelfDeletingForDropDelegate delegate;
  auto root = std::make_unique<TestMenuItemView>(&delegate);
  MenuItemView* item1 = root->AppendMenuItem(TestCommandIds::kItem1, u"One");

  delegate.set_menu_runner(
      std::make_unique<MenuRunner>(std::move(root), MenuRunner::FOR_DROP));
  delegate.menu_runner()->RunMenuAt(owner(), /*button_controller=*/nullptr,
                                    gfx::Rect(), MenuAnchorPosition::kTopLeft,
                                    ui::mojom::MenuSourceType::kNone);

  SubmenuView* submenu = item1->GetParentMenuItem()->GetSubmenu();
  ViewTracker submenu_tracker(submenu);
  delegate.set_submenu_tracker(&submenu_tracker);

  ui::OSExchangeData drop_data;
  const gfx::PointF location(item1->bounds().CenterPoint());
  const ui::DropTargetEvent target_event(drop_data, location, location,
                                         ui::DragDropTypes::DRAG_COPY);
  ASSERT_NE(ui::DragDropTypes::DRAG_NONE, submenu->OnDragUpdated(target_event));

  auto drop_cb = submenu->GetDropCallback(target_event);
  ASSERT_TRUE(drop_cb);
  EXPECT_EQ(nullptr, submenu_tracker.view());

  ui::mojom::DragOperation output_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(target_event, output_op,
                         /*drag_image_layer_owner=*/nullptr);
  EXPECT_TRUE(delegate.is_drop_performed());
}

// Verifies that `RunMenuAt()` defers `MenuRunnerImpl` destruction and returns
// safely when canceling an active `FOR_DROP` menu synchronously destroys the
// nested `MenuRunner` (mirroring `BookmarkMenuController` destroying its owned
// `BookmarkContextMenu` in `OnMenuClosed()`).
TEST_F(MenuRunnerTest, RunMenuAtReentrantDestructionDuringCancelNested) {
  SelfDeletingForDropDelegate drop_delegate;
  TestMenuDelegate nested_delegate;

  auto drop_root = std::make_unique<TestMenuItemView>(&drop_delegate);
  drop_root->AppendMenuItem(TestCommandIds::kItem1, u"One");
  drop_delegate.set_menu_runner(
      std::make_unique<MenuRunner>(std::move(drop_root), MenuRunner::FOR_DROP));
  drop_delegate.menu_runner()->RunMenuAt(owner(), /*button_controller=*/nullptr,
                                         {}, MenuAnchorPosition::kTopLeft,
                                         ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(drop_delegate.menu_runner()->IsRunning());

  auto nested_root = std::make_unique<TestMenuItemView>(&nested_delegate);
  MenuItemView* nested_item =
      nested_root->AppendMenuItem(TestCommandIds::kItem1, u"Nested");
  ViewTracker nested_item_tracker(nested_item);
  drop_delegate.set_nested_item_tracker(&nested_item_tracker);
  drop_delegate.set_nested_menu_runner(std::make_unique<MenuRunner>(
      std::move(nested_root), MenuRunner::IS_NESTED));

  drop_delegate.nested_menu_runner()->RunMenuAt(
      owner(), /*button_controller=*/nullptr, {}, MenuAnchorPosition::kTopLeft,
      ui::mojom::MenuSourceType::kNone);

  EXPECT_EQ(nullptr, drop_delegate.nested_menu_runner());
  EXPECT_EQ(nullptr, drop_delegate.menu_runner());
  EXPECT_EQ(nullptr, nested_item_tracker.view());
  EXPECT_EQ(1, drop_delegate.on_menu_closed_called());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

// Verifies that `RunMenuAt()` defers `MenuRunnerImpl` destruction and returns
// safely when canceling an active non-drop menu via
// `MenuController::CancelAllActive()` synchronously destroys a new `FOR_DROP`
// `MenuRunner`.
TEST_F(MenuRunnerTest, RunMenuAtReentrantDestructionDuringCancelForDrop) {
  CallbackMenuDelegate old_delegate;
  auto old_root = std::make_unique<TestMenuItemView>(&old_delegate);
  old_root->AppendMenuItem(TestCommandIds::kItem1, u"Old");
  auto old_runner =
      std::make_unique<MenuRunner>(std::move(old_root), /*run_types=*/0);
  old_runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                        MenuAnchorPosition::kTopLeft,
                        ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(old_runner->IsRunning());

  TestMenuDelegate drop_delegate;
  auto drop_root = std::make_unique<TestMenuItemView>(&drop_delegate);
  MenuItemView* drop_item =
      drop_root->AppendMenuItem(TestCommandIds::kItem1, u"Drop");
  ViewTracker drop_item_tracker(drop_item);
  auto drop_runner =
      std::make_unique<MenuRunner>(std::move(drop_root), MenuRunner::FOR_DROP);

  old_delegate.set_on_menu_closed_callback(base::BindLambdaForTesting([&] {
    drop_runner.reset();
    // `RunMenuAt()` is still on the stack, so the runner and its menu items
    // must remain alive until `RunMenuAt()` unwinds.
    EXPECT_NE(nullptr, drop_item_tracker.view());
  }));

  drop_runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                         MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);

  EXPECT_EQ(nullptr, drop_runner);
  EXPECT_EQ(nullptr, drop_item_tracker.view());
  EXPECT_EQ(1, old_delegate.on_menu_closed_called());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

// Verifies that releasing the `MenuRunner` inside `ExecuteCommand()` defers
// `MenuRunnerImpl` destruction until `OnMenuClosed()` unwinds and skips
// invoking `MenuDelegate::OnMenuClosed()` on the released runner.
TEST_F(MenuRunnerTest, ReleaseInExecuteCommandDefersDestruction) {
#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  CallbackMenuDelegate delegate;
  auto root = std::make_unique<TestMenuItemView>(&delegate);
  MenuItemView* item = root->AppendMenuItem(TestCommandIds::kItem1, u"One");
  ViewTracker item_tracker(item);
  auto runner = std::make_unique<MenuRunner>(std::move(root), /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  delegate.set_execute_command_callback(base::BindLambdaForTesting([&] {
    runner.reset();
    // `OnMenuClosed()` is still on the stack, so the runner and its menu items
    // must remain alive until unwind.
    EXPECT_NE(nullptr, item_tracker.view());
  }));

  ui::test::EventGenerator generator(GetContext(), owner()->GetNativeWindow());
  generator.PressKey(ui::VKEY_DOWN, 0);
  generator.PressKey(ui::VKEY_RETURN, 0);
  views::test::WaitForMenuClosureAnimation();

  EXPECT_EQ(nullptr, runner);
  EXPECT_EQ(nullptr, item_tracker.view());
  EXPECT_EQ(TestCommandIds::kItem1, delegate.execute_command_id());
  EXPECT_EQ(0, delegate.on_menu_closed_called());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

}  // namespace views::test
