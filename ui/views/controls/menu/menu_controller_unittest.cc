// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/menu_controller.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/ax_platform_for_test.h"
#include "ui/accessibility/platform/ax_platform_node.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/base/owned_window_anchor.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/scoped_time.h"
#include "ui/base/ui_base_types.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/screen_base.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_handler.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/test/test_event_handler.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/ax_update_observer.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/menu_button.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/controls/menu/menu_config.h"
#include "ui/views/controls/menu/menu_controller_delegate.h"
#include "ui/views/controls/menu/menu_delegate.h"
#include "ui/views/controls/menu/menu_host.h"
#include "ui/views/controls/menu/menu_host_root_view.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_scroll_view_container.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/menu_test_utils.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/root_view.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_utils.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if defined(USE_AURA)
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/drag_drop_client_observer.h"
#include "ui/aura/null_window_targeter.h"
#include "ui/aura/scoped_window_targeter.h"
#include "ui/aura/test/test_window_delegate.h"
#include "ui/aura/test/test_windows.h"
#include "ui/aura/window.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/events/gesture_detection/gesture_configuration.h"
#include "ui/views/controls/menu/menu_pre_target_handler.h"
#include "ui/views/rect_based_targeting_utils.h"
#include "ui/wm/core/base_focus_rules.h"
#include "ui/wm/core/focus_controller.h"
#include "ui/wm/public/activation_client.h"
#endif

#if BUILDFLAG(SUPPORTS_OZONE_X11)
#include "ui/events/test/events_test_utils_x11.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_closure_animation_mac.h"
#endif

namespace views {
namespace {

using ::ui::mojom::DragOperation;

constexpr MenuAnchorPosition kBubblePositions[] = {
    MenuAnchorPosition::kBubbleTopLeft,
    MenuAnchorPosition::kBubbleTopRight,
    MenuAnchorPosition::kBubbleLeft,
    MenuAnchorPosition::kBubbleRight,
    MenuAnchorPosition::kBubbleBottomLeft,
    MenuAnchorPosition::kBubbleBottomRight};

bool ShouldIgnoreScreenBoundsForMenus() {
#if BUILDFLAG(IS_OZONE)
  // Some platforms, such as Wayland, disallow client applications to manipulate
  // global screen coordinates, requiring menus to be positioned relative to
  // their parent windows. See comment in ozone_platform_wayland.cc.
  return !ui::OzonePlatform::GetInstance()
              ->GetPlatformProperties()
              .supports_global_screen_coordinates;
#else
  return false;
#endif
}

gfx::Size GetPreferredSizeForSubmenu(SubmenuView& submenu) {
  auto size = submenu.GetPreferredSize({});
  const auto insets = submenu.GetScrollViewContainer()->GetInsets();
  size.Enlarge(insets.width(), insets.height());
  return size;
}

// Registers an accessibility event callback for `target` on `view` and clears
// it on destruction if `view` is still alive.
class ScopedAXEventCallback {
 public:
  ScopedAXEventCallback(View* view,
                        ax::mojom::Event target,
                        base::RepeatingClosure callback,
                        bool once = true)
      : view_tracker_(view) {
    view->GetViewAccessibility().set_accessibility_events_callback(
        base::BindRepeating(
            [](ax::mojom::Event target, base::RepeatingClosure callback,
               bool once, bool* fired, const ui::AXPlatformNodeDelegate*,
               const ax::mojom::Event event_type) {
              if (event_type == target && (!once || !*fired)) {
                *fired = true;
                callback.Run();
              }
            },
            target, std::move(callback), once,
            base::Owned(std::make_unique<bool>(false))));
  }
  ScopedAXEventCallback(const ScopedAXEventCallback&) = delete;
  ScopedAXEventCallback& operator=(const ScopedAXEventCallback&) = delete;
  ~ScopedAXEventCallback() {
    if (View* view = view_tracker_.view()) {
      view->GetViewAccessibility().set_accessibility_events_callback(
          base::NullCallback());
    }
  }

 private:
  ViewTracker view_tracker_;
};

// Unfortunately a macro rather than a function, to work around ASSERT_ not
// working in non-void functions.
#define GET_CHILD_BUTTON(name, parent, index)                       \
  ASSERT_GT((parent)->children().size(), size_t{(index)});          \
  auto* const name = Button::AsButton((parent)->children()[index]); \
  ASSERT_NE(nullptr, name)

// Test implementation of MenuControllerDelegate that only reports the values
// called of OnMenuClosed.
class TestMenuControllerDelegate : public internal::MenuControllerDelegate {
 public:
  TestMenuControllerDelegate() = default;

  int on_menu_closed_called() const { return on_menu_closed_called_; }

  NotifyType on_menu_closed_notify_type() const {
    return on_menu_closed_notify_type_;
  }

  const MenuItemView* on_menu_closed_menu() const {
    return on_menu_closed_menu_;
  }

  int on_menu_closed_mouse_event_flags() const {
    return on_menu_closed_mouse_event_flags_;
  }

  // On a subsequent call to OnMenuClosed |controller| will be deleted.
  void set_on_menu_closed_callback(base::RepeatingClosure callback) {
    on_menu_closed_callback_ = std::move(callback);
  }

  // internal::MenuControllerDelegate:
  void OnMenuClosed(NotifyType type,
                    MenuItemView* menu,
                    int mouse_event_flags) override;
  void SiblingMenuCreated(MenuItemView* menu) override;

 private:
  // Number of times OnMenuClosed has been called.
  int on_menu_closed_called_ = 0;

  // The values passed on the last call of OnMenuClosed.
  NotifyType on_menu_closed_notify_type_ = NOTIFY_DELEGATE;
  raw_ptr<MenuItemView> on_menu_closed_menu_ = nullptr;
  int on_menu_closed_mouse_event_flags_ = 0;

  // Optional callback triggered during OnMenuClosed
  base::RepeatingClosure on_menu_closed_callback_;
};

void TestMenuControllerDelegate::OnMenuClosed(NotifyType type,
                                              MenuItemView* menu,
                                              int mouse_event_flags) {
  ++on_menu_closed_called_;
  on_menu_closed_notify_type_ = type;
  on_menu_closed_menu_ = menu;
  on_menu_closed_mouse_event_flags_ = mouse_event_flags;
  if (on_menu_closed_callback_) {
    on_menu_closed_callback_.Run();
  }
}

void TestMenuControllerDelegate::SiblingMenuCreated(MenuItemView* menu) {}

class TestEventHandler : public ui::EventHandler {
 public:
  TestEventHandler() = default;

  void OnTouchEvent(ui::TouchEvent* event) override {
    if (event->type() == ui::EventType::kTouchPressed) {
      ++outstanding_touches_;
    } else if (event->type() == ui::EventType::kTouchReleased ||
               event->type() == ui::EventType::kTouchCancelled) {
      --outstanding_touches_;
    }
  }

  int outstanding_touches() const { return outstanding_touches_; }

 private:
  int outstanding_touches_ = 0;
};

// A test widget that counts gesture events.
class GestureTestWidget : public Widget {
 public:
  GestureTestWidget() = default;

  void OnGestureEvent(ui::GestureEvent* event) override;

  int gesture_count() const { return gesture_count_; }

 private:
  int gesture_count_ = 0;
};

void GestureTestWidget::OnGestureEvent(ui::GestureEvent* event) {
  ++gesture_count_;
}

#if defined(USE_AURA)
// A DragDropClient which does not trigger a nested run loop. Instead a
// callback is triggered during StartDragAndDrop in order to allow testing.
class TestDragDropClient : public aura::client::DragDropClient {
 public:
  explicit TestDragDropClient(base::RepeatingClosure callback)
      : start_drag_and_drop_callback_(std::move(callback)) {}

  // aura::client::DragDropClient:
  DragOperation StartDragAndDrop(std::unique_ptr<ui::OSExchangeData> data,
                                 aura::Window* root_window,
                                 aura::Window* source_window,
                                 const gfx::Point& screen_location,
                                 int allowed_operations,
                                 ui::mojom::DragEventSource source) override;
#if BUILDFLAG(IS_LINUX)
  void UpdateDragImage(const gfx::ImageSkia& image,
                       const gfx::Vector2d& offset) override {}
#endif
  void DragCancel() override;
  bool IsDragDropInProgress() override;

  void AddObserver(aura::client::DragDropClientObserver* observer) override {}
  void RemoveObserver(aura::client::DragDropClientObserver* observer) override {
  }

 private:
  base::RepeatingClosure start_drag_and_drop_callback_;
  bool drag_in_progress_ = false;
};

DragOperation TestDragDropClient::StartDragAndDrop(
    std::unique_ptr<ui::OSExchangeData> data,
    aura::Window* root_window,
    aura::Window* source_window,
    const gfx::Point& screen_location,
    int allowed_operations,
    ui::mojom::DragEventSource source) {
  drag_in_progress_ = true;
  start_drag_and_drop_callback_.Run();
  return DragOperation::kNone;
}

void TestDragDropClient::DragCancel() {
  drag_in_progress_ = false;
}
bool TestDragDropClient::IsDragDropInProgress() {
  return drag_in_progress_;
}

#endif  // defined(USE_AURA)

// View which cancels the menu it belongs to on mouse press.
class CancelMenuOnMousePressView : public View {
  METADATA_HEADER(CancelMenuOnMousePressView, View)

 public:
  explicit CancelMenuOnMousePressView(base::WeakPtr<MenuController> controller)
      : controller_(controller) {}

  // View:
  bool OnMousePressed(const ui::MouseEvent& event) override;
  gfx::Size CalculatePreferredSize(
      const SizeBounds& /*available_size*/) const override;

 private:
  const base::WeakPtr<MenuController> controller_;
};

bool CancelMenuOnMousePressView::OnMousePressed(const ui::MouseEvent& event) {
  controller_->Cancel(MenuController::ExitType::kAll);
  return true;
}

gfx::Size CancelMenuOnMousePressView::CalculatePreferredSize(
    const SizeBounds& /*available_size*/) const {
  // This is needed to prevent the view from being "squashed" to zero height
  // when the menu which owns it is shown. In such state the logic which
  // determines if the menu contains the mouse press location doesn't work.
  return size();
}

BEGIN_METADATA(CancelMenuOnMousePressView)
END_METADATA

// Runs a callback the first time an accessibility event of `event_type` is
// observed on any view.
class CallbackOnAXEventObserver : public AXUpdateObserver {
 public:
  CallbackOnAXEventObserver(ax::mojom::Event event_type,
                            base::OnceClosure callback)
      : event_type_(event_type), callback_(std::move(callback)) {
    observation_.Observe(AXUpdateNotifier::Get());
  }

  bool fired() const { return !callback_; }

  // AXUpdateObserver:
  void OnViewEvent(View* view, ax::mojom::Event event_type) override {
    if (event_type == event_type_ && callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  const ax::mojom::Event event_type_;
  base::OnceClosure callback_;
  base::ScopedObservation<AXUpdateNotifier, AXUpdateObserver> observation_{
      this};
};

}  // namespace

struct MenuBoundsOptions {
  gfx::Rect anchor_bounds = gfx::Rect(500, 500, 10, 10);
  gfx::Rect monitor_bounds = gfx::Rect(0, 0, 1000, 1000);
  gfx::Size menu_size = gfx::Size(100, 150);
  MenuAnchorPosition menu_anchor = MenuAnchorPosition::kTopLeft;
  MenuItemView::MenuPosition menu_position =
      MenuItemView::MenuPosition::kBestFit;
};

struct CreateMenuOptions {
  raw_ptr<MenuItemView> item = nullptr;
  MenuAnchorPosition position = MenuAnchorPosition::kTopLeft;
  MenuController::MenuType menu_type = MenuController::MenuType::kNormal;
  bool show = true;
};

class MenuControllerTest : public ViewsTestBase,
                           public testing::WithParamInterface<bool> {
 public:
  MenuControllerTest() = default;

  // ViewsTestBase:
  void SetUp() override;
  void TearDown() override;
  std::unique_ptr<TestViewsDelegate> CreateTestViewsDelegate() override;

  void ReleaseTouchId(int id);

  void PressKey(ui::KeyboardCode key_code);

  void DispatchKey(ui::KeyboardCode key_code);

  void DispatchKeyWithFlags(ui::KeyboardCode key_code,
                            bool alt,
                            bool shift,
                            bool control_or_command,
                            bool caps_lock);

  gfx::Rect CalculateMenuBounds(const MenuBoundsOptions& options,
                                MenuItemView* menu_item = nullptr,
                                ui::OwnedWindowAnchor* anchor_out = nullptr);

  gfx::Rect CalculateBubbleMenuBoundsWithoutInsets(
      const MenuBoundsOptions& options,
      MenuItemView* menu_item = nullptr,
      ui::OwnedWindowAnchor* anchor_out = nullptr);

  MenuItemView::MenuPosition menu_item_actual_position() const {
    return menu_item_->actual_menu_position();
  }

  gfx::Rect CalculateExpectedMenuAnchorRect(MenuItemView* menu_item);

  MenuController::MenuOpenDirection GetChildMenuOpenDirectionAtDepth(
      size_t depth) const;

  void SetChildMenuOpenDirectionAtDepth(
      size_t depth,
      MenuController::MenuOpenDirection direction);

  void MenuChildrenChanged(MenuItemView* item);

  static MenuAnchorPosition AdjustAnchorPositionForRtl(
      MenuAnchorPosition position);

#if defined(USE_AURA)
  // Verifies that a non-nested menu fully closes when receiving an escape key.
  void TestAsyncEscapeKey();

  // Verifies that an open menu receives a cancel event, and closes.
  void TestCancelEvent();
#endif  // defined(USE_AURA)

  // Verifies the state of the |menu_controller_| before destroying it.
  void VerifyDragCompleteThenDestroy();

  // Sets up |menu_controller_delegate_| to be destroyed when OnMenuClosed is
  // called.
  void TestDragCompleteThenDestroyOnMenuClosed();

  // Tests destroying the active |menu_controller_| and replacing it with a new
  // active instance.
  void TestMenuControllerReplacementDuringDrag();

  // Tests that the menu does not destroy itself when canceled during a drag.
  void TestCancelAllDuringDrag();

  // Tests that destroying the menu during ViewsDelegate::ReleaseRef does not
  // cause a crash.
  void TestDestroyedDuringViewsRelease();

  void TestMenuFitsOnScreen(MenuAnchorPosition menu_anchor_position,
                            const gfx::Rect& monitor_bounds);

  void TestMenuFitsOnScreenSmallAnchor(MenuAnchorPosition menu_anchor_position,
                                       const gfx::Rect& monitor_bounds);

  void TestMenuFitsOnSmallScreen(MenuAnchorPosition menu_anchor_position,
                                 const gfx::Rect& monitor_bounds);

  // Given an onscreen menu `item` with screen bounds `parent_bounds`, verifies
  // that the submenu opened from `item` fits inside `monitor_bounds`.
  void TestSubmenuFitsOnScreen(MenuItemView* item,
                               const gfx::Rect& monitor_bounds,
                               const gfx::Rect& parent_bounds,
                               MenuAnchorPosition menu_anchor);

 protected:
  void SetPendingStateItem(MenuItemView* item, bool submenu_open = true);

  void SetState(MenuItemView* item);

  void SetSelectionImmediately(MenuItemView* item);

  void IncrementSelection();

  void DecrementSelection();

  void DestroyMenuControllerOnMenuClosed(TestMenuControllerDelegate* delegate);

  MenuItemView* FindInitialSelectableMenuItemDown(MenuItemView* parent);

  MenuItemView* FindInitialSelectableMenuItemUp(MenuItemView* parent);

  internal::MenuControllerDelegate* current_controller_delegate() {
    return menu_controller_->delegate();
  }

  bool showing() const { return menu_controller_->showing_; }

  MenuHost* menu_host_for_submenu(SubmenuView* submenu) {
    return submenu->host_;
  }

  MenuHostRootView* CreateMenuHostRootView(MenuHost* host);

  void MenuHostOnDragDropWillStart(MenuHost* host);

  void MenuHostOnDragDropCompleted(MenuHost* host);

  void SelectByChar(char16_t character);

  void SetDropMenuItem(MenuItemView* target,
                       MenuDelegate::DropPosition position);

  // Returns the current drop target from the MenuController.
  MenuItemView* GetDropTarget() const {
    return static_cast<MenuItemView*>(
        menu_controller_->drop_target_tracker_.view());
  }

  // Returns the current drop item from a SubmenuView.
  static MenuItemView* GetSubmenuDropItem(SubmenuView* submenu) {
    return submenu->drop_item_;
  }

  // Wrapper to access private UpdateEmptyMenusAndMetrics.
  static void UpdateEmptyMenusAndMetrics(MenuItemView* item) {
    item->UpdateEmptyMenusAndMetrics();
  }

  void SetComboboxType(MenuController::ComboboxType combobox_type);

  template <typename T>
  static T ConvertEvent(View* source, const T& event) {
    return T(event, source, source->GetWidget()->GetRootView());
  }

  // These functions expect `event` to be in coordinates of `source`.
  void SetSelectionOnPointerDown(SubmenuView* source,
                                 const ui::MouseEvent& event);
  bool ProcessMousePressed(SubmenuView* source, const ui::MouseEvent& event);
  bool ProcessMouseDragged(SubmenuView* source, const ui::MouseEvent& event);
  void ProcessMouseReleased(SubmenuView* source, const ui::MouseEvent& event);
  void ProcessMouseMoved(SubmenuView* source, const ui::MouseEvent& event);
  bool ProcessMouseWheel(SubmenuView* source, const ui::MouseWheelEvent& event);
  void ProcessGestureEvent(SubmenuView* source, const ui::GestureEvent& event);
  void ProcessTouchEvent(SubmenuView* source, const ui::TouchEvent& event);

  void Accept(MenuItemView* item, int event_flags);

  // Causes the |menu_controller_| to begin dragging. Use TestDragDropClient to
  // avoid nesting message loops.
  void StartDrag();

  void SetUpMenuControllerForCalculateBounds(const MenuBoundsOptions& options,
                                             MenuItemView* menu_item);

  void CreateMenu(const CreateMenuOptions& options = {});

  GestureTestWidget* owner() { return owner_.get(); }
  ui::test::EventGenerator* event_generator() { return event_generator_.get(); }
  MenuItemView* menu_item() { return menu_item_.get(); }
  test::TestMenuDelegate* menu_delegate() { return menu_delegate_.get(); }
  TestMenuControllerDelegate* menu_controller_delegate() {
    return menu_controller_delegate_.get();
  }
  MenuController* menu_controller() { return menu_controller_; }
  const MenuItemView* pending_state_item() const {
    return menu_controller_->pending_state_.item;
  }
  const gfx::Rect& state_monitor_bounds() const {
    return menu_controller_->state_.monitor_bounds;
  }
  MenuController::ExitType menu_exit_type() const {
    return menu_controller_->exit_type_;
  }

  // Displays a submenu with appropriate params. If the first arg is null (the
  // default), displays `menu_item()->GetSubmenu()`. Supply a second arg if you
  // want a callback to modify the init params before calling
  // `SubmenuView::ShowAt()`.
  template <typename T = void (*)(MenuHost::InitParams&)>
    requires(std::is_invocable_v<T, MenuHost::InitParams&>)
  void ShowSubmenu(
      SubmenuView* submenu = nullptr,
      T&& adjust_params = [](auto&) {}) {
    if (!submenu) {
      submenu = menu_item()->GetSubmenu();
    }
    MenuHost::InitParams params;
    params.parent = owner();
    params.bounds = gfx::Rect(GetPreferredSizeForSubmenu(*submenu));
    std::invoke(std::forward<T>(adjust_params), params);
    submenu->ShowAt(params);
  }

  // Adds a menu item having buttons as children and returns it. If
  // `single_child` is true, the hosting menu item has only one child button.
  MenuItemView* AddButtonMenuItems(bool single_child);

  void DestroyMenuItem();

  void SetHasMnemonics(bool has_mnemonics) {
    menu_item_->has_mnemonics_ = has_mnemonics;
  }

  Button* hot_button() { return menu_controller_->hot_button_; }

  void SetHotTrackedButton(Button* hot_button);

  void ExitMenuRun();

  void DestroyMenuController();

  void DestroyMenuControllerDelegate();

  int owner_gesture_count() const { return owner_->gesture_count(); }

  static bool SelectionWraps();

  void OpenMenu(MenuItemView* parent,
                const MenuBoundsOptions& options = MenuBoundsOptions());

  gfx::Insets GetBorderAndShadowInsets(bool is_submenu);

 private:
  virtual bool for_drop() const { return false; }

  std::unique_ptr<GestureTestWidget> owner_;
  std::unique_ptr<ui::test::EventGenerator> event_generator_;
  std::unique_ptr<MenuItemView> menu_item_;
  std::unique_ptr<TestMenuControllerDelegate> menu_controller_delegate_;
  std::unique_ptr<test::TestMenuDelegate> menu_delegate_;
  raw_ptr<MenuController> menu_controller_ = nullptr;
  std::optional<base::i18n::ScopedRTLForTesting> scoped_rtl_;
#if BUILDFLAG(IS_MAC)
  // test::WaitForMenuClosureAnimation() only completes the closure when
  // animations are disabled.
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations_;
#endif
};

std::unique_ptr<TestViewsDelegate>
MenuControllerTest::CreateTestViewsDelegate() {
  return std::make_unique<test::ReleaseRefTestViewsDelegate>();
}

void MenuControllerTest::SetUp() {
  if (testing::UnitTest::GetInstance()->current_test_info()->value_param()) {
    scoped_rtl_.emplace(GetParam());
  }

  ViewsTestBase::SetUp();
  ASSERT_TRUE(base::CurrentUIThread::IsSet());

  owner_ = std::make_unique<GestureTestWidget>();
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  owner_->Init(std::move(params));
  event_generator_ =
      std::make_unique<ui::test::EventGenerator>(GetRootWindow(owner()));
  owner_->Show();
}

void MenuControllerTest::CreateMenu(const CreateMenuOptions& options) {
  if (!menu_delegate_) {
    menu_delegate_ = std::make_unique<test::TestMenuDelegate>();
  }
  if (!menu_item_) {
    menu_item_ = std::make_unique<MenuItemView>(menu_delegate_.get());
    menu_item_->AppendMenuItem(1, u"One");
    menu_item_->AppendMenuItem(2, u"Two");
    menu_item_->AppendMenuItem(3, u"Three");
    menu_item_->AppendMenuItem(4, u"Four");
  }
  if (!menu_controller_delegate_) {
    menu_controller_delegate_ = std::make_unique<TestMenuControllerDelegate>();
  }
  if (!menu_controller_) {
    menu_controller_ =
        new MenuController(for_drop(), menu_controller_delegate_.get());
  }
  menu_item_->SetController(menu_controller_);

  if (options.show) {
    MenuItemView* root_item =
        options.item ? options.item.get() : menu_item_.get();
    root_item->SetController(menu_controller_);
    menu_controller_->Run(owner(), nullptr, root_item, gfx::Rect(),
                          options.position, ui::mojom::MenuSourceType::kNone,
                          options.menu_type);
    EXPECT_TRUE(showing());
  }
}

void MenuControllerTest::TearDown() {
  DestroyMenuController();
  owner_->CloseNow();
  menu_controller_delegate_.reset();
  // `menu_item_` must be torn down before `ViewsTestBase::TearDown()`, since
  // it may transitively own a `Compositor` that is registered with a context
  // factory that `TearDown()` will destroy.
  menu_item_.reset();
  ViewsTestBase::TearDown();
  scoped_rtl_.reset();
}

void MenuControllerTest::ReleaseTouchId(int id) {
  event_generator_->ReleaseTouchId(id);
}

void MenuControllerTest::PressKey(ui::KeyboardCode key_code) {
  event_generator_->PressKey(key_code, 0);
}

void MenuControllerTest::DispatchKey(ui::KeyboardCode key_code) {
  DispatchKeyWithFlags(key_code, false, false, false, false);
}

void MenuControllerTest::DispatchKeyWithFlags(ui::KeyboardCode key_code,
                                              bool alt,
                                              bool shift,
                                              bool control_or_command,
                                              bool caps_lock) {
  bool control = control_or_command;
  bool command = false;

  // By default, swap control and command for native events on Mac. This
  // handles most cases.
#if BUILDFLAG(IS_MAC)
  std::swap(control, command);
#endif

  int flags =
      (shift ? ui::EF_SHIFT_DOWN : 0) | (control ? ui::EF_CONTROL_DOWN : 0) |
      (alt ? ui::EF_ALT_DOWN : 0) | (command ? ui::EF_COMMAND_DOWN : 0) |
      (caps_lock ? ui::EF_CAPS_LOCK_ON : 0);

  ui::KeyEvent event(ui::EventType::kKeyPressed, key_code, flags);
  menu_controller_->OnWillDispatchKeyEvent(&event);
}

gfx::Rect MenuControllerTest::CalculateMenuBounds(
    const MenuBoundsOptions& options,
    MenuItemView* menu_item,
    ui::OwnedWindowAnchor* anchor_out) {
  if (!menu_item) {
    menu_item = menu_item_.get();
  }
  SetUpMenuControllerForCalculateBounds(options, menu_item);
  MenuController::MenuOpenDirection resulting_direction;
  ui::OwnedWindowAnchor anchor;
  const gfx::Rect bounds = menu_controller_->CalculateMenuBounds(
      menu_item, MenuController::MenuOpenDirection::kLeading,
      &resulting_direction, &anchor);
  if (anchor_out) {
    *anchor_out = anchor;
  }
  return bounds;
}

gfx::Rect MenuControllerTest::CalculateBubbleMenuBoundsWithoutInsets(
    const MenuBoundsOptions& options,
    MenuItemView* menu_item,
    ui::OwnedWindowAnchor* anchor_out) {
  if (!menu_item) {
    menu_item = menu_item_.get();
  }
  SetUpMenuControllerForCalculateBounds(options, menu_item);
  MenuController::MenuOpenDirection resulting_direction;
  ui::OwnedWindowAnchor anchor;
  gfx::Rect bounds = menu_controller_->CalculateBubbleMenuBounds(
      menu_item, MenuController::MenuOpenDirection::kLeading,
      &resulting_direction, &anchor);
  bounds.Inset(menu_item->GetSubmenu()
                   ->GetScrollViewContainer()
                   ->outside_border_insets());
  if (anchor_out) {
    *anchor_out = anchor;
  }
  return bounds;
}

gfx::Rect MenuControllerTest::CalculateExpectedMenuAnchorRect(
    MenuItemView* menu_item) {
  if (!menu_item->GetParentMenuItem()) {
    return menu_controller_->state_.initial_bounds;
  }
  gfx::Rect bounds = menu_item->GetBoundsInScreen();
  bounds.Inset(menu_item->GetHighlightInsets());
  bounds.set_height(1);
  return bounds;
}

MenuController::MenuOpenDirection
MenuControllerTest::GetChildMenuOpenDirectionAtDepth(size_t depth) const {
  return menu_controller_->GetChildMenuOpenDirectionAtDepth(depth);
}

void MenuControllerTest::SetChildMenuOpenDirectionAtDepth(
    size_t depth,
    MenuController::MenuOpenDirection direction) {
  menu_controller_->SetChildMenuOpenDirectionAtDepth(depth, direction);
}

void MenuControllerTest::MenuChildrenChanged(MenuItemView* item) {
  menu_controller_->MenuChildrenChanged(item);
}

// static
MenuAnchorPosition MenuControllerTest::AdjustAnchorPositionForRtl(
    MenuAnchorPosition position) {
  return MenuController::AdjustAnchorPositionForRtl(position);
}

#if defined(USE_AURA)
void MenuControllerTest::TestAsyncEscapeKey() {
  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE, 0);
  menu_controller_->OnWillDispatchKeyEvent(&event);
}

void MenuControllerTest::TestCancelEvent() {
  EXPECT_EQ(MenuController::ExitType::kNone, menu_controller_->exit_type());
  ui::CancelModeEvent cancel_event;
  event_generator_->Dispatch(&cancel_event);
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller_->exit_type());
}
#endif  // defined(USE_AURA)

void MenuControllerTest::VerifyDragCompleteThenDestroy() {
  EXPECT_FALSE(menu_controller()->drag_in_progress());
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
  DestroyMenuController();
}

void MenuControllerTest::TestDragCompleteThenDestroyOnMenuClosed() {
  menu_controller_delegate_->set_on_menu_closed_callback(
      base::BindRepeating(&MenuControllerTest::VerifyDragCompleteThenDestroy,
                          base::Unretained(this)));
}

void MenuControllerTest::TestMenuControllerReplacementDuringDrag() {
  DestroyMenuController();
  menu_item()->GetSubmenu()->Close();
  menu_controller_ =
      new MenuController(/*for_drop=*/false, menu_controller_delegate_.get());
  menu_item_->SetController(menu_controller_);
  menu_controller_->Run(owner_.get(), nullptr, menu_item(), gfx::Rect(),
                        MenuAnchorPosition::kTopLeft);
  EXPECT_TRUE(showing());
}

void MenuControllerTest::TestCancelAllDuringDrag() {
  menu_controller_->Cancel(MenuController::ExitType::kAll);
  EXPECT_EQ(0, menu_controller_delegate_->on_menu_closed_called());
}

void MenuControllerTest::TestDestroyedDuringViewsRelease() {
  // |test_views_delegate_| is owned by views::ViewsTestBase and not deleted
  // until TearDown. MenuControllerTest outlives it.
  static_cast<test::ReleaseRefTestViewsDelegate*>(test_views_delegate())
      ->set_release_ref_callback(base::BindRepeating(
          &MenuControllerTest::DestroyMenuController, base::Unretained(this)));
  menu_controller_->ExitMenu();
}

void MenuControllerTest::TestMenuFitsOnScreen(
    MenuAnchorPosition menu_anchor_position,
    const gfx::Rect& monitor_bounds) {
  constexpr int kButtonSize = 50;
  const auto test_within_bounds = [&](gfx::Point origin) {
    const MenuBoundsOptions options = {
        .anchor_bounds = gfx::Rect(origin, gfx::Size(kButtonSize, kButtonSize)),
        .monitor_bounds = monitor_bounds,
        .menu_anchor = menu_anchor_position};
    EXPECT_TRUE(options.monitor_bounds.Contains(
        CalculateBubbleMenuBoundsWithoutInsets(options)))
        << "Anchor position: " << base::ToString(menu_anchor_position)
        << ", monitor bounds: " << monitor_bounds.ToString()
        << ", origin: " << origin.ToString();
  };

  // Simulate a bottom shelf with a tall menu.
  const gfx::Point monitor_center = monitor_bounds.CenterPoint();
  test_within_bounds(
      gfx::Point(monitor_center.x(), monitor_bounds.bottom() - kButtonSize));

  // Simulate a left shelf with a tall menu.
  test_within_bounds(gfx::Point(monitor_bounds.x(), monitor_center.y()));

  // Simulate right shelf with a tall menu.
  test_within_bounds(
      gfx::Point(monitor_bounds.right() - kButtonSize, monitor_center.y()));
}

void MenuControllerTest::TestMenuFitsOnScreenSmallAnchor(
    MenuAnchorPosition menu_anchor_position,
    const gfx::Rect& monitor_bounds) {
  const auto test_within_bounds = [&](gfx::Point origin) {
    const MenuBoundsOptions options = {.anchor_bounds = gfx::Rect(origin, {}),
                                       .monitor_bounds = monitor_bounds,
                                       .menu_anchor = menu_anchor_position};
    EXPECT_TRUE(options.monitor_bounds.Contains(
        CalculateBubbleMenuBoundsWithoutInsets(options)))
        << "Anchor position: " << base::ToString(menu_anchor_position)
        << ", monitor bounds: " << monitor_bounds.ToString()
        << ", origin: " << origin.ToString();
  };
  test_within_bounds(monitor_bounds.origin());
  test_within_bounds(monitor_bounds.bottom_left());
  test_within_bounds(monitor_bounds.top_right());
  test_within_bounds(monitor_bounds.bottom_right());
}

void MenuControllerTest::TestMenuFitsOnSmallScreen(
    MenuAnchorPosition menu_anchor_position,
    const gfx::Rect& monitor_bounds) {
  const auto test_within_bounds = [&](gfx::Point origin) {
    const MenuBoundsOptions options = {
        .anchor_bounds = gfx::Rect(origin, {}),
        .monitor_bounds = monitor_bounds,
        .menu_size = monitor_bounds.size() + gfx::Size(100, 100),
        .menu_anchor = menu_anchor_position};
    EXPECT_TRUE(options.monitor_bounds.Contains(
        CalculateBubbleMenuBoundsWithoutInsets(options)))
        << "Anchor position: " << base::ToString(menu_anchor_position)
        << ", monitor bounds: " << monitor_bounds.ToString()
        << ", origin: " << origin.ToString();
  };
  test_within_bounds(monitor_bounds.origin());
  test_within_bounds(monitor_bounds.bottom_left());
  test_within_bounds(monitor_bounds.top_right());
  test_within_bounds(monitor_bounds.bottom_right());
  test_within_bounds(monitor_bounds.CenterPoint());
}

void MenuControllerTest::TestSubmenuFitsOnScreen(
    MenuItemView* item,
    const gfx::Rect& monitor_bounds,
    const gfx::Rect& parent_bounds,
    MenuAnchorPosition menu_anchor) {
  const MenuBoundsOptions options = {
      .monitor_bounds = monitor_bounds,
      .menu_size = GetPreferredSizeForSubmenu(*item->GetSubmenu()),
      .menu_anchor = menu_anchor};

  // Put the parent menu onscreen so that `item` is in a widget hierarchy and
  // `GetBoundsInScreen()` will work.
  SubmenuView* const submenu = item->GetParentMenuItem()->GetSubmenu();
  ShowSubmenu(submenu, [&](auto& params) {
    // Set the bounds such that `item` (which is assumed to be the sole
    // content of `submenu`) has screen bounds `parent_bounds`.
    params.bounds = parent_bounds;
    params.bounds.Inset(-submenu->GetScrollViewContainer()->GetInsets());
  });

  const gfx::Rect final_bounds =
      CalculateBubbleMenuBoundsWithoutInsets(options, item);
  EXPECT_TRUE(monitor_bounds.Contains(final_bounds))
      << monitor_bounds.ToString() << " does not contain "
      << final_bounds.ToString();

  submenu->Close();
}

void MenuControllerTest::SetPendingStateItem(MenuItemView* item,
                                             bool submenu_open) {
  menu_controller_->pending_state_.item = item;
  menu_controller_->pending_state_.submenu_open = submenu_open;
}

void MenuControllerTest::SetState(MenuItemView* item) {
  SetPendingStateItem(item);
  menu_controller_->state_.item = item;
  menu_controller_->state_.submenu_open = true;
}

void MenuControllerTest::SetSelectionImmediately(MenuItemView* item) {
  menu_controller_->SetSelection(item,
                                 MenuController::SELECTION_UPDATE_IMMEDIATELY);
}

void MenuControllerTest::IncrementSelection() {
  menu_controller_->IncrementSelection(
      MenuController::INCREMENT_SELECTION_DOWN);
}

void MenuControllerTest::DecrementSelection() {
  menu_controller_->IncrementSelection(MenuController::INCREMENT_SELECTION_UP);
}

void MenuControllerTest::DestroyMenuControllerOnMenuClosed(
    TestMenuControllerDelegate* delegate) {
  // Unretained() is safe here as the test should outlive the delegate. If not
  // we want to know.
  delegate->set_on_menu_closed_callback(base::BindRepeating(
      &MenuControllerTest::DestroyMenuController, base::Unretained(this)));
}

void MenuControllerTest::DestroyMenuControllerDelegate() {
  menu_controller_delegate_.reset();
}

MenuItemView* MenuControllerTest::FindInitialSelectableMenuItemDown(
    MenuItemView* parent) {
  return menu_controller_->FindInitialSelectableMenuItem(
      parent, MenuController::INCREMENT_SELECTION_DOWN);
}

MenuItemView* MenuControllerTest::FindInitialSelectableMenuItemUp(
    MenuItemView* parent) {
  return menu_controller_->FindInitialSelectableMenuItem(
      parent, MenuController::INCREMENT_SELECTION_UP);
}

MenuHostRootView* MenuControllerTest::CreateMenuHostRootView(MenuHost* host) {
  return static_cast<MenuHostRootView*>(host->CreateRootView());
}

void MenuControllerTest::MenuHostOnDragDropWillStart(MenuHost* host) {
  host->OnDragDropWillStart();
}

void MenuControllerTest::MenuHostOnDragDropCompleted(MenuHost* host) {
  host->OnDragDropCompleted();
}

void MenuControllerTest::SelectByChar(char16_t character) {
  menu_controller_->SelectByChar(character);
}

void MenuControllerTest::SetDropMenuItem(MenuItemView* target,
                                         MenuDelegate::DropPosition position) {
  menu_controller_->SetDropMenuItem(target, position);
}

void MenuControllerTest::SetComboboxType(
    MenuController::ComboboxType combobox_type) {
  menu_controller_->set_combobox_type(combobox_type);
}

void MenuControllerTest::SetSelectionOnPointerDown(
    SubmenuView* source,
    const ui::MouseEvent& event) {
  const ui::MouseEvent converted_event = ConvertEvent(source, event);
  menu_controller_->SetSelectionOnPointerDown(source, &converted_event);
}

bool MenuControllerTest::ProcessMousePressed(SubmenuView* source,
                                             const ui::MouseEvent& event) {
  return menu_controller_->OnMousePressed(source, ConvertEvent(source, event));
}

bool MenuControllerTest::ProcessMouseDragged(SubmenuView* source,
                                             const ui::MouseEvent& event) {
  return menu_controller_->OnMouseDragged(source, ConvertEvent(source, event));
}

void MenuControllerTest::ProcessMouseReleased(SubmenuView* source,
                                              const ui::MouseEvent& event) {
  menu_controller_->OnMouseReleased(source, ConvertEvent(source, event));
}

void MenuControllerTest::ProcessMouseMoved(SubmenuView* source,
                                           const ui::MouseEvent& event) {
  menu_controller_->OnMouseMoved(source, ConvertEvent(source, event));
}

bool MenuControllerTest::ProcessMouseWheel(SubmenuView* source,
                                           const ui::MouseWheelEvent& event) {
  return menu_controller_->OnMouseWheel(source, ConvertEvent(source, event));
}

void MenuControllerTest::ProcessGestureEvent(SubmenuView* source,
                                             const ui::GestureEvent& event) {
  ui::GestureEvent converted_event = ConvertEvent(source, event);
  menu_controller_->OnGestureEvent(source, &converted_event);
}

void MenuControllerTest::ProcessTouchEvent(SubmenuView* source,
                                           const ui::TouchEvent& event) {
  ui::TouchEvent converted_event = ConvertEvent(source, event);
  menu_controller_->OnTouchEvent(source, &converted_event);
}

void MenuControllerTest::Accept(MenuItemView* item, int event_flags) {
  menu_controller_->Accept(item, event_flags);
  views::test::WaitForMenuClosureAnimation();
}

void MenuControllerTest::StartDrag() {
  MenuItemView* const dragged_item =
      menu_item()->GetSubmenu()->GetMenuItemAt(0);
  menu_controller_->state_.item = dragged_item;
  menu_controller_->StartDrag(menu_item()->GetSubmenu(),
                              dragged_item->bounds().CenterPoint());
}

void MenuControllerTest::SetUpMenuControllerForCalculateBounds(
    const MenuBoundsOptions& options,
    MenuItemView* menu_item) {
  // Must set both `state_` and `pending_state_` in case, while processing, the
  // controller commits the pending state.
  menu_controller_->pending_state_.anchor = menu_controller_->state_.anchor =
      options.menu_anchor;
  menu_controller_->pending_state_.initial_bounds =
      menu_controller_->state_.initial_bounds = options.anchor_bounds;
  menu_controller_->pending_state_.monitor_bounds =
      menu_controller_->state_.monitor_bounds = options.monitor_bounds;
  menu_item->set_actual_menu_position(options.menu_position);
  menu_item->GetSubmenu()->GetScrollViewContainer()->SetPreferredSize(
      options.menu_size);
}

MenuItemView* MenuControllerTest::AddButtonMenuItems(bool single_child) {
  MenuItemView* const item_view = menu_item()->AppendMenuItem(5, u"Five");
  const size_t children_count = single_child ? 1 : 3;
  for (size_t i = 0; i < children_count; ++i) {
    item_view
        ->AddChildView(
            std::make_unique<LabelButton>(Button::PressedCallback(), u"Label"))
        // This is an in-menu button. Hence it must be always focusable.
        ->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  }
  ShowSubmenu();
  return item_view;
}

void MenuControllerTest::DestroyMenuItem() {
  menu_item_.reset();
}

void MenuControllerTest::SetHotTrackedButton(Button* hot_button) {
  menu_controller_->SetHotTrackedButton(hot_button);
}

void MenuControllerTest::ExitMenuRun() {
  menu_controller_->SetExitType(MenuController::ExitType::kOutermost);
  menu_controller_->ExitTopMostMenu();
}

void MenuControllerTest::DestroyMenuController() {
  if (!menu_controller_) {
    return;
  }

  menu_controller_->ClearOwner();
  menu_controller_.ExtractAsDangling()->Destroy();
}

// static
bool MenuControllerTest::SelectionWraps() {
  return MenuConfig::instance().arrow_key_selection_wraps;
}

void MenuControllerTest::OpenMenu(MenuItemView* parent,
                                  const MenuBoundsOptions& options) {
  SetUpMenuControllerForCalculateBounds(options, parent);
  menu_controller_->OpenMenuImpl(parent, true);
}

gfx::Insets MenuControllerTest::GetBorderAndShadowInsets(bool is_submenu) {
  const MenuConfig& menu_config = MenuConfig::instance();
  int elevation = menu_config.bubble_menu_shadow_elevation;
  BubbleBorder::Shadow shadow_type = BubbleBorder::STANDARD_SHADOW;
#if BUILDFLAG(IS_CHROMEOS)
  // Increase the submenu shadow elevation and change the shadow style to
  // ChromeOS system UI shadow style when using Ash System UI layout.
  if (menu_controller_->use_ash_system_ui_layout()) {
    if (is_submenu) {
      elevation = menu_config.bubble_submenu_shadow_elevation;
    }
    shadow_type = BubbleBorder::CHROMEOS_SYSTEM_UI_SHADOW;
  }
#endif
  return BubbleBorder::GetBorderAndShadowInsets(elevation, shadow_type);
}

// Creates the menu controller with `for_drop` set to true. I.e., the menu is
// being shown because something was dragged over it.
class MenuControllerForDropTest : public MenuControllerTest {
 public:
  MenuControllerForDropTest() = default;
  ~MenuControllerForDropTest() override = default;

 private:
  bool for_drop() const override { return true; }
};

INSTANTIATE_TEST_SUITE_P(All,
                         MenuControllerTest,
                         testing::Bool(),
                         [](const auto& info) {
                           return info.param ? "RTL" : "LTR";
                         });

#if defined(USE_AURA)
// Tests that an event targeter which blocks events will be honored by the menu
// event dispatcher.
TEST_F(MenuControllerTest, EventTargeter) {
  CreateMenu();
  {
    // With the aura::NullWindowTargeter instantiated and assigned we expect
    // the menu to not handle the key event.
    aura::ScopedWindowTargeter scoped_targeter(
        GetRootWindow(owner()), std::make_unique<aura::NullWindowTargeter>());
    PressKey(ui::VKEY_ESCAPE);
    EXPECT_EQ(MenuController::ExitType::kNone, menu_exit_type());
  }

  // Now that the targeter has been destroyed, expect to exit the menu
  // normally when hitting escape.
  TestAsyncEscapeKey();
  EXPECT_EQ(MenuController::ExitType::kAll, menu_exit_type());
}
#endif  // defined(USE_AURA)

// ui::SetUpTouchDevicesForTest is available only on build that supports X11.
#if BUILDFLAG(SUPPORTS_OZONE_X11)
// Tests that touch event ids are released correctly. See crbug.com/439051 for
// details. When the ids aren't managed correctly, we get stuck down touches.
TEST_F(MenuControllerTest, TouchIdsReleasedCorrectly) {
  // Don't show menu yet; touch events are set up before running the menu.
  CreateMenu({.show = false});
  // Run this test only for X11.
  if (!ui::OzonePlatform::RunningOnX11ForTest()) {
    GTEST_SKIP();
  }

  TestEventHandler test_event_handler;
  GetRootWindow(owner())->AddPreTargetHandler(&test_event_handler);

  ui::SetUpTouchDevicesForTest({1});

  event_generator()->PressTouchId(0);
  event_generator()->PressTouchId(1);
  event_generator()->ReleaseTouchId(0);

  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  MenuControllerTest::ReleaseTouchId(1);
  TestAsyncEscapeKey();

  EXPECT_EQ(MenuController::ExitType::kAll, menu_exit_type());
  EXPECT_EQ(0, test_event_handler.outstanding_touches());

  GetRootWindow(owner())->RemovePreTargetHandler(&test_event_handler);
}
#endif  // BUILDFLAG(SUPPORTS_OZONE_X11)

// Tests that initial selected menu items are correct when items are enabled or
// disabled.
TEST_F(MenuControllerTest, InitialSelectedItem) {
  CreateMenu();
  // Leave items "Two", "Three", and "Four" enabled.
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  submenu->GetMenuItemAt(0)->SetEnabled(false);
  const auto check_has_command = [](const MenuItemView* item, int command) {
    ASSERT_NE(nullptr, item);
    EXPECT_EQ(command, item->GetCommand());
  };
  // The first selectable item should be item "Two".
  check_has_command(FindInitialSelectableMenuItemDown(menu_item()), 2);
  // The last selectable item should be item "Four".
  check_has_command(FindInitialSelectableMenuItemUp(menu_item()), 4);

  // Leave items "One" and "Two" enabled.
  submenu->GetMenuItemAt(0)->SetEnabled(true);
  submenu->GetMenuItemAt(2)->SetEnabled(false);
  submenu->GetMenuItemAt(3)->SetEnabled(false);
  // The first selectable item should be item "One".
  check_has_command(FindInitialSelectableMenuItemDown(menu_item()), 1);
  // The last selectable item should be item "Two".
  check_has_command(FindInitialSelectableMenuItemUp(menu_item()), 2);

  // Leave only a single item "One" enabled.
  submenu->GetMenuItemAt(1)->SetEnabled(false);
  // The first selectable item should be item "One".
  check_has_command(FindInitialSelectableMenuItemDown(menu_item()), 1);
  // The last selectable item should be item "One".
  check_has_command(FindInitialSelectableMenuItemUp(menu_item()), 1);

  // Leave only a single item "Three" enabled.
  submenu->GetMenuItemAt(0)->SetEnabled(false);
  submenu->GetMenuItemAt(2)->SetEnabled(true);
  // The first selectable item should be item "Three".
  check_has_command(FindInitialSelectableMenuItemDown(menu_item()), 3);
  // The last selectable item should be item "Three".
  check_has_command(FindInitialSelectableMenuItemUp(menu_item()), 3);

  // Leave only a single item ("Two") selected.
  submenu->GetMenuItemAt(1)->SetEnabled(true);
  submenu->GetMenuItemAt(2)->SetEnabled(false);
  // The first selectable item should be item "Two".
  check_has_command(FindInitialSelectableMenuItemDown(menu_item()), 2);
  // The last selectable item should be item "Two".
  check_has_command(FindInitialSelectableMenuItemUp(menu_item()), 2);
}

// Tests that disabled titles (section headers) are only traversable by
// keyboard when a screen reader is active, whereas other disabled items are
// traversable whenever native accessibility APIs are in use.
TEST_F(MenuControllerTest, DisabledTitleTraversableOnlyWithScreenReader) {
  CreateMenu();
  // The title is appended after item "Four".
  MenuItemView* const title = menu_item()->AppendTitle(u"Title");
  title->SetEnabled(false);
  MenuItemView* const disabled_item =
      menu_item()->GetSubmenu()->GetMenuItemAt(0);
  disabled_item->SetEnabled(false);

  // Without assistive technology, neither is traversable.
  EXPECT_FALSE(title->IsTraversableByKeyboard());
  EXPECT_FALSE(disabled_item->IsTraversableByKeyboard());
  EXPECT_EQ(4, FindInitialSelectableMenuItemUp(menu_item())->GetCommand());

  {
    // With native accessibility APIs but no screen reader (common on Windows),
    // the disabled item is traversable but the title is not.
    const ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
    EXPECT_FALSE(title->IsTraversableByKeyboard());
    EXPECT_TRUE(disabled_item->IsTraversableByKeyboard());
    EXPECT_EQ(4, FindInitialSelectableMenuItemUp(menu_item())->GetCommand());
  }

  {
    // With a screen reader, both are traversable.
    const ui::ScopedAXModeSetter ax_mode_setter(
        ui::AXMode(ui::AXMode::kNativeAPIs | ui::AXMode::kScreenReader));
    EXPECT_TRUE(title->IsTraversableByKeyboard());
    EXPECT_TRUE(disabled_item->IsTraversableByKeyboard());
    EXPECT_EQ(title, FindInitialSelectableMenuItemUp(menu_item()));
  }

  {
    // ChromeOS can set kScreenReader without kNativeAPIs. The title is
    // traversable, while other disabled items still depend on kNativeAPIs.
    const ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kScreenReader);
    EXPECT_TRUE(title->IsTraversableByKeyboard());
    EXPECT_FALSE(disabled_item->IsTraversableByKeyboard());
  }
}

// Tests that accessibility indices of a disabled title match its keyboard
// traversability, i.e. it is only counted when a screen reader is active.
TEST_F(MenuControllerTest, AccessibilityDisabledTitleIndices) {
  CreateMenu();
  MenuItemView* const title = menu_item()->AppendTitle(u"Title");
  title->SetEnabled(false);
  const MenuItemView* const first_item =
      menu_item()->GetSubmenu()->GetMenuItemAt(0);
  ui::AXNodeData data;

  {
    const ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
    OpenMenu(menu_item());

    title->GetViewAccessibility().GetAccessibleNodeData(&data);
    EXPECT_FALSE(data.HasIntAttribute(ax::mojom::IntAttribute::kPosInSet));
    data = ui::AXNodeData();
    first_item->GetViewAccessibility().GetAccessibleNodeData(&data);
    EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
    EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
  }

  {
    const ui::ScopedAXModeSetter ax_mode_setter(
        ui::AXMode(ui::AXMode::kNativeAPIs | ui::AXMode::kScreenReader));
    // Recompute the indices under the new mode.
    MenuChildrenChanged(menu_item());

    data = ui::AXNodeData();
    title->GetViewAccessibility().GetAccessibleNodeData(&data);
    EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
    EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
    data = ui::AXNodeData();
    first_item->GetViewAccessibility().GetAccessibleNodeData(&data);
    EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
    EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
  }
}

// Verifies that the scroll arrow is shown when the menu content
// does not fit within the available bounds.
// (https://crbug.com/338585369)
TEST_F(MenuControllerTest, VerifyScrollArrowShown) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  auto* const scroll_container = submenu->GetScrollViewContainer();

  MenuHost::InitParams params;
  params.parent = owner();
  params.bounds = gfx::Rect(GetPreferredSizeForSubmenu(*submenu));
  // Show the menu at its preferred size without restriction
  submenu->ShowAt(params);
  EXPECT_FALSE(scroll_container->scroll_down_button()->GetVisible());
  // decrease the available space by 1 so the contents no longer fit
  params.bounds.set_height(params.bounds.height() - 1);
  submenu->ShowAt(params);
  EXPECT_TRUE(scroll_container->scroll_down_button()->GetVisible());
}

// Verifies that the context menu bubble should prioritize its cached menu
// position (above or below the anchor) after its size updates
// (https://crbug.com/1126244).
TEST_F(MenuControllerTest, VerifyMenuBubblePositionAfterSizeChanges) {
  CreateMenu();
  constexpr gfx::Rect kMonitorBounds(0, 0, 500, 500);
  constexpr gfx::Size kMenuSize(100, 200);
  const gfx::Insets border_and_shadow_insets =
      GetBorderAndShadowInsets(/*is_submenu=*/false);

  // Calculate the suitable anchor point to ensure that if the menu shows below
  // the anchor point, the bottom of the menu should be one pixel off the
  // bottom of the display. It means that there is insufficient space for the
  // menu below the anchor.
  const gfx::Point anchor_point(kMonitorBounds.width() / 2,
                                kMonitorBounds.bottom() + 1 -
                                    kMenuSize.height() +
                                    border_and_shadow_insets.height());

  MenuBoundsOptions options = {
      .anchor_bounds = gfx::Rect(anchor_point, gfx::Size()),
      .monitor_bounds = kMonitorBounds,
      .menu_anchor = MenuAnchorPosition::kBubbleRight};

  // Case 1: There is insufficient space for the menu below `anchor_point` and
  // there is no cached menu position. The menu should show above the anchor.
  options.menu_size = kMenuSize;
  EXPECT_GT(options.anchor_bounds.y() - border_and_shadow_insets.height() +
                kMenuSize.height(),
            kMonitorBounds.bottom());
  CalculateBubbleMenuBoundsWithoutInsets(options);
  EXPECT_EQ(MenuItemView::MenuPosition::kAboveBounds,
            menu_item_actual_position());

  // Case 2: There is insufficient space for the menu below `anchor_point`. The
  // cached position is below the anchor. The menu should show above the anchor.
  options.menu_position = MenuItemView::MenuPosition::kBelowBounds;
  CalculateBubbleMenuBoundsWithoutInsets(options);
  EXPECT_EQ(MenuItemView::MenuPosition::kAboveBounds,
            menu_item_actual_position());

  // Case 3: There is enough space for the menu below `anchor_point`. The cached
  // menu position is above the anchor. The menu should show above the anchor.
  constexpr gfx::Size kUpdatedSize(kMenuSize.width(), kMenuSize.height() / 2);
  EXPECT_LE(options.anchor_bounds.y() - border_and_shadow_insets.height() +
                kUpdatedSize.height(),
            kMonitorBounds.bottom());
  options.menu_size = kUpdatedSize;
  options.menu_position = MenuItemView::MenuPosition::kAboveBounds;
  CalculateBubbleMenuBoundsWithoutInsets(options);
  EXPECT_EQ(MenuItemView::MenuPosition::kAboveBounds,
            menu_item_actual_position());
}

// Verifies that the context menu bubble position,
// MenuAnchorPosition::kBubbleBottomRight, does not shift as items are removed.
// The menu position will shift if items are added and the menu no longer fits
// in its previous position.
TEST_F(MenuControllerTest, VerifyContextMenuBubblePositionAfterSizeChanges) {
  CreateMenu();
  constexpr gfx::Rect kMonitorBounds(0, 0, 500, 500);
  constexpr gfx::Size kMenuSize(100, 200);
  const gfx::Insets border_and_shadow_insets =
      GetBorderAndShadowInsets(/*is_submenu=*/false);

  // Calculate the suitable anchor point to ensure that if the menu shows below
  // the anchor point, the bottom of the menu should be one pixel off the
  // bottom of the display. It means that there is insufficient space for the
  // menu below the anchor.
  const gfx::Point anchor_point(kMonitorBounds.width() / 2,
                                kMonitorBounds.bottom() + 1 -
                                    kMenuSize.height() +
                                    border_and_shadow_insets.height());

  MenuBoundsOptions options = {
      .anchor_bounds = gfx::Rect(anchor_point, gfx::Size()),
      .monitor_bounds = kMonitorBounds,
      .menu_anchor = MenuAnchorPosition::kBubbleBottomRight};

  // Case 1: There is insufficient space for the menu below `anchor_point` and
  // there is no cached menu position. The menu should show above the anchor.
  options.menu_size = kMenuSize;
  EXPECT_GT(options.anchor_bounds.y() - border_and_shadow_insets.height() +
                kMenuSize.height(),
            kMonitorBounds.bottom());
  CalculateBubbleMenuBoundsWithoutInsets(options);
  EXPECT_EQ(MenuItemView::MenuPosition::kAboveBounds,
            menu_item_actual_position());

  // Case 2: There is insufficient space for the menu below `anchor_point`. The
  // cached position is below the anchor. The menu should show above the anchor
  // point.
  options.menu_position = MenuItemView::MenuPosition::kBelowBounds;
  CalculateBubbleMenuBoundsWithoutInsets(options);
  EXPECT_EQ(MenuItemView::MenuPosition::kAboveBounds,
            menu_item_actual_position());

  // Case 3: There is enough space for the menu below `anchor_point`. The cached
  // menu position is above the anchor. The menu should show above the anchor.
  constexpr gfx::Size kUpdatedSize(kMenuSize.width(), kMenuSize.height() / 2);
  EXPECT_LE(options.anchor_bounds.y() - border_and_shadow_insets.height() +
                kUpdatedSize.height(),
            kMonitorBounds.bottom());
  options.menu_size = kUpdatedSize;
  options.menu_position = MenuItemView::MenuPosition::kAboveBounds;
  CalculateBubbleMenuBoundsWithoutInsets(options);
  EXPECT_EQ(MenuItemView::MenuPosition::kAboveBounds,
            menu_item_actual_position());

  // Case 4: There is enough space for the menu below `anchor_point`. The cached
  // menu position is below the anchor. The menu should show below the anchor.
  options.menu_position = MenuItemView::MenuPosition::kBelowBounds;
  CalculateBubbleMenuBoundsWithoutInsets(options);
  EXPECT_EQ(MenuItemView::MenuPosition::kBelowBounds,
            menu_item_actual_position());
}

// Tests that opening the menu and pressing 'Home' selects the first menu item.
TEST_F(MenuControllerTest, FirstSelectedItem) {
  CreateMenu();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  SetPendingStateItem(submenu->GetMenuItemAt(0));
  EXPECT_EQ(1, pending_state_item()->GetCommand());

  // Select the first menu item.
  DispatchKey(ui::VKEY_HOME);
  EXPECT_EQ(1, pending_state_item()->GetCommand());

  // Fake initial root item selection and submenu showing.
  SetPendingStateItem(menu_item());
  EXPECT_EQ(0, pending_state_item()->GetCommand());

  // Select the first menu item.
  DispatchKey(ui::VKEY_HOME);
  EXPECT_EQ(1, pending_state_item()->GetCommand());

  // Select the last item.
  SetPendingStateItem(submenu->GetMenuItemAt(3));
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  // Select the first menu item.
  DispatchKey(ui::VKEY_HOME);
  EXPECT_EQ(1, pending_state_item()->GetCommand());
}

// Tests that opening the menu and pressing 'End' selects the last enabled menu
// item.
TEST_F(MenuControllerTest, LastSelectedItem) {
  CreateMenu();
  // Fake initial root item selection and submenu showing.
  ShowSubmenu();
  SetPendingStateItem(menu_item());
  EXPECT_EQ(0, pending_state_item()->GetCommand());

  // Select the last menu item.
  DispatchKey(ui::VKEY_END);
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  // Select the last item.
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  SetPendingStateItem(submenu->GetMenuItemAt(3));
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  // Select the last menu item.
  DispatchKey(ui::VKEY_END);
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  // Select the first item.
  SetPendingStateItem(submenu->GetMenuItemAt(0));
  EXPECT_EQ(1, pending_state_item()->GetCommand());

  // Select the last menu item.
  DispatchKey(ui::VKEY_END);
  EXPECT_EQ(4, pending_state_item()->GetCommand());
}

// MenuController tests which set expectations about how menu item selection
// behaves should verify test cases work as intended for all supported selection
// mechanisms.
class MenuControllerSelectionTest : public MenuControllerTest {
 public:
  MenuControllerSelectionTest() = default;

 protected:
  // Models a mechanism by which menu item selection can be incremented and/or
  // decremented.
  struct SelectionMechanism {
    base::RepeatingClosure IncrementSelection;
    base::RepeatingClosure DecrementSelection;
  };

  // Returns all mechanisms by which menu item selection can be incremented
  // and/or decremented.
  const std::vector<SelectionMechanism>& selection_mechanisms() {
    return selection_mechanisms_;
  }

 private:
  const std::vector<SelectionMechanism> selection_mechanisms_ = {
      // Updates selection via IncrementSelection()/DecrementSelection().
      {base::BindRepeating(&MenuControllerSelectionTest::IncrementSelection,
                           base::Unretained(this)),
       base::BindRepeating(&MenuControllerSelectionTest::DecrementSelection,
                           base::Unretained(this))},
      // Updates selection via down/up arrow keys.
      {base::BindRepeating(&MenuControllerTest::DispatchKey,
                           base::Unretained(this),
                           ui::VKEY_DOWN),
       base::BindRepeating(&MenuControllerTest::DispatchKey,
                           base::Unretained(this),
                           ui::VKEY_UP)},
      // Updates selection via next/prior keys.
      {base::BindRepeating(&MenuControllerTest::DispatchKey,
                           base::Unretained(this),
                           ui::VKEY_NEXT),
       base::BindRepeating(&MenuControllerTest::DispatchKey,
                           base::Unretained(this),
                           ui::VKEY_PRIOR)}};
};

// Tests that opening menu and exercising various mechanisms to update
// selection iterates over enabled items.
TEST_F(MenuControllerSelectionTest, NextSelectedItem) {
  CreateMenu();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  for (const auto& selection_mechanism : selection_mechanisms()) {
    // Disabling the item "Three" gets it skipped when using keyboard to
    // navigate.
    submenu->GetMenuItemAt(2)->SetEnabled(false);

    // Fake initial hot selection.
    SetPendingStateItem(submenu->GetMenuItemAt(0));
    EXPECT_EQ(1, pending_state_item()->GetCommand());

    // Move down in the menu.
    // Select next item.
    selection_mechanism.IncrementSelection.Run();
    EXPECT_EQ(2, pending_state_item()->GetCommand());

    // Skip disabled item.
    selection_mechanism.IncrementSelection.Run();
    EXPECT_EQ(4, pending_state_item()->GetCommand());

    selection_mechanism.IncrementSelection.Run();
    if (SelectionWraps()) {
      // Wrap around.
      EXPECT_EQ(1, pending_state_item()->GetCommand());

      // Move up in the menu.
      // Wrap around.
      selection_mechanism.DecrementSelection.Run();
    }
    EXPECT_EQ(4, pending_state_item()->GetCommand());

    // Skip disabled item.
    selection_mechanism.DecrementSelection.Run();
    EXPECT_EQ(2, pending_state_item()->GetCommand());

    // Select previous item.
    selection_mechanism.DecrementSelection.Run();
    EXPECT_EQ(1, pending_state_item()->GetCommand());
  }
}

// Tests that opening menu and exercising various mechanisms to decrement
// selection selects the last enabled menu item.
TEST_F(MenuControllerSelectionTest, PreviousSelectedItem) {
  CreateMenu();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  for (const auto& selection_mechanism : selection_mechanisms()) {
    // Disabling the item "Four" gets it skipped when using keyboard to
    // navigate.
    submenu->GetMenuItemAt(3)->SetEnabled(false);

    // Fake initial root item selection and submenu showing.
    SetPendingStateItem(menu_item());
    EXPECT_EQ(0, pending_state_item()->GetCommand());

    // Move up and select a previous (in our case the last enabled) item.
    selection_mechanism.DecrementSelection.Run();
    EXPECT_EQ(3, pending_state_item()->GetCommand());
  }
}

// Tests that the APIs related to the current selected item work correctly.
TEST_F(MenuControllerTest, CurrentSelectedItem) {
  CreateMenu();
  ShowSubmenu();
  SetPendingStateItem(menu_item()->GetSubmenu()->GetMenuItemAt(0));
  EXPECT_EQ(1, pending_state_item()->GetCommand());

  // Select the first menu-item.
  DispatchKey(ui::VKEY_HOME);
  EXPECT_EQ(pending_state_item(), menu_controller()->GetSelectedMenuItem());

  // The API should let the submenu stay open if already so, but clear any
  // selections within it.
  EXPECT_TRUE(showing());
  EXPECT_EQ(1, pending_state_item()->GetCommand());
  menu_controller()->SelectItemAndOpenSubmenu(menu_item());
  EXPECT_TRUE(showing());
  EXPECT_EQ(0, pending_state_item()->GetCommand());
}

// Tests that opening menu and calling SelectByChar works correctly.
TEST_F(MenuControllerTest, SelectByChar) {
  CreateMenu();
  SetComboboxType(MenuController::ComboboxType::kReadonly);
  ShowSubmenu();

  // Handle null character should do nothing.
  SelectByChar(0);
  EXPECT_EQ(0, pending_state_item()->GetCommand());

  // Handle searching for 'f'; should find "Four".
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());
}

// Tests that Space doesn't activate the highlighted item of an editable
// combobox menu, so that it can be typed into the combobox's textfield. On Mac,
// Space activates the highlighted item in other menus.
TEST_F(MenuControllerTest, SpaceDoesntActivateItemInEditableCombobox) {
  CreateMenu();
  SetComboboxType(MenuController::ComboboxType::kEditable);
  ShowSubmenu();
  DispatchKey(ui::VKEY_DOWN);
  ASSERT_EQ(1, pending_state_item()->GetCommand());

  DispatchKey(ui::VKEY_SPACE);
  EXPECT_EQ(MenuController::ExitType::kNone, menu_exit_type());
  EXPECT_EQ(test::TestMenuDelegate::kInvalidExecuteCommandId,
            menu_delegate()->execute_command_id());
  EXPECT_EQ(1, pending_state_item()->GetCommand());
}

// Tests that a unique match on the first character of the title only selects
// an item that can't be activated by a character, while other items are still
// activated by a unique match.
TEST_F(MenuControllerTest, SelectByCharTitleMatchRespectsCanActivate) {
  if (MenuConfig::instance().all_menus_use_prefix_selection) {
    GTEST_SKIP() << "Title matches only select items on this platform";
  }
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const four = submenu->GetMenuItemAt(3);
  four->set_can_activate_by_character(false);

  // "Four" is the only item starting with 'f'. It's selected, not activated.
  SelectByChar('f');
  EXPECT_EQ(four, pending_state_item());
  EXPECT_TRUE(showing());
  EXPECT_EQ(MenuController::ExitType::kNone, menu_exit_type());
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  // "One" is the only item starting with 'o'. It's activated as before.
  SelectByChar('o');
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(submenu->GetMenuItemAt(0),
            menu_controller_delegate()->on_menu_closed_menu());
}

// Tests that a unique mnemonic match only selects an item that can't be
// activated by a character.
TEST_F(MenuControllerTest, SelectByCharMnemonicMatchRespectsCanActivate) {
  if (!MenuConfig::instance().use_mnemonics) {
    GTEST_SKIP() << "Mnemonics are not enabled on this platform";
  }
  CreateMenu();
  SetHasMnemonics(true);
  // The mnemonic differs from the first character of the title, so only a
  // mnemonic match can find the item.
  MenuItemView* const item = menu_item()->AppendMenuItem(5, u"Z&ebra");
  item->set_can_activate_by_character(false);
  ShowSubmenu();

  SelectByChar('e');
  EXPECT_EQ(item, pending_state_item());
  EXPECT_TRUE(showing());
  EXPECT_EQ(MenuController::ExitType::kNone, menu_exit_type());
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());
}

TEST_F(MenuControllerTest, SelectChildButtonView) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);
  GET_CHILD_BUTTON(button3, buttons_view, 2);

  // Handle searching for 'f'; should find "Four".
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_FALSE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());

  // Move selection to |button1|.
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_TRUE(button1->IsHotTracked());
  EXPECT_FALSE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());

  // Move selection to |button2|.
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_TRUE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());

  // Move selection to |button3|.
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_FALSE(button2->IsHotTracked());
  EXPECT_TRUE(button3->IsHotTracked());

  // Move a mouse to hot track the |button1|.
  const gfx::Point location = View::ConvertPointToTarget(
      button1, submenu, button1->GetLocalBounds().CenterPoint());
  ProcessMouseMoved(
      submenu, ui::MouseEvent(ui::EventType::kMouseMoved, location, location,
                              ui::EventTimeForNow(), 0, 0));
  EXPECT_EQ(button1, hot_button());
  EXPECT_TRUE(button1->IsHotTracked());

  // Incrementing selection should move hot tracking to the second button
  // (next after the first button).
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_TRUE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());

  // Increment selection twice to wrap around.
  IncrementSelection();
  IncrementSelection();
  EXPECT_EQ(SelectionWraps() ? 1 : 5, pending_state_item()->GetCommand());
}

TEST_F(MenuControllerTest, DeleteChildButtonView) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);

  // Handle searching for 'f'; should find "Four".
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  const View* const buttons_view = menu_item()->GetSubmenu()->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);
  GET_CHILD_BUTTON(button3, buttons_view, 2);
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_FALSE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());

  // Increment twice to move selection to |button2|.
  IncrementSelection();
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_TRUE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());

  // Delete |button2| while it is hot-tracked.
  // This should update MenuController via ViewHierarchyChanged and reset
  // |hot_button_|.
  delete button2;

  // Incrementing selection should now set hot-tracked item to |button1|.
  // It should not crash.
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_TRUE(button1->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());
}

// Verifies that the child button is hot tracked after the host menu item is
// selected by `MenuController::SelectItemAndOpenSubmenu()`.
TEST_F(MenuControllerTest, ChildButtonHotTrackedAfterMenuItemSelection) {
  CreateMenu();
  // Add a menu item which owns a button as child.
  MenuItemView* const hosting_menu_item =
      AddButtonMenuItems(/*single_child=*/true);
  ASSERT_FALSE(hosting_menu_item->IsSelected());
  GET_CHILD_BUTTON(button, hosting_menu_item, 0);
  EXPECT_FALSE(button->IsHotTracked());

  menu_controller()->SelectItemAndOpenSubmenu(hosting_menu_item);
  EXPECT_TRUE(hosting_menu_item->IsSelected());
  EXPECT_TRUE(button->IsHotTracked());
}

// Verifies that the child button of the menu item which is under mouse
// hovering is hot tracked (https://crbug.com/1135000).
TEST_F(MenuControllerTest, ChildButtonHotTrackedAfterMouseMove) {
  CreateMenu();
  // Add a menu item which owns a button as child.
  const MenuItemView* const hosting_menu_item =
      AddButtonMenuItems(/*single_child=*/true);
  GET_CHILD_BUTTON(button, hosting_menu_item, 0);
  EXPECT_FALSE(button->IsHotTracked());

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location = View::ConvertPointToTarget(
      button, submenu, button->GetLocalBounds().CenterPoint());
  ProcessMouseMoved(
      submenu, ui::MouseEvent(ui::EventType::kMouseMoved, location, location,
                              ui::EventTimeForNow(), 0, 0));

  // After the mouse moves to `button`, `button` should be hot tracked.
  EXPECT_EQ(button, hot_button());
  EXPECT_TRUE(button->IsHotTracked());
}

// Creates a menu with Button child views, simulates running a nested
// menu and tests that existing the nested run restores hot-tracked child
// view.
TEST_F(MenuControllerTest, ChildButtonHotTrackedWhenNested) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);

  // Handle searching for 'f'; should find "Four".
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  const View* const buttons_view = menu_item()->GetSubmenu()->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);
  GET_CHILD_BUTTON(button3, buttons_view, 2);
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_FALSE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());

  // Increment twice to move selection to |button2|.
  IncrementSelection();
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_TRUE(button2->IsHotTracked());
  EXPECT_FALSE(button3->IsHotTracked());
  EXPECT_EQ(button2, hot_button());

  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  // |button2| should stay in hot-tracked state but menu controller should not
  // track it anymore (preventing resetting hot-tracked state when changing
  // selection while a nested run is active).
  EXPECT_TRUE(button2->IsHotTracked());
  EXPECT_EQ(nullptr, hot_button());

  // Setting hot-tracked button while nested should get reverted when nested
  // menu run ends.
  SetHotTrackedButton(button1);
  EXPECT_TRUE(button1->IsHotTracked());
  EXPECT_EQ(button1, hot_button());

  // Setting the hot tracked state twice on the same button via the
  // menu controller should still set the hot tracked state on the button
  // again.
  button1->SetHotTracked(false);
  SetHotTrackedButton(button1);
  EXPECT_TRUE(button1->IsHotTracked());
  EXPECT_EQ(button1, hot_button());

  ExitMenuRun();
  EXPECT_FALSE(button1->IsHotTracked());
  EXPECT_TRUE(button2->IsHotTracked());
  EXPECT_EQ(button2, hot_button());
}

TEST_F(MenuControllerTest, SetHotTrackedButtonScrollsIntoView) {
  CreateMenu();
  MenuItemView* const top_item = menu_item()->GetSubmenu()->GetMenuItemAt(0);
  auto* const top_button = top_item->AddChildView(
      std::make_unique<LabelButton>(Button::PressedCallback(), u"Top"));
  top_button->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Add enough items so shrinking the menu height still leaves plenty of
  // viewport for `top_button` while clipping `bottom_button` out of view.
  for (int i = 10; i < 20; ++i) {
    menu_item()->AppendMenuItem(i, u"Item");
  }

  MenuItemView* const bottom_item = AddButtonMenuItems(/*single_child=*/true);
  GET_CHILD_BUTTON(bottom_button, bottom_item, 0);

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuHost::InitParams params;
  params.parent = owner();
  params.bounds = gfx::Rect(GetPreferredSizeForSubmenu(*submenu));
  params.bounds.set_height(params.bounds.height() / 2);
  submenu->ShowAt(params);

  // Initially, `top_button` is fully visible and `bottom_button` is clipped.
  ASSERT_EQ(top_button->GetVisibleBounds(), top_button->GetLocalBounds());
  ASSERT_NE(bottom_button->GetVisibleBounds(), bottom_button->GetLocalBounds());

  // Hot-tracking `bottom_button` should scroll it fully into view.
  SetHotTrackedButton(bottom_button);
  EXPECT_EQ(bottom_button->GetVisibleBounds(), bottom_button->GetLocalBounds());
  EXPECT_NE(top_button->GetVisibleBounds(), top_button->GetLocalBounds());

  // Hot-tracking `top_button` should scroll it back into view.
  SetHotTrackedButton(top_button);
  EXPECT_EQ(top_button->GetVisibleBounds(), top_button->GetLocalBounds());
}

// Tests that destroying a non-root MenuItemView subtree notifies the
// MenuController so it drops its references to the destroyed items. Only the
// root item holds a direct controller pointer, so the destructor has to walk up
// to the root. Regression test for crbug.com/571434516.
TEST_F(MenuControllerTest, NonRootItemDestructionClearsControllerState) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  MenuItemView* const child = submenu_item->AppendMenuItem(11, u"Child");
  ShowSubmenu(submenu_item->GetSubmenu());
  SetState(child);
  ASSERT_EQ(child, pending_state_item());

  // Detach and destroy the subtree directly, bypassing ChildrenChanged() (which
  // would move the selection away first).
  menu_item()->GetSubmenu()->RemoveChildViewT(submenu_item).reset();

  EXPECT_EQ(nullptr, pending_state_item());
  EXPECT_EQ(nullptr, menu_controller()->GetSelectedMenuItem());
}

// Tests that a menu opened asynchronously, will notify its
// MenuControllerDelegate when Accept is called.
TEST_F(MenuControllerTest, AsynchronousAccept) {
  CreateMenu();

  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  MenuItemView* const accepted = menu_item()->GetSubmenu()->GetMenuItemAt(0);
  constexpr int kEventFlags = 42;
  Accept(accepted, kEventFlags);

  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(accepted, menu_controller_delegate()->on_menu_closed_menu());
  EXPECT_EQ(kEventFlags,
            menu_controller_delegate()->on_menu_closed_mouse_event_flags());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            menu_controller_delegate()->on_menu_closed_notify_type());
}

// Tests that a menu opened asynchronously, will notify its
// MenuControllerDelegate when CancelAll is called.
TEST_F(MenuControllerTest, AsynchronousCancelAll) {
  CreateMenu();
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  menu_controller()->Cancel(MenuController::ExitType::kAll);
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(nullptr, menu_controller_delegate()->on_menu_closed_menu());
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_mouse_event_flags());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            menu_controller_delegate()->on_menu_closed_notify_type());
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

// Tests that canceling a nested menu restores the previous
// MenuControllerDelegate, and notifies each delegate.
TEST_F(MenuControllerTest, AsynchronousNestedDelegate) {
  CreateMenu();
  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  EXPECT_EQ(nested_delegate.get(), current_controller_delegate());
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  menu_controller()->Cancel(MenuController::ExitType::kAll);
  EXPECT_EQ(menu_controller_delegate(), current_controller_delegate());
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(1, nested_delegate->on_menu_closed_called());
  EXPECT_EQ(nullptr, nested_delegate->on_menu_closed_menu());
  EXPECT_EQ(0, nested_delegate->on_menu_closed_mouse_event_flags());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            nested_delegate->on_menu_closed_notify_type());
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

// Tests that dropping within an asynchronous menu does not hide the menu.
TEST_F(MenuControllerTest, AsynchronousPerformDrop) {
  CreateMenu();
  SubmenuView* const source = menu_item()->GetSubmenu();
  MenuItemView* const target = source->GetMenuItemAt(0);

  SetDropMenuItem(target, MenuDelegate::DropPosition::kAfter);

  ui::OSExchangeData drop_data;
  gfx::PointF location(target->origin());
  const ui::DropTargetEvent target_event(drop_data, location, location,
                                         ui::DragDropTypes::DRAG_MOVE);
  DragOperation output_drag_op = DragOperation::kNone;
  menu_controller()
      ->GetDropCallback(source, target_event)
      .Run(target_event, output_drag_op,
           /*drag_image_layer_owner=*/nullptr);

  EXPECT_TRUE(static_cast<test::TestMenuDelegate*>(target->GetDelegate())
                  ->is_drop_performed());
  EXPECT_TRUE(showing());
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());
}

// Tests that dragging within an asynchronous menu notifies the
// MenuControllerDelegate for shutdown.
TEST_F(MenuControllerTest, AsynchronousDragComplete) {
  CreateMenu();
  TestDragCompleteThenDestroyOnMenuClosed();

  menu_controller()->OnDragDropWillStart();
  menu_controller()->OnDragDropCompleted(true);

  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(nullptr, menu_controller_delegate()->on_menu_closed_menu());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            menu_controller_delegate()->on_menu_closed_notify_type());
}

// Tests that completing drag with `should_close` set to false will not close
// the menu.
TEST_F(MenuControllerTest, AsynchronousDragCompleteWithoutClose) {
  CreateMenu();
  TestDragCompleteThenDestroyOnMenuClosed();

  menu_controller()->OnDragDropWillStart();
  menu_controller()->OnDragDropCompleted(false);

  // TODO(crbug.com/375959961): For X11, the menu is closed on drag completion
  // because the native widget's state is not properly updated.
  int expected_closes = 0;
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnX11ForTest()) {
    expected_closes = 1;
  }
#endif
  EXPECT_EQ(expected_closes,
            menu_controller_delegate()->on_menu_closed_called());
  menu_controller_delegate()->set_on_menu_closed_callback({});
}

// Tests that if Cancel is called during a drag, that OnMenuClosed is still
// notified when the drag completes.
TEST_F(MenuControllerTest, AsynchronousCancelDuringDrag) {
  CreateMenu();
  TestDragCompleteThenDestroyOnMenuClosed();

  menu_controller()->OnDragDropWillStart();
  menu_controller()->Cancel(MenuController::ExitType::kAll);
  menu_controller()->OnDragDropCompleted(true);

  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(nullptr, menu_controller_delegate()->on_menu_closed_menu());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            menu_controller_delegate()->on_menu_closed_notify_type());
}

// Tests that if a menu is destroyed while drag operations are occurring, that
// the MenuHost does not crash as the drag completes.
TEST_F(MenuControllerTest, AsynchronousDragHostDeleted) {
  CreateMenu();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuHost* const host = menu_host_for_submenu(submenu);
  MenuHostOnDragDropWillStart(host);
  submenu->Close();
  DestroyMenuItem();
  MenuHostOnDragDropCompleted(host);
}

// Tests that getting the drop callback does not hide the menu.
TEST_F(MenuControllerTest, AsyncDropCallback) {
  CreateMenu();
  SubmenuView* const source = menu_item()->GetSubmenu();
  MenuItemView* const target = source->GetMenuItemAt(0);

  SetDropMenuItem(target, MenuDelegate::DropPosition::kAfter);

  ui::OSExchangeData drop_data;
  gfx::PointF location(target->origin());
  const ui::DropTargetEvent target_event(drop_data, location, location,
                                         ui::DragDropTypes::DRAG_MOVE);
  auto drop_cb = menu_controller()->GetDropCallback(source, target_event);

  const auto* const menu_delegate =
      static_cast<test::TestMenuDelegate*>(target->GetDelegate());
  EXPECT_FALSE(menu_delegate->is_drop_performed());
  EXPECT_TRUE(showing());
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  DragOperation output_drag_op;
  std::move(drop_cb).Run(target_event, output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  EXPECT_TRUE(menu_delegate->is_drop_performed());
}

// Tests that getting the drop callback hides the menu when it's being shown for
// a drop.
TEST_F(MenuControllerForDropTest, AsyncDropCallback) {
  CreateMenu();
  SubmenuView* const source = menu_item()->GetSubmenu();
  MenuItemView* const target = source->GetMenuItemAt(0);

  SetDropMenuItem(target, MenuDelegate::DropPosition::kAfter);

  ui::OSExchangeData drop_data;
  gfx::PointF location(target->origin());
  const ui::DropTargetEvent target_event(drop_data, location, location,
                                         ui::DragDropTypes::DRAG_MOVE);
  auto drop_cb = menu_controller()->GetDropCallback(source, target_event);

  const auto* const menu_delegate =
      static_cast<test::TestMenuDelegate*>(target->GetDelegate());
  EXPECT_FALSE(menu_delegate->is_drop_performed());
  EXPECT_FALSE(showing());
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());

  DragOperation output_drag_op;
  std::move(drop_cb).Run(target_event, output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  EXPECT_TRUE(menu_delegate->is_drop_performed());
}

TEST_F(MenuControllerForDropTest, OnMouseReleasedIgnored) {
  CreateMenu();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const target = submenu->GetMenuItemAt(0);
  const gfx::Point press_location = target->bounds().CenterPoint();
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, press_location,
                              press_location, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));

  // The command shouldn't be executed if this menu is open for a drop.
  EXPECT_EQ(menu_delegate()->execute_command_id(),
            test::TestMenuDelegate::kInvalidExecuteCommandId);
  EXPECT_EQ(menu_controller_delegate()->on_menu_closed_called(), 0);
  EXPECT_TRUE(showing());
}

// Widget destruction and cleanup occurs on the MessageLoop after the
// MenuController has been destroyed. A MenuHostRootView should not attempt to
// access a destroyed MenuController. This test should not cause a crash.
TEST_F(MenuControllerTest, HostReceivesInputBeforeDestruction) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location =
      submenu->bounds().bottom_right() + gfx::Vector2d(1, 1);

  // Normally created as the full Widget is brought up. Explicitly created
  // here for testing.
  std::unique_ptr<MenuHostRootView> root_view(
      CreateMenuHostRootView(menu_host_for_submenu(submenu)));
  DestroyMenuController();

  // This should not attempt to access the destroyed MenuController and should
  // not crash.
  root_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved, location,
                                         location, ui::EventTimeForNow(),
                                         ui::EF_LEFT_MOUSE_BUTTON, 0));
}

// Tests that an asynchronous menu nested within an asynchronous menu closes
// both menus, and notifies both delegates.
TEST_F(MenuControllerTest, DoubleAsynchronousNested) {
  CreateMenu();
  // Nested run
  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  menu_controller()->Cancel(MenuController::ExitType::kAll);
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(1, nested_delegate->on_menu_closed_called());
}

// Tests that setting send_gesture_events_to_owner flag forwards gesture
// events to owner and the forwarding stops when the current gesture sequence
// ends.
TEST_F(MenuControllerTest, PreserveGestureForOwner) {
  // Don't show menu yet; test uses custom kBottomCenter anchor position.
  CreateMenu({.show = false});
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kBottomCenter);
  ShowSubmenu();

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location =
      submenu->GetLocalBounds().bottom_left() + gfx::Vector2d(0, 10);
  const ui::GestureEvent event(
      location.x(), location.y(), 0, ui::EventTimeForNow(),
      ui::GestureEventDetails(ui::EventType::kGestureScrollBegin));

  // Gesture events should not be forwarded if the flag is not set.
  EXPECT_EQ(owner_gesture_count(), 0);
  EXPECT_FALSE(menu_controller()->send_gesture_events_to_owner());
  ProcessGestureEvent(submenu, event);
  EXPECT_EQ(owner_gesture_count(), 0);

  // The menu's owner should receive gestures triggered outside the menu.
  menu_controller()->set_send_gesture_events_to_owner(true);
  ProcessGestureEvent(submenu, event);
  EXPECT_EQ(owner_gesture_count(), 1);

  const ui::GestureEvent event2(
      location.x(), location.y(), 0, ui::EventTimeForNow(),
      ui::GestureEventDetails(ui::EventType::kGestureEnd));

  ProcessGestureEvent(submenu, event2);
  EXPECT_EQ(owner_gesture_count(), 2);

  // EventType::kGestureEnd resets the |send_gesture_events_to_owner_| flag, so
  // further gesture events should not be sent to the owner.
  ProcessGestureEvent(submenu, event2);
  EXPECT_EQ(owner_gesture_count(), 2);
}

#if defined(USE_AURA)
// Tests that setting `send_gesture_events_to_owner` flag forwards gesture
// events to the NativeView specified for gestures and not the owner's
// NativeView.
TEST_F(MenuControllerTest, ForwardsEventsToNativeViewForGestures) {
  // Don't show menu yet; test uses custom kBottomCenter anchor position.
  CreateMenu({.show = false});
  aura::test::EventCountDelegate child_delegate;
  auto child_window = std::make_unique<aura::Window>(&child_delegate);
  child_window->Init(ui::LAYER_TEXTURED);
  owner()->GetNativeView()->AddChild(child_window.get());

  // Ensure menu is closed before running with the menu with `child_window` as
  // the NativeView for gestures.
  menu_controller()->Cancel(MenuController::ExitType::kAll);

  menu_controller()->Run(
      owner(), nullptr, menu_item(), gfx::Rect(),
      MenuAnchorPosition::kBottomCenter, ui::mojom::MenuSourceType::kNone,
      MenuController::MenuType::kNormal, false, child_window.get());
  ShowSubmenu(nullptr, [&](auto& params) {
    params.native_view_for_gestures = child_window.get();
  });

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location =
      submenu->GetLocalBounds().bottom_left() + gfx::Vector2d(0, 10);
  const ui::GestureEvent event(
      location.x(), location.y(), 0, ui::EventTimeForNow(),
      ui::GestureEventDetails(ui::EventType::kGestureScrollBegin));

  // Gesture events should not be forwarded to either the `child_window` or
  // the hosts native window if the flag is not set.
  EXPECT_EQ(0, owner_gesture_count());
  EXPECT_EQ(0, child_delegate.GetGestureCountAndReset());
  EXPECT_FALSE(menu_controller()->send_gesture_events_to_owner());
  ProcessGestureEvent(submenu, event);
  EXPECT_EQ(0, owner_gesture_count());
  EXPECT_EQ(0, child_delegate.GetGestureCountAndReset());

  // The `child_window` should receive gestures triggered outside the menu.
  menu_controller()->set_send_gesture_events_to_owner(true);
  ProcessGestureEvent(submenu, event);
  EXPECT_EQ(0, owner_gesture_count());
  EXPECT_EQ(1, child_delegate.GetGestureCountAndReset());

  const ui::GestureEvent event2(
      location.x(), location.y(), 0, ui::EventTimeForNow(),
      ui::GestureEventDetails(ui::EventType::kGestureEnd));
  ProcessGestureEvent(submenu, event2);
  EXPECT_EQ(0, owner_gesture_count());
  EXPECT_EQ(1, child_delegate.GetGestureCountAndReset());

  // EventType::kGestureEnd resets the `send_gesture_events_to_owner_` flag, so
  // further gesture events should not be sent to the `child_window`.
  ProcessGestureEvent(submenu, event2);
  EXPECT_EQ(0, owner_gesture_count());
  EXPECT_EQ(0, child_delegate.GetGestureCountAndReset());
}
#endif

// Tests that touch outside menu does not closes the menu when forwarding
// gesture events to owner.
TEST_F(MenuControllerTest, NoTouchCloseWhenSendingGesturesToOwner) {
  CreateMenu();

  // Owner wants the gesture events.
  menu_controller()->set_send_gesture_events_to_owner(true);

  // Show a sub menu and touch outside of it.
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location =
      submenu->GetLocalBounds().bottom_right() + gfx::Vector2d(1, 1);
  const ui::TouchEvent touch_event(
      ui::EventType::kTouchPressed, location, ui::EventTimeForNow(),
      ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  ProcessTouchEvent(submenu, touch_event);

  // Menu should still be visible.
  EXPECT_TRUE(showing());

  // The current gesture sequence ends.
  ProcessGestureEvent(
      submenu,
      ui::GestureEvent(location.x(), location.y(), 0, ui::EventTimeForNow(),
                       ui::GestureEventDetails(ui::EventType::kGestureEnd)));

  // Touch outside again and menu should be closed.
  ProcessTouchEvent(submenu, touch_event);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(showing());
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

// Tests that a nested menu does not crash when trying to repost events that
// occur outside of the bounds of the menu. Instead a proper shutdown should
// occur.
TEST_F(MenuControllerTest, AsynchronousRepostEvent) {
  CreateMenu();

  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  EXPECT_EQ(nested_delegate.get(), current_controller_delegate());
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  // Show a sub menu to target with a pointer selection. However have the
  // event occur outside of the bounds of the entire menu.
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location =
      submenu->GetLocalBounds().bottom_right() + gfx::Vector2d(1, 1);

  // When attempting to select outside of all menus this should lead to a
  // shutdown. This should not crash while attempting to repost the event.
  SetSelectionOnPointerDown(
      submenu,
      ui::MouseEvent(ui::EventType::kMousePressed, location, location,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  views::test::WaitForMenuClosureAnimation();

  EXPECT_EQ(menu_controller_delegate(), current_controller_delegate());
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(1, nested_delegate->on_menu_closed_called());
  EXPECT_EQ(nullptr, nested_delegate->on_menu_closed_menu());
  EXPECT_EQ(0, nested_delegate->on_menu_closed_mouse_event_flags());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            nested_delegate->on_menu_closed_notify_type());
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

// Tests that clicking outside the menu (including on the owning MenuButton)
// releases the button's pressed lock immediately while the Mac closure
// animation runs, and that activating the MenuButton again interrupts any
// in-progress closure animation so the menu can reopen.
TEST_F(MenuControllerTest, RepostEventReleasesPressedLockAndAllowsReopen) {
  CreateMenu();

  bool reopened_while_not_showing = false;
  auto* button = owner()->SetContentsView(
      std::make_unique<MenuButton>(base::BindLambdaForTesting([&]() {
                                     reopened_while_not_showing = !showing();
                                   }),
                                   u"Menu Button"));
  button->SetBoundsRect(gfx::Rect(200, 0, 50, 50));

  menu_controller()->Run(owner(), button->button_controller(), menu_item(),
                         button->GetBoundsInScreen(),
                         MenuAnchorPosition::kTopLeft);
  EXPECT_EQ(Button::STATE_PRESSED, button->GetState());

  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point button_loc = View::ConvertPointFromScreen(
      submenu, button->GetBoundsInScreen().CenterPoint());

  SetSelectionOnPointerDown(
      submenu,
      ui::MouseEvent(ui::EventType::kMousePressed, button_loc, button_loc,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));

  // The button's pressed lock should be released immediately (without waiting
  // for MenuClosureAnimationMac) so the 100ms post-close debounce starts right
  // away.
  EXPECT_NE(Button::STATE_PRESSED, button->GetState());

  // Activating the button while the closure animation may still be in flight
  // should finish canceling the closing menu before running the button
  // callback.
  button->button_controller()->Activate(nullptr);
  EXPECT_TRUE(reopened_while_not_showing);
  EXPECT_FALSE(showing());
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
}

// Showing the menu may synchronously delete the MenuButton that opened it.
// Code should defer deletion, but Run() should tolerate it.
TEST_F(MenuControllerTest, ButtonDeletedWhileShowingMenu) {
  class WillShowMenuDelegate : public test::TestMenuDelegate {
   public:
    explicit WillShowMenuDelegate(base::OnceClosure on_show)
        : on_show_(std::move(on_show)) {}
    void WillShowMenu(MenuItemView* menu) override {
      if (on_show_) {
        std::move(on_show_).Run();
      }
    }

   private:
    base::OnceClosure on_show_;
  };

  CreateMenu({.show = false});
  auto* button = owner()->SetContentsView(
      std::make_unique<MenuButton>(Button::PressedCallback(), u"Menu Button"));
  ViewTracker button_tracker(button);
  // Delete the button while showing the menu (unsupported, see above).
  WillShowMenuDelegate delegate(base::BindLambdaForTesting(
      [&] { owner()->SetContentsView(std::make_unique<View>()); }));
  auto menu_item = std::make_unique<MenuItemView>(&delegate);
  menu_item->AppendMenuItem(1, u"One");
  menu_item->SetController(menu_controller());

  menu_controller()->Run(owner(), button->button_controller(), menu_item.get(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft);
  EXPECT_FALSE(button_tracker.view());
  EXPECT_TRUE(showing());
  menu_controller()->Cancel(MenuController::ExitType::kAll);
}

// Tests that an asynchronous menu reposts touch events that occur outside of
// the bounds of the menu, and that the menu closes.
TEST_F(MenuControllerTest, AsynchronousTouchEventRepostEvent) {
  CreateMenu();

  // Show a sub menu to target with a touch event. However have the event
  // occur outside of the bounds of the entire menu.
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location =
      submenu->GetLocalBounds().bottom_right() + gfx::Vector2d(1, 1);
  ProcessTouchEvent(
      submenu,
      ui::TouchEvent(ui::EventType::kTouchPressed, location,
                     ui::EventTimeForNow(),
                     ui::PointerDetails(ui::EventPointerType::kTouch, 0)));
  views::test::WaitForMenuClosureAnimation();

  EXPECT_FALSE(showing());
  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(nullptr, menu_controller_delegate()->on_menu_closed_menu());
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_mouse_event_flags());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            menu_controller_delegate()->on_menu_closed_notify_type());
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

// Tests that having the MenuController deleted during RepostEvent does not
// cause a crash. ASAN bots should not detect use-after-free in
// MenuController.
TEST_F(MenuControllerTest, AsynchronousRepostEventDeletesController) {
  // Don't show menu yet; test adds nested delegate before running the menu.
  CreateMenu({.show = false});
  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  EXPECT_EQ(nested_delegate.get(), current_controller_delegate());
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  // Show a sub menu to target with a pointer selection. However have the
  // event occur outside of the bounds of the entire menu.
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location =
      submenu->GetLocalBounds().bottom_right() + gfx::Vector2d(1, 1);

  // This will lead to MenuController being deleted during the event repost.
  // The remainder of this test, and TearDown should not crash.
  DestroyMenuControllerOnMenuClosed(nested_delegate.get());

  // When attempting to select outside of all menus this should lead to a
  // shutdown. This should not crash while attempting to repost the event.
  SetSelectionOnPointerDown(
      submenu,
      ui::MouseEvent(ui::EventType::kMousePressed, location, location,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  views::test::WaitForMenuClosureAnimation();

  // Close to remove observers before test TearDown
  submenu->Close();
  EXPECT_EQ(1, nested_delegate->on_menu_closed_called());
}

// Tests that having the MenuController deleted during OnGestureEvent does not
// cause a crash. ASAN bots should not detect use-after-free in
// MenuController.
TEST_F(MenuControllerTest, AsynchronousGestureDeletesController) {
  // Don't show menu yet; test adds nested delegate before running the menu.
  CreateMenu({.show = false});

  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  EXPECT_EQ(nested_delegate.get(), current_controller_delegate());
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);

  // Show a sub menu to target with a tap event.
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const gfx::Point location = submenu->GetMenuItemAt(0)->bounds().CenterPoint();

  // This will lead to MenuController being deleted during the processing of
  // the gesture event. The remainder of this test, and TearDown should not
  // crash.
  DestroyMenuControllerOnMenuClosed(nested_delegate.get());
  ProcessGestureEvent(
      submenu,
      ui::GestureEvent(location.x(), location.y(), 0, ui::EventTimeForNow(),
                       ui::GestureEventDetails(ui::EventType::kGestureTap)));
  views::test::WaitForMenuClosureAnimation();

  // Close to remove observers before test TearDown
  submenu->Close();
  EXPECT_EQ(1, nested_delegate->on_menu_closed_called());
}

// Test that the menu is properly placed where it best fits.
TEST_F(MenuControllerTest, CalculateMenuBoundsBestFitTest) {
  CreateMenu();
  const bool ignore_screen_bounds_for_menus =
      ShouldIgnoreScreenBoundsForMenus();

  // Fits in all locations -> placed below.
  MenuBoundsOptions options;
  options.anchor_bounds =
      gfx::Rect(options.menu_size.width(), options.menu_size.height(), 0, 0);
  options.monitor_bounds =
      gfx::Rect(0, 0, options.anchor_bounds.right() + options.menu_size.width(),
                options.anchor_bounds.bottom() + options.menu_size.height());
  gfx::Rect expected(options.anchor_bounds.x(), options.anchor_bounds.bottom(),
                     options.menu_size.width(), options.menu_size.height());
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  // Fits above and to both sides -> placed above.
  options.monitor_bounds.set_height(options.anchor_bounds.bottom());
  expected.set_y(
      options.anchor_bounds.y() -
      (ignore_screen_bounds_for_menus ? 0 : options.menu_size.height()));
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  // Fits on both sides, prefer right -> placed right.
  options.anchor_bounds.set_y(options.menu_size.height() / 2);
  options.monitor_bounds.set_height(options.menu_size.height());
  if (ignore_screen_bounds_for_menus) {
    expected.set_y(options.anchor_bounds.y());
  } else {
    expected.set_origin(
        {options.anchor_bounds.right(), options.monitor_bounds.y()});
  }
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  // Fits only on left -> placed left.
  options.monitor_bounds.set_width(options.anchor_bounds.right());
  if (!ignore_screen_bounds_for_menus) {
    expected.set_x(options.anchor_bounds.x() - options.menu_size.width());
  }
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  // Fits on both sides, prefer left -> placed left.
  options.menu_anchor = MenuAnchorPosition::kTopRight;
  options.monitor_bounds.set_width(options.anchor_bounds.right() +
                                   options.menu_size.width());
  if (ignore_screen_bounds_for_menus) {
    expected.set_x(options.anchor_bounds.right() - options.menu_size.width());
  }
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  // Fits only on right -> placed right.
  options.anchor_bounds.set_x(0);
  expected.set_x(
      options.anchor_bounds.right() -
      (ignore_screen_bounds_for_menus ? options.menu_size.width() : 0));
  EXPECT_EQ(expected, CalculateMenuBounds(options));
}

// Tests that the menu is properly placed according to its anchor.
TEST_F(MenuControllerTest, CalculateMenuBoundsAnchorTest) {
  CreateMenu();
  MenuBoundsOptions options = {.menu_anchor = MenuAnchorPosition::kTopLeft};
  gfx::Rect expected(options.anchor_bounds.x(), options.anchor_bounds.bottom(),
                     options.menu_size.width(), options.menu_size.height());
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  options.menu_anchor = MenuAnchorPosition::kTopRight;
  expected.set_x(options.anchor_bounds.right() - options.menu_size.width());
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  // Menu will be placed above or below with an offset.
  options.menu_anchor = MenuAnchorPosition::kBottomCenter;
  constexpr int kTouchYPadding = 15;

  // Menu fits above -> placed above.
  expected.set_origin(
      {options.anchor_bounds.x() +
           (options.anchor_bounds.width() - options.menu_size.width()) / 2,
       options.anchor_bounds.y() - options.menu_size.height() -
           kTouchYPadding});
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  // Menu does not fit above -> placed below.
  options.anchor_bounds = gfx::Rect(options.menu_size.width(),
                                    options.menu_size.height() / 2, 0, 0);
  expected.set_origin(
      {options.anchor_bounds.x() +
           (options.anchor_bounds.width() - options.menu_size.width()) / 2,
       (ShouldIgnoreScreenBoundsForMenus()
            ? (-options.anchor_bounds.bottom() - kTouchYPadding)
            : options.anchor_bounds.y() + kTouchYPadding)});
  EXPECT_EQ(expected, CalculateMenuBounds(options));
}

// Regression test for https://crbug.com/1217711
TEST_F(MenuControllerTest, MenuAnchorPositionFlippedInRtl) {
  CreateMenu();
  ASSERT_FALSE(base::i18n::IsRTL());

  // Test the AdjustAnchorPositionForRtl() method directly, rather than
  // running the menu, because it's awkward to access the menu's window. Also,
  // the menu bounds are already tested separately.
  constexpr struct {
    MenuAnchorPosition original_position;
    MenuAnchorPosition mirrored_position;
  } kPositions[] = {
      {MenuAnchorPosition::kTopLeft, MenuAnchorPosition::kTopRight},
      {MenuAnchorPosition::kBubbleTopLeft, MenuAnchorPosition::kBubbleTopRight},
      {MenuAnchorPosition::kBubbleLeft, MenuAnchorPosition::kBubbleRight},
      {MenuAnchorPosition::kBubbleBottomLeft,
       MenuAnchorPosition::kBubbleBottomRight}};

  for (const auto& position : kPositions) {
    EXPECT_EQ(position.original_position,
              AdjustAnchorPositionForRtl(position.original_position));
    EXPECT_EQ(position.mirrored_position,
              AdjustAnchorPositionForRtl(position.mirrored_position));
  }

  {
    base::i18n::ScopedRTLForTesting scoped_rtl(true);

    // Anchor positions are left/right flipped in RTL.
    for (const auto& position : kPositions) {
      EXPECT_EQ(position.mirrored_position,
                AdjustAnchorPositionForRtl(position.original_position));
      EXPECT_EQ(position.original_position,
                AdjustAnchorPositionForRtl(position.mirrored_position));
    }
  }
}

TEST_F(MenuControllerTest, CalculateMenuBoundsMonitorFitTest) {
  CreateMenu();
  constexpr gfx::Rect kMonitorBounds(0, 0, 100, 100);
  MenuBoundsOptions options = {
      .anchor_bounds = gfx::Rect(),
      .monitor_bounds = kMonitorBounds,
      .menu_size =
          gfx::Size(kMonitorBounds.width() / 2, kMonitorBounds.height() * 2)};
  gfx::Rect expected(options.anchor_bounds.x(), options.anchor_bounds.bottom(),
                     options.menu_size.width(), kMonitorBounds.height());
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  options.menu_size =
      gfx::Size(kMonitorBounds.width() * 2, kMonitorBounds.height() / 2);
  expected.set_size({kMonitorBounds.width(), options.menu_size.height()});
  EXPECT_EQ(expected, CalculateMenuBounds(options));

  options.menu_size =
      gfx::Size(kMonitorBounds.width() * 2, kMonitorBounds.height() * 2);
  expected.set_size(kMonitorBounds.size());
  EXPECT_EQ(expected, CalculateMenuBounds(options));
}

// Test that menus show up on screen with non-zero sized anchors.
TEST_P(MenuControllerTest, TestMenuFitsOnScreen) {
  CreateMenu();
  // Simulate multiple display layouts.
  constexpr int kDisplaySize = 500;
  constexpr int kCoords[] = {-kDisplaySize, 0, kDisplaySize};
  for (int x : kCoords) {
    for (int y : kCoords) {
      const gfx::Rect monitor_bounds(x, y, kDisplaySize, kDisplaySize);
      for (auto position : kBubblePositions) {
        TestMenuFitsOnScreen(position, monitor_bounds);
      }
    }
  }
}

// Test that menus show up on screen with zero sized anchors.
TEST_P(MenuControllerTest, TestMenuFitsOnScreenSmallAnchor) {
  CreateMenu();
  // Simulate multiple display layouts.
  constexpr int kDisplaySize = 500;
  constexpr int kCoords[] = {-kDisplaySize, 0, kDisplaySize};
  for (int x : kCoords) {
    for (int y : kCoords) {
      const gfx::Rect monitor_bounds(x, y, kDisplaySize, kDisplaySize);
      for (auto position : kBubblePositions) {
        TestMenuFitsOnScreenSmallAnchor(position, monitor_bounds);
      }
    }
  }
}

// Test that menus fit a small screen.
TEST_P(MenuControllerTest, TestMenuFitsOnSmallScreen) {
  CreateMenu();
  // Simulate multiple display layouts.
  constexpr int kDisplaySize = 500;
  constexpr int kCoords[] = {-kDisplaySize, 0, kDisplaySize};
  for (int x : kCoords) {
    for (int y : kCoords) {
      const gfx::Rect monitor_bounds(x, y, kDisplaySize, kDisplaySize);
      for (auto position : kBubblePositions) {
        TestMenuFitsOnSmallScreen(position, monitor_bounds);
      }
    }
  }
}

// Test that submenus are displayed within the screen bounds on smaller
// screens.
TEST_P(MenuControllerTest, TestSubmenuFitsOnScreen) {
  CreateMenu();
  menu_controller()->set_use_ash_system_ui_layout(true);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const std::vector<MenuItemView*> menu_items = submenu->GetMenuItems();
  std::ranges::for_each(base::span(menu_items).subspan<1>(),
                        [&](auto* item) { menu_item()->RemoveMenuItem(item); });
  MenuItemView* const sub_item = submenu->GetMenuItemAt(0);
  sub_item->AppendMenuItem(11, u"Subitem.One");

  const int menu_width = MenuConfig::instance().touchable_menu_min_width;
  const gfx::Size parent_size(menu_width, menu_width);
  const gfx::Size parent_size_wide(menu_width * 2, menu_width);
  const int display_width = parent_size.width() * 3;
  const int display_height = parent_size.height() * 3;
  for (auto menu_position : {MenuAnchorPosition::kBubbleTopLeft,
                             MenuAnchorPosition::kBubbleTopRight}) {
    // Simulate multiple display layouts.
    for (int x : {-display_width, 0, display_width}) {
      for (int y : {-display_height, 0, display_height}) {
        const gfx::Rect monitor_bounds(x, y, display_width, display_height);
        const int x_min = monitor_bounds.x();
        const int x_max = monitor_bounds.right() - parent_size.width();
        const int y_min = monitor_bounds.y();
        const int y_max = monitor_bounds.bottom() - parent_size.height();
        for (const auto& origin :
             {gfx::Point(x_min, y_min), gfx::Point(x_max, y_min),
              gfx::Point((x_min + x_max) / 2, y_min),
              gfx::Point(x_min, (y_min + y_max) / 2),
              gfx::Point(x_min, y_max)}) {
          TestSubmenuFitsOnScreen(sub_item, monitor_bounds,
                                  gfx::Rect(origin, parent_size),
                                  menu_position);
        }

        // Extra wide menu: test with insufficient room on both sides.
        TestSubmenuFitsOnScreen(
            sub_item, monitor_bounds,
            gfx::Rect(gfx::Point(x_min + (x_max - x_min) / 4, y_min),
                      parent_size_wide),
            menu_position);
      }
    }
  }
}

// Test that submenus are anchored to the parent item's highlight (rather than
// its full bounds) so the hover states of the parent item and the submenu abut.
TEST_P(MenuControllerTest, SubmenuAnchoredToParentItemHighlight) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const std::vector<MenuItemView*> menu_items = submenu->GetMenuItems();
  std::ranges::for_each(base::span(menu_items).subspan<1>(),
                        [&](auto* item) { menu_item()->RemoveMenuItem(item); });
  MenuItemView* const sub_item = submenu->GetMenuItemAt(0);
  sub_item->AppendMenuItem(11, u"Subitem.One");

  // Put the parent menu onscreen, far from the monitor edges so the submenu
  // never flips sides, so that `sub_item` has valid screen bounds.
  const gfx::Rect parent_bounds(900, 100, 200, 40);
  ShowSubmenu(submenu, [&](auto& params) {
    params.bounds = parent_bounds;
    params.bounds.Inset(-submenu->GetScrollViewContainer()->GetInsets());
  });

  const MenuBoundsOptions options = {
      .monitor_bounds = gfx::Rect(0, 0, 2000, 2000),
      .menu_size = GetPreferredSizeForSubmenu(*sub_item->GetSubmenu())};

  ui::OwnedWindowAnchor anchor;
  const gfx::Rect bubble_bounds_without_background =
      CalculateBubbleMenuBoundsWithoutInsets(options, sub_item);
  const gfx::Rect bounds_without_background =
      CalculateMenuBounds(options, sub_item);

  constexpr int kHorizontalMargin = 12;
  constexpr int kTopPadding = 4;
  MenuItemView::MenuItemBackground background(
      ui::kColorMenuBackground, /*top_radius=*/0, /*bottom_radius=*/0,
      kHorizontalMargin);
  background.top_padding = kTopPadding;
  sub_item->SetMenuItemBackground(background);
  EXPECT_EQ(
      sub_item->GetHighlightInsets(),
      gfx::Insets::TLBR(kTopPadding, kHorizontalMargin, 0, kHorizontalMargin));

  // The submenu opens towards the trailing side: right in LTR, left in RTL. In
  // either case, it moves towards the parent by the highlight's horizontal
  // inset, and down by the highlight's top inset.
  const int expected_dx =
      base::i18n::IsRTL() ? kHorizontalMargin : -kHorizontalMargin;

  const gfx::Rect bubble_bounds_with_background =
      CalculateBubbleMenuBoundsWithoutInsets(options, sub_item, &anchor);
  EXPECT_EQ(bubble_bounds_with_background.x(),
            bubble_bounds_without_background.x() + expected_dx);
  EXPECT_EQ(bubble_bounds_with_background.y(),
            bubble_bounds_without_background.y() + kTopPadding);
  EXPECT_EQ(anchor.anchor_rect, CalculateExpectedMenuAnchorRect(sub_item));
  const gfx::Rect item_bounds = sub_item->GetBoundsInScreen();
  EXPECT_EQ(anchor.anchor_rect,
            gfx::Rect(item_bounds.x() + kHorizontalMargin,
                      item_bounds.y() + kTopPadding,
                      item_bounds.width() - 2 * kHorizontalMargin, 1));

  const gfx::Rect bounds_with_background =
      CalculateMenuBounds(options, sub_item, &anchor);
  EXPECT_EQ(bounds_with_background.x(),
            bounds_without_background.x() + expected_dx);
  EXPECT_EQ(bounds_with_background.y(),
            bounds_without_background.y() + kTopPadding);
  EXPECT_EQ(anchor.anchor_rect, CalculateExpectedMenuAnchorRect(sub_item));

  submenu->Close();
}

// Test that a menu that was originally drawn below the anchor does not get
// squished or move above the anchor when it grows vertically and horizontally
// beyond the monitor bounds.
TEST_F(MenuControllerTest, GrowingMenuMovesLaterallyNotVertically) {
  CreateMenu();
  // We can't know the position of windows in Wayland. Thus, this case is not
  // valid for Wayland.
  if (ShouldIgnoreScreenBoundsForMenus()) {
    return;
  }

  MenuBoundsOptions options = {
      // The anchor should be near the bottom right side of the screen.
      .anchor_bounds = gfx::Rect(80, 70, 15, 10),
      .monitor_bounds = gfx::Rect(0, 0, 100, 100),
      // The menu should fit the available space, below the anchor.
      .menu_size = gfx::Size(20, 20),
  };

  // Ensure the menu is initially drawn below the bounds, and the MenuPosition
  // is set to MenuPosition::kBelowBounds;
  EXPECT_EQ(gfx::Rect(80, 80, 20, 20), CalculateMenuBounds(options));
  EXPECT_EQ(MenuItemView::MenuPosition::kBelowBounds,
            menu_item_actual_position());

  // The menu bounds are larger than the remaining space on the monitor. This
  // simulates the case where the menu has been grown vertically and
  // horizontally to where it would no longer fit on the screen.
  options.menu_size = gfx::Size(50, 50);
  options.menu_position = MenuItemView::MenuPosition::kBelowBounds;

  // The menu bounds should move left to show the wider menu, and grow to fill
  // the remaining vertical space without moving upwards.
  EXPECT_EQ(gfx::Rect(50, 80, 50, 20), CalculateMenuBounds(options));
}

#if defined(USE_AURA)
// This tests that mouse moved events from the initial position of the mouse
// when the menu was shown don't select the menu item at the mouse position.
TEST_F(MenuControllerTest, MouseAtMenuItemOnShow) {
  // Don't show menu yet; cursor is positioned before running the menu.
  CreateMenu({.show = false});
  // Most tests create an already shown menu but this test needs one that's
  // not shown, so it can show it. The mouse position is remembered when
  // the menu is shown.
  auto menu_item = std::make_unique<MenuItemView>(menu_delegate());
  const MenuItemView* const first_item = menu_item->AppendMenuItem(1, u"One");
  menu_item->AppendMenuItem(2, u"Two");
  menu_item->SetController(menu_controller());

  // Move the mouse to where the first menu item will be shown,
  // and show the menu.
  const gfx::Size item_size = first_item->CalculatePreferredSize({});
  gfx::Point location(item_size.width() / 2, item_size.height() / 2);
  GetRootWindow(owner())->MoveCursorTo(location);
  menu_controller()->Run(owner(), nullptr, menu_item.get(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);
  EXPECT_EQ(0, pending_state_item()->GetCommand());

  // Synthesize an event at the mouse position when the menu was opened.
  // It should be ignored, and selected item shouldn't change.
  SubmenuView* const submenu = menu_item->GetSubmenu();
  View::ConvertPointFromScreen(submenu, &location);
  ProcessMouseMoved(
      submenu, ui::MouseEvent(ui::EventType::kMouseMoved, location, location,
                              ui::EventTimeForNow(), 0, 0));
  EXPECT_EQ(0, pending_state_item()->GetCommand());

  // Synthesize an event at a slightly different mouse position. It
  // should cause the item under the cursor to be selected.
  location.Offset(0, 1);
  ProcessMouseMoved(
      submenu, ui::MouseEvent(ui::EventType::kMouseMoved, location, location,
                              ui::EventTimeForNow(), 0, 0));
  EXPECT_EQ(1, pending_state_item()->GetCommand());
}

// Tests that when an asynchronous menu receives a cancel event, that it
// closes.
TEST_F(MenuControllerTest, AsynchronousCancelEvent) {
  CreateMenu();
  EXPECT_EQ(MenuController::ExitType::kNone, menu_controller()->exit_type());
  ui::CancelModeEvent cancel_event;
  event_generator()->Dispatch(&cancel_event);
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

TEST_F(MenuControllerTest, WidgetStateChangeCancelsMenu) {
  CreateMenu();
  EXPECT_TRUE(showing());
  EXPECT_EQ(MenuController::ExitType::kNone, menu_controller()->exit_type());
  owner()->SetFullscreen(true);
  EXPECT_FALSE(showing());
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
class DesktopMenuControllerTest : public MenuControllerTest {
 public:
  // MenuControllerTest:
  void SetUp() override {
    set_native_widget_type(NativeWidgetType::kDesktop);
    MenuControllerTest::SetUp();
#if BUILDFLAG(IS_OZONE)
    // Parentless popup menus are not supported on Wayland because xdg_popup
    // requires a parent window. See crbug.com/529612149.
    if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
      GTEST_SKIP() << "Parentless menus are not supported on Wayland "
                      "(crbug.com/529612149)";
    }
#endif
  }
};

// Tests that menus without parent widgets do not crash in
// MenuPreTargetHandler. Having neither parent nor context pointers when
// creating a Widget is only valid in desktop Aura.
TEST_F(DesktopMenuControllerTest, RunWithoutWidgetDoesntCrash) {
  // Don't show menu yet; test runs menu with null owner widget.
  CreateMenu({.show = false});
  menu_controller()->Run(nullptr, nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);
}

TEST_F(DesktopMenuControllerTest,
       FirstMenuItemSelectedWhenOpenedFromKeyboardWithoutParent) {
  // System tray context menus (e.g. StatusIconWin) open with `parent ==
  // nullptr`. Ensure keyboard-invoked menus still auto-select the first item.
  if (!PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    GTEST_SKIP() << "Behavior not present on this platform";
  }
  CreateMenu({.show = false});
  MenuItemView* root = menu_item();
  MenuItemView* item1 = root->GetSubmenu()->GetMenuItemAt(0);
  MenuItemView* item2 = root->GetSubmenu()->GetMenuItemAt(1);
  MenuItemView* item3 = root->GetSubmenu()->GetMenuItemAt(2);

  menu_controller()->Run(/*parent=*/nullptr, /*button_controller=*/nullptr,
                         root, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kKeyboard,
                         /*menu_type=*/MenuController::MenuType::kNormal,
                         /*is_nested_drag=*/false);

  EXPECT_TRUE(item1->IsSelected());
  EXPECT_FALSE(item2->IsSelected());
  EXPECT_FALSE(item3->IsSelected());
}

TEST_F(DesktopMenuControllerTest,
       NoItemSelectedWhenOpenedFromMouseWithoutParent) {
  if (!PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    GTEST_SKIP() << "Behavior not present on this platform";
  }
  CreateMenu({.show = false});
  MenuItemView* root = menu_item();

  menu_controller()->Run(/*parent=*/nullptr, /*button_controller=*/nullptr,
                         root, gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kMouse,
                         /*menu_type=*/MenuController::MenuType::kNormal,
                         /*is_nested_drag=*/false);

  EXPECT_FALSE(root->GetSubmenu()->GetMenuItemAt(0)->IsSelected());
  EXPECT_FALSE(root->GetSubmenu()->GetMenuItemAt(1)->IsSelected());
  EXPECT_FALSE(root->GetSubmenu()->GetMenuItemAt(2)->IsSelected());
}

#endif  // BUILDFLAG(ENABLE_DESKTOP_AURA)

// Tests which key events a menu handles, depending on the window they target.
// The owner can be activated, like a browser window. By default, all windows
// share a root window, like on Ash.
class MenuControllerKeyEventTargetTest : public MenuControllerTest {
 public:
  void SetUp() override {
    if (UseDesktopWidgets()) {
      set_native_widget_type(NativeWidgetType::kDesktop);
    }
    MenuControllerTest::SetUp();
    // Let the owner be activated, like a browser window, without actually
    // activating it: platform activation changes can be asynchronous (e.g. on
    // Windows) and close the menu at an arbitrary point in the test.
    owner()->widget_delegate()->SetCanActivate(true);
    if (!UseDesktopWidgets()) {
      // The default test activation client can't determine top-level windows.
      root_window_ = GetRootWindow(owner());
      previous_activation_client_ = wm::GetActivationClient(root_window_);
      focus_controller_ =
          std::make_unique<wm::FocusController>(new TestFocusRules);
      wm::SetActivationClient(root_window_, focus_controller_.get());
#if BUILDFLAG(IS_CHROMEOS)
      // Like on Ash, widgets without a parent (e.g. hosts of parentless menus)
      // get a default context.
      test_views_delegate()->set_context(root_window_);
#endif
    }
  }

  void TearDown() override {
    // The menu observes the activation client, so destroy it first.
    DestroyMenuController();
    if (focus_controller_) {
#if BUILDFLAG(IS_CHROMEOS)
      test_views_delegate()->set_context(gfx::NativeWindow());
#endif
      wm::SetActivationClient(root_window_, previous_activation_client_);
      focus_controller_.reset();
    }
    // Both are destroyed with the root window.
    previous_activation_client_ = nullptr;
    root_window_ = nullptr;
    MenuControllerTest::TearDown();
  }

 protected:
  virtual bool UseDesktopWidgets() const { return false; }

  // Gives keyboard focus to `widget` when windows share a root window. With
  // desktop widgets, PressKeyO() dispatches key events to the widget's own
  // root window instead, which avoids platform activation changes.
  void FocusIfSharedRootWindow(Widget* widget) {
    if (!UseDesktopWidgets()) {
      widget->GetNativeWindow()->Focus();
    }
  }

  // Creates and shows another widget that can be activated, which receives
  // keyboard focus instead of the owner.
  std::unique_ptr<Widget> CreateOtherWidget() {
    std::unique_ptr<Widget> widget =
        CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET,
                         Widget::InitParams::TYPE_WINDOW);
    widget->ShowInactive();
    FocusIfSharedRootWindow(widget.get());
    return widget;
  }

  // Presses 'o' in `root_window`, targeting its focused window, if any. Returns
  // the number of key events seen by `root_window`'s pre-target handlers, i.e.
  // events that the menu didn't consume. "One" is the only item starting with
  // 'o'.
  int PressKeyO(aura::Window* root_window) {
    ui::test::TestEventHandler handler;
    root_window->AddPreTargetHandler(&handler);
    ui::test::EventGenerator generator(root_window);
    generator.PressKey(ui::VKEY_O, ui::EF_NONE);
    root_window->RemovePreTargetHandler(&handler);
    return handler.num_key_events();
  }

  void ExpectFirstItemActivated() {
    EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
    EXPECT_EQ(menu_item()->GetSubmenu()->GetMenuItemAt(0),
              menu_controller_delegate()->on_menu_closed_menu());
  }

  void ExpectCanceledWithoutActivation() {
    EXPECT_EQ(MenuController::ExitType::kAll, menu_exit_type());
    EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
    EXPECT_EQ(nullptr, menu_controller_delegate()->on_menu_closed_menu());
  }

  // Key events targeting the owner are handled by the menu.
  void TestKeyEventForOwner() {
    FocusIfSharedRootWindow(owner());
    CreateMenu();
    ASSERT_TRUE(showing());

    EXPECT_EQ(0, PressKeyO(GetRootWindow(owner())));
    ExpectFirstItemActivated();
  }

  // A key event targeting another top-level window closes the menu without
  // activating an item, and reaches the window it targets.
  void TestKeyEventForOtherWindow() {
    // Another window already has keyboard focus when the owner shows the menu.
    std::unique_ptr<Widget> other_widget = CreateOtherWidget();
    CreateMenu();
    ASSERT_TRUE(showing());
    ASSERT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

    EXPECT_EQ(1, PressKeyO(GetRootWindow(other_widget.get())));
    ExpectCanceledWithoutActivation();
  }

  // A menu whose owner and its primary window can't be activated (e.g. the
  // ChromeOS shelf) handles key events targeting the window that has keyboard
  // focus.
  void TestKeyEventWithNonActivatableOwner() {
    std::unique_ptr<Widget> menu_owner = CreateTestWidget(
        Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
    menu_owner->Show();
    ASSERT_FALSE(menu_owner->CanActivate());
    ASSERT_EQ(menu_owner.get(), menu_owner->GetPrimaryWindowWidget());
    FocusIfSharedRootWindow(owner());
    CreateMenu({.show = false});
    menu_controller()->Run(menu_owner.get(), nullptr, menu_item(), gfx::Rect(),
                           MenuAnchorPosition::kTopLeft);
    ASSERT_TRUE(showing());

    EXPECT_EQ(0, PressKeyO(GetRootWindow(owner())));
    ExpectFirstItemActivated();
  }

  // A menu owned by a widget whose primary window is the (activatable) owner(),
  // e.g. a bubble anchored to a browser window, handles key events targeting
  // the primary window, which may keep keyboard focus. `menu_owner_type`
  // determines whether the menu's owner can be activated itself.
  void TestKeyEventForPrimaryWindowOfOwner(
      Widget::InitParams::Type menu_owner_type) {
    std::unique_ptr<Widget> menu_owner = CreateSecondaryWidget(menu_owner_type);
    ASSERT_EQ(menu_owner_type == Widget::InitParams::TYPE_WINDOW,
              menu_owner->CanActivate());
    ASSERT_EQ(owner(), menu_owner->GetPrimaryWindowWidget());
    FocusIfSharedRootWindow(owner());
    CreateMenu({.show = false});
    menu_controller()->Run(menu_owner.get(), nullptr, menu_item(), gfx::Rect(),
                           MenuAnchorPosition::kTopLeft);
    ASSERT_TRUE(showing());

    EXPECT_EQ(0, PressKeyO(GetRootWindow(owner())));
    ExpectFirstItemActivated();
  }

  // For a menu owned by a widget whose primary window is the (activatable)
  // owner(), a key event targeting a top-level window that is neither the
  // menu's owner nor its primary window closes the menu, and reaches the window
  // it targets. `menu_owner_type` determines whether the menu's owner can be
  // activated itself.
  void TestKeyEventForOtherWindowWithSecondaryOwner(
      Widget::InitParams::Type menu_owner_type) {
    std::unique_ptr<Widget> menu_owner = CreateSecondaryWidget(menu_owner_type);
    ASSERT_EQ(menu_owner_type == Widget::InitParams::TYPE_WINDOW,
              menu_owner->CanActivate());
    std::unique_ptr<Widget> other_widget = CreateOtherWidget();
    CreateMenu({.show = false});
    menu_controller()->Run(menu_owner.get(), nullptr, menu_item(), gfx::Rect(),
                           MenuAnchorPosition::kTopLeft);
    ASSERT_TRUE(showing());
    ASSERT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

    EXPECT_EQ(1, PressKeyO(GetRootWindow(other_widget.get())));
    ExpectCanceledWithoutActivation();
  }

  // A menu without an owner (e.g. the ChromeOS clipboard history menu) handles
  // key events targeting the window that has keyboard focus.
  void TestKeyEventWithParentlessMenu() {
    std::unique_ptr<Widget> other_widget = CreateOtherWidget();
    CreateMenu({.show = false});
    menu_controller()->Run(nullptr, nullptr, menu_item(), gfx::Rect(),
                           MenuAnchorPosition::kTopLeft);
    ASSERT_TRUE(showing());

    EXPECT_EQ(0, PressKeyO(GetRootWindow(other_widget.get())));
    ExpectFirstItemActivated();
  }

 private:
  // A widget whose primary window is another widget, like a bubble anchored to
  // a browser window.
  class SecondaryWidget : public Widget {
   public:
    explicit SecondaryWidget(Widget* primary_window)
        : primary_window_(primary_window) {}

    // Widget:
    Widget* GetPrimaryWindowWidget() override { return primary_window_; }

   private:
    const raw_ptr<Widget> primary_window_;
  };

  // Creates and shows a widget of `type` whose primary window is the owner,
  // without activating it.
  std::unique_ptr<Widget> CreateSecondaryWidget(Widget::InitParams::Type type) {
    auto widget = std::make_unique<SecondaryWidget>(owner());
    widget->Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET, type));
    widget->ShowInactive();
    return widget;
  }
  // Treats the children of the root window as top-level windows.
  class TestFocusRules : public wm::BaseFocusRules {
   public:
    bool SupportsChildActivation(const aura::Window* window) const override {
      return window->IsRootWindow();
    }
  };

  raw_ptr<aura::Window> root_window_ = nullptr;
  raw_ptr<wm::ActivationClient> previous_activation_client_ = nullptr;
  std::unique_ptr<wm::FocusController> focus_controller_;
};

TEST_F(MenuControllerKeyEventTargetTest, KeyEventForOwner) {
  TestKeyEventForOwner();
}

TEST_F(MenuControllerKeyEventTargetTest, KeyEventForOtherWindow) {
  TestKeyEventForOtherWindow();
}

TEST_F(MenuControllerKeyEventTargetTest, KeyEventWithNonActivatableOwner) {
  TestKeyEventWithNonActivatableOwner();
}

TEST_F(MenuControllerKeyEventTargetTest, KeyEventForPrimaryWindowOfOwner) {
  TestKeyEventForPrimaryWindowOfOwner(Widget::InitParams::TYPE_WINDOW);
}

TEST_F(MenuControllerKeyEventTargetTest,
       KeyEventForOtherWindowWithSecondaryOwner) {
  TestKeyEventForOtherWindowWithSecondaryOwner(Widget::InitParams::TYPE_WINDOW);
}

TEST_F(MenuControllerKeyEventTargetTest,
       KeyEventForPrimaryWindowOfNonActivatableOwner) {
  TestKeyEventForPrimaryWindowOfOwner(Widget::InitParams::TYPE_POPUP);
}

TEST_F(MenuControllerKeyEventTargetTest,
       KeyEventForOtherWindowWithNonActivatableSecondaryOwner) {
  TestKeyEventForOtherWindowWithSecondaryOwner(Widget::InitParams::TYPE_POPUP);
}

#if BUILDFLAG(IS_CHROMEOS)
// Parentless menus need a default context when windows share a root window,
// which tests can only provide on ChromeOS.
TEST_F(MenuControllerKeyEventTargetTest, KeyEventWithParentlessMenu) {
  TestKeyEventWithParentlessMenu();
}
#endif

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
// Like MenuControllerKeyEventTargetTest, but every top-level window has its own
// root window.
class DesktopMenuControllerKeyEventTargetTest
    : public MenuControllerKeyEventTargetTest {
 protected:
  bool UseDesktopWidgets() const override { return true; }
};

TEST_F(DesktopMenuControllerKeyEventTargetTest, KeyEventForOwner) {
  TestKeyEventForOwner();
}

TEST_F(DesktopMenuControllerKeyEventTargetTest, KeyEventForOtherWindow) {
  TestKeyEventForOtherWindow();
}

TEST_F(DesktopMenuControllerKeyEventTargetTest,
       KeyEventWithNonActivatableOwner) {
  TestKeyEventWithNonActivatableOwner();
}

TEST_F(DesktopMenuControllerKeyEventTargetTest,
       KeyEventForPrimaryWindowOfOwner) {
  TestKeyEventForPrimaryWindowOfOwner(Widget::InitParams::TYPE_WINDOW);
}

TEST_F(DesktopMenuControllerKeyEventTargetTest,
       KeyEventForOtherWindowWithSecondaryOwner) {
  TestKeyEventForOtherWindowWithSecondaryOwner(Widget::InitParams::TYPE_WINDOW);
}

TEST_F(DesktopMenuControllerKeyEventTargetTest,
       KeyEventForPrimaryWindowOfNonActivatableOwner) {
  TestKeyEventForPrimaryWindowOfOwner(Widget::InitParams::TYPE_POPUP);
}

TEST_F(DesktopMenuControllerKeyEventTargetTest,
       KeyEventForOtherWindowWithNonActivatableSecondaryOwner) {
  TestKeyEventForOtherWindowWithSecondaryOwner(Widget::InitParams::TYPE_POPUP);
}

// Key events targeting a menu's own window are handled by the menu.
TEST_F(DesktopMenuControllerKeyEventTargetTest, KeyEventForMenuWindow) {
  CreateMenu();
  Widget* const menu_widget = menu_item()->GetSubmenu()->GetWidget();
  ASSERT_TRUE(menu_widget);
  aura::Window* const menu_root = GetRootWindow(menu_widget);
  ASSERT_NE(GetRootWindow(owner()), menu_root);

  EXPECT_EQ(0, PressKeyO(menu_root));
  ExpectFirstItemActivated();
}

TEST_F(DesktopMenuControllerKeyEventTargetTest, KeyEventWithParentlessMenu) {
#if BUILDFLAG(IS_OZONE)
  // Parentless popup menus are not supported on Wayland because xdg_popup
  // requires a parent window. See crbug.com/529612149.
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Parentless menus are not supported on Wayland "
                    "(crbug.com/529612149)";
  }
#endif
  TestKeyEventWithParentlessMenu();
}
#endif  // BUILDFLAG(ENABLE_DESKTOP_AURA)

// Tests that if a MenuController is destroying during drag/drop, and another
// MenuController becomes active, that the exiting of drag does not cause a
// crash.
TEST_F(MenuControllerTest, MenuControllerReplacedDuringDrag) {
  CreateMenu();
  // Build the menu so that the appropriate root window is available to set
  // the drag drop client on.
  AddButtonMenuItems(/*single_child=*/false);
  TestDragDropClient drag_drop_client(base::BindRepeating(
      &MenuControllerTest::TestMenuControllerReplacementDuringDrag,
      base::Unretained(this)));
  aura::client::SetDragDropClient(
      GetRootWindow(menu_item()->GetSubmenu()->GetWidget()), &drag_drop_client);
  StartDrag();
}

// Tests that if a CancelAll is called during drag-and-drop that it does not
// destroy the MenuController. On Windows and Linux this destruction also
// destroys the Widget used for drag-and-drop, thereby ending the drag.
TEST_F(MenuControllerTest, CancelAllDuringDrag) {
  CreateMenu();
  // Build the menu so that the appropriate root window is available to set
  // the drag drop client on.
  AddButtonMenuItems(/*single_child=*/false);
  TestDragDropClient drag_drop_client(base::BindRepeating(
      &MenuControllerTest::TestCancelAllDuringDrag, base::Unretained(this)));
  aura::client::SetDragDropClient(
      GetRootWindow(menu_item()->GetSubmenu()->GetWidget()), &drag_drop_client);
  StartDrag();
}

// Tests that capture is restored to the submenu after a drag and drop.
TEST_F(MenuControllerTest, RestoreCaptureAfterDrag) {
  CreateMenu();
  // Build the menu so that the appropriate root window is available to set
  // the drag drop client on.
  AddButtonMenuItems(/*single_child=*/false);
  menu_delegate()->set_should_close_on_drag_complete(false);
  SubmenuView* const base_submenu = menu_item()->GetSubmenu();
  MenuHost* const base_host = menu_host_for_submenu(base_submenu);
  base_host->SetCapture(base_submenu);
  TestDragDropClient drag_drop_client(base::DoNothing());
  aura::client::SetDragDropClient(
      GetRootWindow(menu_item()->GetSubmenu()->GetWidget()), &drag_drop_client);
  EXPECT_TRUE(base_host->HasCapture());
  StartDrag();

  // TODO(crbug.com/375959961): For X11, the menu is closed on drag completion
  // because the native widget's state is not properly updated.
  bool expected_capture = true;
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnX11ForTest()) {
    expected_capture = false;
  }
#endif
  EXPECT_EQ(base_host->HasCapture(), expected_capture);
}

// Tests that capture is not restored to the submenu after a drag and drop where
// the submenu is no longer showing.
TEST_F(MenuControllerTest, DontRestoreCaptureOnHiddenHostAfterDrag) {
  CreateMenu();
  // Build the menu so that the appropriate root window is available to set
  // the drag drop client on.
  AddButtonMenuItems(/*single_child=*/false);
  menu_delegate()->set_should_close_on_drag_complete(true);
  SubmenuView* const base_submenu = menu_item()->GetSubmenu();
  MenuHost* const base_host = menu_host_for_submenu(base_submenu);
  base_host->SetCapture(base_submenu);
  TestDragDropClient drag_drop_client(base::DoNothing());
  aura::client::SetDragDropClient(
      GetRootWindow(menu_item()->GetSubmenu()->GetWidget()), &drag_drop_client);
  EXPECT_TRUE(base_host->HasCapture());
  StartDrag();
  EXPECT_FALSE(base_host->HasCapture());
}

// Tests that capture is not given to the submenu after drag and drop if the
// submenu didn't have capture before.
TEST_F(MenuControllerTest, HostWithoutCaptureAfterDrag) {
  CreateMenu();
  // Build the menu so that the appropriate root window is available to set
  // the drag drop client on.
  AddButtonMenuItems(/*single_child=*/false);
  menu_delegate()->set_should_close_on_drag_complete(false);
  SubmenuView* const base_submenu = menu_item()->GetSubmenu();
  MenuHost* const base_host = menu_host_for_submenu(base_submenu);
  base_host->ReleaseCapture();
  TestDragDropClient drag_drop_client(base::DoNothing());
  aura::client::SetDragDropClient(
      GetRootWindow(menu_item()->GetSubmenu()->GetWidget()), &drag_drop_client);
  EXPECT_FALSE(base_host->HasCapture());
  StartDrag();
  EXPECT_FALSE(base_host->HasCapture());
}

// Tests that when releasing the ref on ViewsDelegate and MenuController is
// deleted, that shutdown occurs without crashing.
TEST_F(MenuControllerTest, DestroyedDuringViewsRelease) {
  CreateMenu();
  TestDestroyedDuringViewsRelease();
}

// Tests that when a context menu is opened above an empty menu item, and a
// right-click occurs over the empty item, that the bottom menu is not hidden,
// that a request to relaunch the context menu is received, and that
// subsequently pressing ESC does not crash the browser.
TEST_F(MenuControllerTest, RepostEventToEmptyMenuItem) {
  CreateMenu();
  // Setup a submenu. Additionally hook up appropriate Widget and View
  // containers, with bounds, so that hit testing works.
  ShowSubmenu();
  SubmenuView* const base_submenu = menu_item()->GetSubmenu();
  menu_host_for_submenu(base_submenu)
      ->SetContentsView(base_submenu->GetScrollViewContainer());

  // Build the submenu to have an empty menu item. Additionally hook up
  // appropriate Widget and View containers with bounds, so that hit testing
  // works.
  MenuItemView* submenu_item = menu_item()->AppendSubMenu(0, std::u16string());
  submenu_item->UpdateEmptyMenusAndMetrics();
  SubmenuView* const submenu_view = submenu_item->GetSubmenu();
  const auto insets = submenu_view->GetScrollViewContainer()->GetInsets();
  const gfx::Rect bounds(0, 50, 50 + insets.width(), 50 + insets.height());
  // TODO(pkasting): The bounds manipulation in this whole test is suspicious;
  // understand it more deeply, see why the lambda here is needed and if it
  // can be removed or any of this test simplified/clarified.
  ShowSubmenu(submenu_view, [&](auto& params) { params.bounds = bounds; });
  menu_host_for_submenu(submenu_view)
      ->SetContentsView(submenu_view->GetScrollViewContainer());

  // Set that the last selection target was the item which launches the
  // submenu, as the empty item can never become a target.
  SetPendingStateItem(submenu_item);

  // Nest a context menu.
  auto nested_menu_delegate_1 = std::make_unique<test::TestMenuDelegate>();
  auto nested_menu_item_1 =
      std::make_unique<MenuItemView>(nested_menu_delegate_1.get());
  nested_menu_item_1->SetController(menu_controller());
  SubmenuView* const nested_menu_submenu = nested_menu_item_1->CreateSubmenu();
  ShowSubmenu(nested_menu_submenu);
  menu_host_for_submenu(nested_menu_submenu)
      ->SetContentsView(nested_menu_submenu->GetScrollViewContainer());
  auto nested_controller_delegate_1 =
      std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(nested_controller_delegate_1.get());
  menu_controller()->Run(
      owner(), nullptr, nested_menu_item_1.get(), gfx::Rect(150, 50, 100, 100),
      MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone,
      MenuController::MenuType::kContextMenu);

  // Press down outside of the context menu, and within the empty menu item.
  // This should close the first context menu.
  gfx::Point press_location = submenu_view->GetLocalBounds().CenterPoint();
  const gfx::Point press_location_for_nested_menu =
      View::ConvertPointFromScreen(
          nested_menu_submenu,
          View::ConvertPointToScreen(submenu_view, press_location));
  ProcessMousePressed(
      nested_menu_submenu,
      ui::MouseEvent(ui::EventType::kMousePressed,
                     press_location_for_nested_menu,
                     press_location_for_nested_menu, ui::EventTimeForNow(),
                     ui::EF_RIGHT_MOUSE_BUTTON, 0));
  EXPECT_EQ(nested_controller_delegate_1->on_menu_closed_called(), 1);
  EXPECT_EQ(menu_controller_delegate(), current_controller_delegate());

  // While the current state is the menu item which launched the sub menu,
  // cause a drag in the empty menu item. This should not hide the menu.
  SetState(submenu_item);
  press_location.Offset(-5, 0);
  ProcessMouseDragged(
      submenu_view, ui::MouseEvent(ui::EventType::kMouseDragged, press_location,
                                   press_location, ui::EventTimeForNow(),
                                   ui::EF_RIGHT_MOUSE_BUTTON, 0));
  ASSERT_EQ(menu_delegate()->will_hide_menu_count(), 0);

  // Release the mouse in the empty menu item, triggering a context menu
  // request.
  ProcessMouseReleased(
      submenu_view,
      ui::MouseEvent(ui::EventType::kMouseReleased, press_location,
                     press_location, ui::EventTimeForNow(),
                     ui::EF_RIGHT_MOUSE_BUTTON, 0));
  EXPECT_EQ(menu_delegate()->show_context_menu_count(), 1);
  EXPECT_EQ(menu_delegate()->show_context_menu_source(), submenu_item);

  // Nest a context menu.
  auto nested_menu_delegate_2 = std::make_unique<test::TestMenuDelegate>();
  auto nested_menu_item_2 =
      std::make_unique<MenuItemView>(nested_menu_delegate_2.get());
  nested_menu_item_2->SetController(menu_controller());
  auto nested_controller_delegate_2 =
      std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(nested_controller_delegate_2.get());
  menu_controller()->Run(
      owner(), nullptr, nested_menu_item_2.get(), gfx::Rect(150, 50, 100, 100),
      MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone,
      MenuController::MenuType::kContextMenu);

  // The escape key should only close the nested menu. SelectByChar should not
  // crash.
  TestAsyncEscapeKey();
  EXPECT_EQ(nested_controller_delegate_2->on_menu_closed_called(), 1);
  EXPECT_EQ(menu_controller_delegate(), current_controller_delegate());
}

// Tests that if a context menu is opened above a submenu from a top level
// bookmark folder with no parent, and a right-click occurs over the submenu,
// the folder does not get dismissed. This is a regression test for
// https://crbug.com/446633193 and https://crbug.com/446647004 where a top level
// empty folder causes issues.
TEST_F(MenuControllerTest,
       TopLevelBookmarkFolderContextMenuShouldNotDismissFolder) {
  CreateMenu();

  MenuItemView* root_item = menu_item();
  ASSERT_EQ(nullptr, root_item->GetParentMenuItem());

  // Setup a submenu. Additionally hook up appropriate Widget and View
  // containers, with bounds, so that hit testing works.
  SubmenuView* const root_submenu = root_item->GetSubmenu();
  const auto insets = root_submenu->GetScrollViewContainer()->GetInsets();
  const gfx::Rect bounds(0, 50, 80 + insets.width(), 40 + insets.height());
  ShowSubmenu(root_submenu, [&](auto& params) { params.bounds = bounds; });
  menu_host_for_submenu(root_submenu)
      ->SetContentsView(root_submenu->GetScrollViewContainer());

  // Create context menu
  auto context_menu = std::make_unique<MenuItemView>(menu_delegate());
  context_menu->AppendMenuItem(1, u"Action");
  context_menu->SetController(menu_controller());

  auto context_delegate = std::make_unique<TestMenuControllerDelegate>();
  menu_controller()->AddNestedDelegate(context_delegate.get());

  SetState(root_item);

  menu_controller()->Run(
      owner(), nullptr, context_menu.get(), gfx::Rect(100, 100, 80, 60),
      MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse,
      MenuController::MenuType::kMenuItemContextMenu);

  EXPECT_TRUE(menu_controller()->IsContextMenu());
  EXPECT_TRUE(root_item->SubmenuIsShowing());
  EXPECT_TRUE(context_menu->SubmenuIsShowing());

  gfx::Rect submenu_bounds = context_menu->GetSubmenu()->GetBoundsInScreen();
  gfx::Point outside_point =
      submenu_bounds.bottom_right() + gfx::Vector2d(60, 60);
  ProcessMousePressed(
      context_menu->GetSubmenu(),
      ui::MouseEvent(ui::EventType::kMousePressed, outside_point, outside_point,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_FALSE(context_menu->SubmenuIsShowing());
  EXPECT_FALSE(root_item->SubmenuIsShowing());
}

// Drag the mouse from an external view into a menu
// When the mouse leaves the menu while still in the process of dragging
// the menu item view highlight should turn off
TEST_F(MenuControllerTest, DragFromViewIntoMenuAndExit) {
  CreateMenu();
  auto drag_view = std::make_unique<View>();
  drag_view->SetBounds(0, 500, 100, 100);
  const gfx::Point press_location = drag_view->GetLocalBounds().CenterPoint();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const first_item = submenu->GetMenuItemAt(0);
  const gfx::Point drag_location = first_item->bounds().CenterPoint();

  // Begin drag on an external view
  drag_view->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMousePressed, press_location, press_location,
      ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));

  // Drag into a menu item
  ProcessMouseDragged(
      submenu,
      ui::MouseEvent(ui::EventType::kMouseDragged, drag_location, drag_location,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  EXPECT_TRUE(first_item->IsSelected());

  // Drag out of the menu item
  constexpr gfx::Point kReleaseLocation(200, 50);
  ProcessMouseDragged(
      submenu, ui::MouseEvent(ui::EventType::kMouseDragged, kReleaseLocation,
                              kReleaseLocation, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));
  EXPECT_FALSE(first_item->IsSelected());

  // Complete drag with release
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, kReleaseLocation,
                              kReleaseLocation, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));
}

// Tests that |MenuHost::InitParams| are correctly forwarded to the created
// |aura::Window|.
TEST_F(MenuControllerTest, AuraWindowIsInitializedWithMenuHostInitParams) {
  // Don't show menu yet; test manually invokes ShowSubmenu with custom
  // InitParams.
  CreateMenu({.show = false});
  constexpr gfx::Rect kAnchorRect(1, 5, 2, 5);
  ShowSubmenu(nullptr, [anchor_rect = kAnchorRect](auto& params) {
    params.owned_window_anchor.anchor_rect = anchor_rect;
  });
  auto* property =
      menu_item()->GetSubmenu()->GetWidget()->GetNativeWindow()->GetProperty(
          aura::client::kOwnedWindowAnchor);
  ASSERT_TRUE(property);
  EXPECT_EQ(kAnchorRect, property->anchor_rect);
}

// Tests that |aura::Window| has the correct properties when a context menu is
// shown.
TEST_F(MenuControllerTest, ContextMenuInitializesAuraWindowWhenShown) {
  // Don't show menu yet; test runs a context menu with custom anchor bounds.
  CreateMenu({.show = false});
  // Checking that context menu properties are calculated correctly.
  MenuBoundsOptions options;
  options.menu_anchor = MenuAnchorPosition::kTopLeft;
  SetUpMenuControllerForCalculateBounds(options, menu_item());
  menu_controller()->Run(owner(), nullptr, menu_item(), options.anchor_bounds,
                         options.menu_anchor, ui::mojom::MenuSourceType::kNone,
                         MenuController::MenuType::kContextMenu);

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const aura::Window* window = submenu->GetWidget()->GetNativeWindow();
  const ui::OwnedWindowAnchor* anchor =
      window->GetProperty(aura::client::kOwnedWindowAnchor);
  EXPECT_TRUE(anchor);
  EXPECT_EQ(ui::OwnedWindowAnchorPosition::kBottomLeft,
            anchor->anchor_position);
  EXPECT_EQ(ui::OwnedWindowAnchorGravity::kBottomRight, anchor->anchor_gravity);
  EXPECT_EQ((ui::OwnedWindowConstraintAdjustment::kAdjustmentSlideX |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentFlipY |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentRezizeY),
            anchor->constraint_adjustment);
  EXPECT_EQ(CalculateExpectedMenuAnchorRect(menu_item()), anchor->anchor_rect);

  // Checking that child menu properties are calculated correctly.
  MenuItemView* const child_menu = submenu->GetMenuItemAt(0);
  child_menu->CreateSubmenu();
  ASSERT_NE(nullptr, child_menu->GetParentMenuItem());
  options.menu_anchor = MenuAnchorPosition::kTopRight;
  SetUpMenuControllerForCalculateBounds(options, child_menu);
  menu_controller()->Run(owner(), nullptr, child_menu,
                         child_menu->GetBoundsInScreen(), options.menu_anchor);

  ASSERT_NE(nullptr, child_menu->GetWidget());
  window = child_menu->GetSubmenu()->GetWidget()->GetNativeWindow();

  anchor = window->GetProperty(aura::client::kOwnedWindowAnchor);
  EXPECT_TRUE(anchor);
  EXPECT_EQ(ui::OwnedWindowAnchorPosition::kTopRight, anchor->anchor_position);
  EXPECT_EQ(ui::OwnedWindowAnchorGravity::kBottomRight, anchor->anchor_gravity);
  EXPECT_EQ((ui::OwnedWindowConstraintAdjustment::kAdjustmentSlideY |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentFlipX |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentResizeX |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentRezizeY),
            anchor->constraint_adjustment);
  EXPECT_EQ(CalculateExpectedMenuAnchorRect(child_menu), anchor->anchor_rect);
}

// Tests that |aura::Window| has the correct properties when a root or a child
// menu is shown.
TEST_F(MenuControllerTest, RootAndChildMenusInitializeAuraWindowWhenShown) {
  // Don't show menu yet; test configures custom anchor bounds before running.
  CreateMenu({.show = false});
  // Checking that root menu properties are calculated correctly.
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuBoundsOptions options;
  options.menu_size = GetPreferredSizeForSubmenu(*submenu);
  options.menu_anchor = MenuAnchorPosition::kTopLeft;
  SetUpMenuControllerForCalculateBounds(options, menu_item());
  menu_controller()->Run(owner(), nullptr, menu_item(), options.anchor_bounds,
                         options.menu_anchor);

  const aura::Window* window = submenu->GetWidget()->GetNativeWindow();
  const ui::OwnedWindowAnchor* anchor =
      window->GetProperty(aura::client::kOwnedWindowAnchor);
  EXPECT_TRUE(anchor);
  EXPECT_EQ(ui::OwnedWindowAnchorPosition::kBottomLeft,
            anchor->anchor_position);
  EXPECT_EQ(ui::OwnedWindowAnchorGravity::kBottomRight, anchor->anchor_gravity);
  EXPECT_EQ((ui::OwnedWindowConstraintAdjustment::kAdjustmentSlideX |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentFlipY |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentRezizeY),
            anchor->constraint_adjustment);
  EXPECT_EQ(CalculateExpectedMenuAnchorRect(menu_item()), anchor->anchor_rect);

  // Checking that child menu properties are calculated correctly.
  MenuItemView* const child_item = submenu->GetMenuItemAt(0);
  child_item->AppendMenuItem(1, u"Child one");
  SubmenuView* const child_submenu = child_item->GetSubmenu();
  ASSERT_NE(nullptr, child_item->GetParentMenuItem());
  options.menu_size = GetPreferredSizeForSubmenu(*child_submenu);
  options.menu_anchor = MenuAnchorPosition::kTopRight;
  SetUpMenuControllerForCalculateBounds(options, child_item);
  menu_controller()->Run(owner(), nullptr, child_item,
                         child_item->GetBoundsInScreen(), options.menu_anchor);

  ASSERT_NE(nullptr, child_item->GetWidget());
  window = child_submenu->GetWidget()->GetNativeWindow();

  anchor = window->GetProperty(aura::client::kOwnedWindowAnchor);
  EXPECT_TRUE(anchor);
  EXPECT_EQ(ui::OwnedWindowAnchorPosition::kTopRight, anchor->anchor_position);
  EXPECT_EQ(ui::OwnedWindowAnchorGravity::kBottomRight, anchor->anchor_gravity);
  EXPECT_EQ((ui::OwnedWindowConstraintAdjustment::kAdjustmentSlideY |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentFlipX |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentResizeX |
             ui::OwnedWindowConstraintAdjustment::kAdjustmentRezizeY),
            anchor->constraint_adjustment);
  const auto anchor_rect = anchor->anchor_rect;
  EXPECT_EQ(CalculateExpectedMenuAnchorRect(child_item), anchor->anchor_rect);

  // Try to reposition the existing menu. Its anchor must change.
  child_item->SetY(child_item->y() + 2);
  menu_controller()->Run(owner(), nullptr, child_item,
                         child_item->GetBoundsInScreen(),
                         MenuAnchorPosition::kTopLeft);
  MenuChildrenChanged(child_item);

  EXPECT_EQ(CalculateExpectedMenuAnchorRect(child_item), anchor->anchor_rect);
  // New anchor mustn't be the same as the old one.
  EXPECT_NE(anchor->anchor_rect, anchor_rect);
}

// Test that if `SetTriggerActionWithNonIconChildViews` true that even with
// child views the click will be registered. Detect that the click was
// registered by checking if the TestMenuControllerDelegate received the signal
// that the menu should be closed.
TEST_F(MenuControllerTest, RegisterClickWithChildViews) {
  CreateMenu();
  DestroyMenuControllerOnMenuClosed(menu_controller_delegate());
  ShowSubmenu();
  SubmenuView* submenu = menu_item()->GetSubmenu();
  MenuItemView* first_menu_item = submenu->GetMenuItemAt(0);
  first_menu_item->AddChildView(std::make_unique<View>());
  const gfx::Point press_location = first_menu_item->bounds().CenterPoint();
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, press_location,
                              press_location, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, press_location,
                              press_location, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));
  // No signal when there's a child view and
  // SetTriggerActionWithNonIconChildViews is false.
  EXPECT_EQ(menu_controller_delegate()->on_menu_closed_called(), 0);
  first_menu_item->SetTriggerActionWithNonIconChildViews(true);
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, press_location,
                              press_location, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, press_location,
                              press_location, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));
  // We should receive a signal to close the menu when
  // SetTriggerActionWithNonIconChildViews is true.
  EXPECT_EQ(menu_controller_delegate()->on_menu_closed_called(), 1);
  // Because the menu has been closed, destroy the menu controller delegate as
  // well to avoid dangling pointers to the menu.
  DestroyMenuControllerDelegate();
}

// Gesture twin of RegisterClickWithChildViews: a tap on an item with child
// views activates it only when the item opts in, exactly like a click.
TEST_F(MenuControllerTest, RegisterGestureTapWithChildViews) {
  CreateMenu();
  DestroyMenuControllerOnMenuClosed(menu_controller_delegate());
  ShowSubmenu();
  SubmenuView* submenu = menu_item()->GetSubmenu();
  MenuItemView* first_menu_item = submenu->GetMenuItemAt(0);
  first_menu_item->AddChildView(std::make_unique<View>());
  const gfx::Point location = first_menu_item->bounds().CenterPoint();

  ProcessGestureEvent(
      submenu,
      ui::GestureEvent(location.x(), location.y(), 0, ui::EventTimeForNow(),
                       ui::GestureEventDetails(ui::EventType::kGestureTap)));
  EXPECT_EQ(menu_controller_delegate()->on_menu_closed_called(), 0);

  first_menu_item->SetTriggerActionWithNonIconChildViews(true);
  ProcessGestureEvent(
      submenu,
      ui::GestureEvent(location.x(), location.y(), 0, ui::EventTimeForNow(),
                       ui::GestureEventDetails(ui::EventType::kGestureTap)));
  EXPECT_EQ(menu_controller_delegate()->on_menu_closed_called(), 1);
  DestroyMenuControllerDelegate();
}

namespace {

// A small row decoration, such as an icon: targetable, but ignores gestures.
class GestureCountingView : public View {
  METADATA_HEADER(GestureCountingView, View)

 public:
  int gesture_count() const { return gesture_count_; }

  // View:
  void OnGestureEvent(ui::GestureEvent* event) override { ++gesture_count_; }

 private:
  int gesture_count_ = 0;
};

BEGIN_METADATA(GestureCountingView)
END_METADATA

struct DecorationAboveButton {
  raw_ptr<GestureCountingView> decoration;
  raw_ptr<LabelButton> button;
};

// Puts a 16x16 decoration at the bottom edge of `upper` and a button that fills
// `lower`, the item right below it. Each press of the button increments
// `clicks`.
DecorationAboveButton AddDecorationAboveButton(MenuItemView* upper,
                                               MenuItemView* lower,
                                               int* clicks) {
  upper->SetTitle(std::u16string());
  View* upper_row = upper->AddChildView(std::make_unique<View>());
  upper_row->SetPreferredSize(gfx::Size(200, 30));
  auto* decoration =
      upper_row->AddChildView(std::make_unique<GestureCountingView>());
  decoration->SetBounds(10, 14, 16, 16);

  lower->SetTitle(std::u16string());
  View* lower_row = lower->AddChildView(std::make_unique<View>());
  lower_row->SetPreferredSize(gfx::Size(200, 30));
  auto* button = lower_row->AddChildView(std::make_unique<LabelButton>(
      base::BindRepeating([](int* clicks) { ++*clicks; }, clicks), u"Button"));
  button->SetBounds(0, 0, 200, 30);
  return {decoration, button};
}

// A point inside `button`, just below its top edge, under `decoration`'s
// column.
gfx::Point PointNearTopOfButton(const DecorationAboveButton& views) {
  return gfx::Point(views.decoration->bounds().CenterPoint().x(), 2);
}

// A 50x50 finger box centered on `point` in root view coordinates, the size
// Aura gives a touch without a radius.
gfx::Rect FingerBoxAt(const gfx::Point& point) {
  gfx::Rect box(point, gfx::Size());
  box.Outset(25);
  return box;
}

}  // namespace

// A finger tap goes to the view under the tap point, like a mouse click, even
// when the finger box covers a small view in the row above. Otherwise that
// view, which ignores the tap, steals it, and the controller only sees the
// container row of the button.
TEST_F(MenuControllerTest, GestureTapWithFingerBoxTargetsViewUnderPoint) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  int clicks = 0;
  const DecorationAboveButton views = AddDecorationAboveButton(
      submenu->GetMenuItemAt(0), submenu->GetMenuItemAt(1), &clicks);
  ShowSubmenu();
  Widget* const widget = submenu->GetWidget();
  widget->LayoutRootViewIfNecessary();

  const gfx::Point point = View::ConvertPointToTarget(
      views.button, widget->GetRootView(), PointNearTopOfButton(views));
  const gfx::Rect finger_box = FingerBoxAt(point);
  // The decoration is mostly inside the finger box, which makes it a
  // candidate for rect-based targeting.
  ASSERT_GE(PercentCoveredBy(views.decoration->ConvertRectToWidget(
                                 views.decoration->GetLocalBounds()),
                             finger_box),
            0.6f);

  for (const ui::EventType type :
       {ui::EventType::kGestureTapDown, ui::EventType::kGestureTap}) {
    ui::GestureEventDetails details(type);
    details.set_bounding_box(gfx::RectF(finger_box));
    ui::GestureEvent event(point.x(), point.y(), ui::EF_NONE,
                           ui::EventTimeForNow(), details);
    widget->OnGestureEvent(&event);
  }

  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(views.decoration->gesture_count(), 0);
}

// Same as GestureTapWithFingerBoxTargetsViewUnderPoint, but with real touch
// events and a touch radius, through the gesture recognizer.
TEST_F(MenuControllerTest, TouchTapWithRadiusTargetsViewUnderPoint) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  int clicks = 0;
  const DecorationAboveButton views = AddDecorationAboveButton(
      submenu->GetMenuItemAt(0), submenu->GetMenuItemAt(1), &clicks);
  ShowSubmenu();
  submenu->GetWidget()->LayoutRootViewIfNecessary();
  ui::GestureConfiguration* const gesture_config =
      ui::GestureConfiguration::GetInstance();
  const float old_default_radius = gesture_config->default_radius();
  gesture_config->set_default_radius(25);

  gfx::Point point = PointNearTopOfButton(views);
  View::ConvertPointToScreen(views.button, &point);
  event_generator()->SetTouchRadius(25, 25);
  event_generator()->PressTouch(point);
  event_generator()->ReleaseTouch();
  gesture_config->set_default_radius(old_default_radius);

  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(views.decoration->gesture_count(), 0);
}

// Mouse twin of the tests above. Mouse targeting is point-based, so this
// passes with or without rect-based gesture targeting.
TEST_F(MenuControllerTest, ClickNearTopOfButtonUnderDecorationPressesButton) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  int clicks = 0;
  const DecorationAboveButton views = AddDecorationAboveButton(
      submenu->GetMenuItemAt(0), submenu->GetMenuItemAt(1), &clicks);
  ShowSubmenu();
  submenu->GetWidget()->LayoutRootViewIfNecessary();

  gfx::Point point = PointNearTopOfButton(views);
  View::ConvertPointToScreen(views.button, &point);
  event_generator()->MoveMouseTo(point);
  event_generator()->ClickLeftButton();

  EXPECT_EQ(clicks, 1);
}

#endif  // defined(USE_AURA)

// Tests that having the MenuController deleted during OnMousePressed does not
// cause a crash. ASAN bots should not detect use-after-free in
// MenuController.
TEST_F(MenuControllerTest, NoUseAfterFreeWhenMenuCanceledOnMousePress) {
  // Don't show menu yet; test configures nested submenu before running.
  CreateMenu({.show = false});
  DestroyMenuControllerOnMenuClosed(menu_controller_delegate());

  // Creating own MenuItem for a minimal test environment.
  auto item = std::make_unique<MenuItemView>(menu_delegate());
  item->SetController(menu_controller());
  item->SetBounds(0, 0, 50, 50);

  SubmenuView* const submenu = item->CreateSubmenu();
  auto* const canceling_view =
      submenu->AddChildView(std::make_unique<CancelMenuOnMousePressView>(
          menu_controller()->AsWeakPtr()));
  canceling_view->SetBoundsRect(item->GetLocalBounds());

  menu_controller()->Run(owner(), nullptr, item.get(), item->bounds(),
                         MenuAnchorPosition::kTopLeft);
  ShowSubmenu(submenu);

  // Simulate a mouse press in the middle of the |closing_widget|.
  const gfx::Point location = canceling_view->bounds().CenterPoint();
  EXPECT_TRUE(ProcessMousePressed(
      submenu,
      ui::MouseEvent(ui::EventType::kMousePressed, location, location,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0)));

  // Close to remove observers before test TearDown.
  submenu->Close();
}

// Tests that having the MenuController deleted from an accessibility observer
// while handling a mouse move does not cause a crash. ASAN bots should not
// detect use-after-free in MenuController.
TEST_F(MenuControllerTest, MenuControllerDestroyedDuringMouseMove) {
  CreateMenu();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  SetPendingStateItem(submenu->GetMenuItemAt(0));

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this] { DestroyMenuController(); }));

  // Moving the mouse over a different item changes the selection, which fires
  // accessibility events. The observer above synchronously deletes the
  // controller while the move is being handled.
  const gfx::Point location = submenu->GetMenuItemAt(1)->bounds().CenterPoint();
  ProcessMouseMoved(
      submenu, ui::MouseEvent(ui::EventType::kMouseMoved, location, location,
                              ui::EventTimeForNow(), 0, 0));
  EXPECT_TRUE(observer.fired());
}

// Tests that OnDragUpdated handles the controller being synchronously
// destroyed by an accessibility observer reacting to the selection change.
// Should not crash in ASAN.
TEST_F(MenuControllerTest, DragUpdateWithControllerDeletedDuringSelection) {
  CreateMenu();
  MenuItemView* const item_with_buttons =
      AddButtonMenuItems(/*single_child=*/true);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  GET_CHILD_BUTTON(button, item_with_buttons, 0);

  // Select the item containing the button and make the button hot-tracked so
  // that the next selection change clears it and updates the submenu's active
  // descendant.
  SetPendingStateItem(item_with_buttons);
  SetHotTrackedButton(button);

  // Destroy the controller as a side effect of the active descendant changing
  // during the selection update.
  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  // Dispatch a drag update at a point outside any menu item so that
  // OnDragUpdated selects the root item, triggering the selection change.
  ui::OSExchangeData drop_data;
  const gfx::PointF location(-1, -1);
  const ui::DropTargetEvent target_event(drop_data, location, location,
                                         ui::DragDropTypes::DRAG_MOVE);
  menu_controller()->OnDragUpdated(submenu, target_event);

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

// Tests that SelectItemAndOpenSubmenu handles the controller being
// synchronously destroyed by an accessibility observer reacting to the
// selection change. Should not crash in ASAN.
TEST_F(MenuControllerTest,
       SelectItemAndOpenSubmenuWithControllerDeletedDuringSelection) {
  CreateMenu();
  MenuItemView* const item_with_buttons =
      AddButtonMenuItems(/*single_child=*/true);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  GET_CHILD_BUTTON(button, item_with_buttons, 0);

  // Select the item containing the button and make the button hot-tracked so
  // that the next selection change clears it and updates the submenu's active
  // descendant.
  SetPendingStateItem(item_with_buttons);
  SetHotTrackedButton(button);

  // Destroy the controller as a side effect of the active descendant changing
  // during the selection update.
  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  // Selecting a different (leaf) item clears the hot-tracked button, firing the
  // active descendant change that destroys the controller mid-selection.
  menu_controller()->SelectItemAndOpenSubmenu(submenu->GetMenuItemAt(0));

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

// Tests that MenuChildrenChanged handles the controller being synchronously
// destroyed by an accessibility observer reacting to the selection change.
// Should not crash in ASAN.
TEST_F(MenuControllerTest,
       MenuChildrenChangedWithControllerDeletedDuringSelection) {
  CreateMenu();
  MenuItemView* const item_with_buttons =
      AddButtonMenuItems(/*single_child=*/true);
  GET_CHILD_BUTTON(button, item_with_buttons, 0);

  SetPendingStateItem(item_with_buttons);
  SetHotTrackedButton(button);

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  // Reselecting the changed item (the root) clears the hot-tracked button and
  // fires the active descendant change that destroys the controller
  // mid-selection.
  MenuChildrenChanged(menu_item());

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

// Tests that SetInitialHotTrackedView (reached via keyboard navigation into an
// open submenu) handles the controller being synchronously destroyed by an
// accessibility observer reacting to the selection change. Should not crash in
// ASAN.
TEST_F(MenuControllerTest,
       SetInitialHotTrackedViewWithControllerDeletedDuringSelection) {
  CreateMenu();
  // Give the root a submenu item with a child so arrow navigation moves the
  // selection into the submenu via SetInitialHotTrackedView().
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  submenu_item->AppendMenuItem(11, u"Child");
  MenuItemView* const item_with_buttons =
      AddButtonMenuItems(/*single_child=*/true);
  GET_CHILD_BUTTON(button, item_with_buttons, 0);
  ShowSubmenu(submenu_item->GetSubmenu());

  // Select the submenu item (with its submenu open) and hot-track a sibling's
  // button so the next selection change clears it and fires the active
  // descendant change.
  SetPendingStateItem(submenu_item);
  SetHotTrackedButton(button);

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  // Arrow-down moves the selection into the open submenu, whose SetSelection()
  // clears the hot-tracked button and destroys the controller mid-selection.
  IncrementSelection();

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

// Tests that OpenSubmenuChangeSelectionIfCan (reached via the right-arrow key)
// handles the controller being synchronously destroyed by an accessibility
// observer reacting to the selection change. Should not crash in ASAN.
TEST_F(MenuControllerTest,
       OpenSubmenuChangeSelectionIfCanWithControllerDeletedDuringSelection) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  submenu_item->AppendMenuItem(11, u"Child");
  MenuItemView* const item_with_buttons =
      AddButtonMenuItems(/*single_child=*/true);
  GET_CHILD_BUTTON(button, item_with_buttons, 0);
  ShowSubmenu(submenu_item->GetSubmenu());

  // Select the submenu item without opening its submenu, and hot-track a
  // sibling's button so that opening the submenu clears it and fires the active
  // descendant change.
  SetPendingStateItem(submenu_item, /*submenu_open=*/false);
  SetHotTrackedButton(button);

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  // Right-arrow opens the submenu via OpenSubmenuChangeSelectionIfCan(), whose
  // first SetSelection() clears the hot-tracked button and destroys the
  // controller mid-selection.
  DispatchKey(ui::VKEY_RIGHT);

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

TEST_F(MenuControllerTest, IncrementSelectionUseAfterFreeViaActiveDescendant) {
  CreateMenu();
  MenuItemView* const item_with_buttons = AddButtonMenuItems(false);
  SetPendingStateItem(item_with_buttons);

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  IncrementSelection();

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

TEST_F(MenuControllerTest,
       SetHotTrackedButtonWithControllerDeletedDuringActiveDescendant) {
  CreateMenu();
  MenuItemView* const item_with_buttons = AddButtonMenuItems(true);
  GET_CHILD_BUTTON(button, item_with_buttons, 0);
  SetPendingStateItem(item_with_buttons);

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  SetHotTrackedButton(button);

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

TEST_F(MenuControllerTest, CloseSubmenuWithControllerDeletedDuringSelection) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  MenuItemView* const child_item = submenu_item->AppendMenuItem(11, u"Child");
  MenuItemView* const item_with_buttons = AddButtonMenuItems(true);
  GET_CHILD_BUTTON(button, item_with_buttons, 0);
  ShowSubmenu(submenu_item->GetSubmenu());

  SetState(submenu_item);
  SetPendingStateItem(child_item);
  SetHotTrackedButton(button);

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kCollapse;
  submenu_item->HandleAccessibleAction(action_data);

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

TEST_F(MenuControllerTest, SelectByCharWithControllerDeletedDuringSelection) {
  CreateMenu();
  MenuItemView* const item_with_buttons = AddButtonMenuItems(true);
  GET_CHILD_BUTTON(button, item_with_buttons, 0);
  SetPendingStateItem(item_with_buttons);
  SetHotTrackedButton(button);

  CallbackOnAXEventObserver observer(
      ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([this]() { DestroyMenuController(); }));

  SelectByChar('t');

  EXPECT_TRUE(observer.fired());
  EXPECT_EQ(nullptr, menu_controller());
}

TEST_F(MenuControllerTest, SetSelectionIndices_MenuItemsOnly) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  MenuItemView* const item2 = submenu->GetMenuItemAt(1);
  MenuItemView* const item3 = submenu->GetMenuItemAt(2);
  MenuItemView* const item4 = submenu->GetMenuItemAt(3);
  OpenMenu(menu_item());

  ui::AXNodeData data;
  item1->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item3->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(3, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item4->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
}

TEST_F(MenuControllerTest,
       SetSelectionIndices_MenuItemsOnly_SkipHiddenAndDisabled) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  item1->SetEnabled(false);
  const MenuItemView* const item2 = submenu->GetMenuItemAt(1);
  MenuItemView* const item3 = submenu->GetMenuItemAt(2);
  item3->SetVisible(false);
  const MenuItemView* const item4 = submenu->GetMenuItemAt(3);
  OpenMenu(menu_item());

  ui::AXNodeData data;
  item2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item4->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
}

TEST_F(MenuControllerTest, SetSelectionIndices_Buttons) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  const MenuItemView* const item2 = submenu->GetMenuItemAt(1);
  const MenuItemView* const item3 = submenu->GetMenuItemAt(2);
  const MenuItemView* const item4 = submenu->GetMenuItemAt(3);
  const MenuItemView* const item5 = submenu->GetMenuItemAt(4);
  GET_CHILD_BUTTON(button1, item5, 0);
  GET_CHILD_BUTTON(button2, item5, 1);
  GET_CHILD_BUTTON(button3, item5, 2);
  OpenMenu(menu_item());

  ui::AXNodeData data;
  item1->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item3->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(3, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item4->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  button1->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  button2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(6, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  button3->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(7, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
}

TEST_F(MenuControllerTest, SetSelectionIndices_Buttons_SkipHiddenAndDisabled) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  const MenuItemView* const item2 = submenu->GetMenuItemAt(1);
  const MenuItemView* const item3 = submenu->GetMenuItemAt(2);
  const MenuItemView* const item4 = submenu->GetMenuItemAt(3);
  const MenuItemView* const item5 = submenu->GetMenuItemAt(4);
  GET_CHILD_BUTTON(button1, item5, 0);
  GET_CHILD_BUTTON(button2, item5, 1);
  GET_CHILD_BUTTON(button3, item5, 2);
  button1->SetEnabled(false);
  button2->SetVisible(false);
  OpenMenu(menu_item());

  ui::AXNodeData data;
  item1->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item3->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(3, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item4->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  button3->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
}

TEST_F(MenuControllerTest, SetSelectionIndices_NestedButtons) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  const MenuItemView* const item2 = submenu->GetMenuItemAt(1);
  const MenuItemView* const item3 = submenu->GetMenuItemAt(2);
  MenuItemView* const item4 = submenu->GetMenuItemAt(3);

  // This simulates how buttons are nested in views in the main app menu.
  auto* const container_view = item4->AddChildView(std::make_unique<View>());
  container_view->GetViewAccessibility().SetRole(ax::mojom::Role::kMenu);

  // There's usually a label before the traversable elements.
  container_view->AddChildView(std::make_unique<Label>());

  // Add two focusable buttons (buttons in menus are always focusable).
  auto* const button1 =
      container_view->AddChildView(std::make_unique<LabelButton>());
  button1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  button1->GetViewAccessibility().SetRole(ax::mojom::Role::kMenuItem);
  auto* const button2 =
      container_view->AddChildView(std::make_unique<LabelButton>());
  button2->GetViewAccessibility().SetRole(ax::mojom::Role::kMenuItem);
  button2->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  OpenMenu(menu_item());

  ui::AXNodeData data;
  item1->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item3->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(3, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  data = ui::AXNodeData();
  button1->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  data = ui::AXNodeData();
  button2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(5, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
}

TEST_F(MenuControllerTest, AccessibleProperties) {
  CreateMenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuScrollViewContainer* scroll_view_container =
      submenu->GetScrollViewContainer();

  ui::AXNodeData data;
  scroll_view_container->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kMenuBar);
}

TEST_F(MenuControllerTest, SetSelectionIndices_ChildrenChanged) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  MenuItemView* const item2 = submenu->GetMenuItemAt(1);
  const MenuItemView* const item3 = submenu->GetMenuItemAt(2);
  const MenuItemView* const item4 = submenu->GetMenuItemAt(3);
  const MenuItemView* const item5 = submenu->GetMenuItemAt(4);
  GET_CHILD_BUTTON(button1, item5, 0);
  GET_CHILD_BUTTON(button2, item5, 1);
  GET_CHILD_BUTTON(button3, item5, 2);
  OpenMenu(menu_item());

  const auto expect_coordinates = [](const View* v, std::optional<int> pos,
                                     std::optional<int> size) {
    ui::AXNodeData data;
    v->GetViewAccessibility().GetAccessibleNodeData(&data);
    const auto check_attribute = [&](const auto& expected, auto attribute) {
      EXPECT_EQ(expected.has_value(), data.HasIntAttribute(attribute));
      if (expected.has_value()) {
        EXPECT_EQ(expected.value(), data.GetIntAttribute(attribute));
      }
    };
    check_attribute(pos, ax::mojom::IntAttribute::kPosInSet);
    check_attribute(size, ax::mojom::IntAttribute::kSetSize);
  };

  expect_coordinates(item1, 1, 7);
  expect_coordinates(item2, 2, 7);
  expect_coordinates(item3, 3, 7);
  expect_coordinates(item4, 4, 7);
  expect_coordinates(button1, 5, 7);
  expect_coordinates(button2, 6, 7);
  expect_coordinates(button3, 7, 7);

  // Simulate a menu model update.
  item1->SetEnabled(false);
  button1->SetEnabled(false);
  const MenuItemView* const item6 = menu_item()->AppendMenuItem(6, u"Six");
  menu_item()->RemoveMenuItem(item2);
  MenuChildrenChanged(menu_item());

  // Verify that disabled menu items no longer have PosInSet or SetSize.
  expect_coordinates(item1, std::nullopt, std::nullopt);
  expect_coordinates(button1, std::nullopt, std::nullopt);
  expect_coordinates(item3, 1, 5);
  expect_coordinates(item4, 2, 5);
  expect_coordinates(button2, 3, 5);
  expect_coordinates(button3, 4, 5);
  expect_coordinates(item6, 5, 5);
}

// Tests that a menu opened asynchronously, will notify its
// MenuControllerDelegate when accessibility performs a do default action.
TEST_F(MenuControllerTest, AccessibilityDoDefaultCallsAccept) {
  CreateMenu();

  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  MenuItemView* const accepted = menu_item()->GetSubmenu()->GetMenuItemAt(0);
  ui::AXActionData data;
  data.action = ax::mojom::Action::kDoDefault;
  accepted->HandleAccessibleAction(data);
  views::test::WaitForMenuClosureAnimation();

  EXPECT_EQ(1, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_EQ(accepted, menu_controller_delegate()->on_menu_closed_menu());
  EXPECT_EQ(internal::MenuControllerDelegate::NOTIFY_DELEGATE,
            menu_controller_delegate()->on_menu_closed_notify_type());
}

// Test that the kSelectedChildrenChanged event is emitted on
// the root menu item when the selected menu item changes.
TEST_F(MenuControllerTest, AccessibilityEmitsSelectChildrenChanged) {
  CreateMenu();
  const test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kSelectedChildrenChanged), 0);

  // Arrow down to select an item checking the event has been emitted.
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kSelectedChildrenChanged), 1);

  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kSelectedChildrenChanged), 3);
}

TEST_F(MenuControllerTest, AccessibilityEmitsMenuOpenedClosedEvents) {
  // Don't show menu yet; test verifies accessibility counts before menu is
  // opened.
  CreateMenu({.show = false});
  const test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kMenuStart));
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kMenuEnd));
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kMenuPopupStart));
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kMenuPopupEnd));

  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft);
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kMenuStart));
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kMenuEnd));
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kMenuPopupStart));
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kMenuPopupEnd));

  menu_controller()->Cancel(MenuController::ExitType::kAll);

  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kMenuStart));
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kMenuEnd));
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kMenuPopupStart));
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kMenuPopupEnd));
}

// Test that in accessibility mode disabled menu items are taken into account
// during items indices assignment.
TEST_F(MenuControllerTest, AccessibilityDisabledItemsIndices) {
  CreateMenu();
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  MenuItemView* const item2 = submenu->GetMenuItemAt(1);
  const MenuItemView* const item3 = submenu->GetMenuItemAt(2);
  const MenuItemView* const item4 = submenu->GetMenuItemAt(3);

  item2->SetEnabled(false);

  OpenMenu(menu_item());

  ui::AXNodeData data;
  item1->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(1, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item2->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(2, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item3->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(3, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  item4->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
  EXPECT_EQ(4, data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
}

#if BUILDFLAG(IS_MAC)
// This test exercises a Mac-specific behavior, by which hotkeys using
// modifiers cause menus to close and the hotkeys to be handled by the browser
// window. This specific test case tries using cmd-ctrl-f, which normally
// means "Fullscreen".
TEST_F(MenuControllerTest, BrowserHotkeysCancelMenusAndAreRedispatched) {
  CreateMenu();

  int options = ui::EF_COMMAND_DOWN;
  ui::KeyEvent press_cmd(ui::EventType::kKeyPressed, ui::VKEY_COMMAND, options);
  menu_controller()->OnWillDispatchKeyEvent(&press_cmd);
  EXPECT_TRUE(showing());  // ensure the command press itself doesn't cancel

  options |= ui::EF_CONTROL_DOWN;
  ui::KeyEvent press_ctrl(ui::EventType::kKeyPressed, ui::VKEY_CONTROL,
                          options);
  menu_controller()->OnWillDispatchKeyEvent(&press_ctrl);
  EXPECT_TRUE(showing());

  ui::KeyEvent press_f(ui::EventType::kKeyPressed, ui::VKEY_F, options);
  menu_controller()->OnWillDispatchKeyEvent(&press_f);
  EXPECT_FALSE(showing());
  EXPECT_FALSE(press_f.handled());
  EXPECT_FALSE(press_f.stopped_propagation());
}

// This test verifies that releasing keys with modifiers does not close the
// menu. This prevents the menu from flashing open and immediately closing when
// users release keys after opening a menu with a keyboard shortcut containing
// multiple modifiers.
TEST_F(MenuControllerTest, KeyReleaseDoesNotCancelMenu) {
  // Don't show menu yet; test runs menu with kKeyboard source type.
  CreateMenu({.show = false});
  // Open the menu (simulating that it was opened by a keyboard shortcut).
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kKeyboard);
  ASSERT_TRUE(showing());

  // Simulate releasing a key while still holding modifiers (Cmd+Ctrl).
  // This simulates the user releasing keys after opening the menu with a
  // multi-modifier keyboard shortcut. This should NOT cancel the menu.
  int options = ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN;
  ui::KeyEvent release_key(ui::EventType::kKeyReleased, ui::VKEY_A, options);
  menu_controller()->OnWillDispatchKeyEvent(&release_key);
  EXPECT_TRUE(showing());

  // Release Ctrl key while still holding Cmd.
  // This should also NOT cancel the menu.
  ui::KeyEvent release_ctrl(ui::EventType::kKeyReleased, ui::VKEY_CONTROL,
                            ui::EF_COMMAND_DOWN);
  menu_controller()->OnWillDispatchKeyEvent(&release_ctrl);
  EXPECT_TRUE(showing());

  // Release Cmd key.
  // This should also NOT cancel the menu.
  ui::KeyEvent release_cmd(ui::EventType::kKeyReleased, ui::VKEY_COMMAND, 0);
  menu_controller()->OnWillDispatchKeyEvent(&release_cmd);
  EXPECT_TRUE(showing());
}

// This test verifies that pressing a new accelerator while a menu is open
// still closes the menu as expected.
TEST_F(MenuControllerTest, KeyPressWithModifierCancelsMenu) {
  // Don't show menu yet; test runs menu with kKeyboard source type.
  CreateMenu({.show = false});
  // Open the menu.
  menu_controller()->Run(owner(), nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kKeyboard);
  ASSERT_TRUE(showing());

  // Press a key with a modifier - this SHOULD close the menu.
  ui::KeyEvent press_key(ui::EventType::kKeyPressed, ui::VKEY_T,
                         ui::EF_COMMAND_DOWN);
  menu_controller()->OnWillDispatchKeyEvent(&press_key);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(showing());
}
#endif

TEST_F(MenuControllerTest, SubmenuOpenByKey) {
  CreateMenu();
  // Create a submenu.
  MenuItemView* const child_menu = menu_item()->GetSubmenu()->GetMenuItemAt(0);
  const SubmenuView* const submenu = child_menu->CreateSubmenu();
  child_menu->AppendMenuItem(5, u"Five");
  child_menu->AppendMenuItem(6, u"Six");

  // Open the menu and select the menu item that has a submenu.
  OpenMenu(menu_item());
  SetState(child_menu);
  EXPECT_EQ(1, pending_state_item()->GetCommand());
  EXPECT_EQ(nullptr, submenu->host());

  // Dispatch a key to open the submenu.
  DispatchKey(ui::VKEY_RIGHT);
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_NE(nullptr, submenu->host());
}

class ExecuteCommandWithoutClosingMenuTest : public MenuControllerTest {
 public:
  void SetUp() override {
    MenuControllerTest::SetUp();

    CreateMenu();

    ShowSubmenu();

    menu_delegate()->set_should_execute_command_without_closing_menu(true);
  }
};

TEST_F(ExecuteCommandWithoutClosingMenuTest, OnClick) {
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const menu_item_view = submenu->GetMenuItemAt(0);
  const gfx::Point press_location = menu_item_view->bounds().CenterPoint();
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, press_location,
                              press_location, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, press_location,
                              press_location, ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_TRUE(showing());
  EXPECT_EQ(menu_delegate()->execute_command_id(),
            menu_item_view->GetCommand());
}

TEST_F(ExecuteCommandWithoutClosingMenuTest, OnTap) {
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const menu_item_view = submenu->GetMenuItemAt(0);
  const gfx::Point tap_location = menu_item_view->bounds().CenterPoint();
  ProcessGestureEvent(
      submenu, ui::GestureEvent(
                   tap_location.x(), tap_location.y(), 0, ui::EventTimeForNow(),
                   ui::GestureEventDetails(ui::EventType::kGestureTap)));

  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_TRUE(showing());
  EXPECT_EQ(menu_delegate()->execute_command_id(),
            menu_item_view->GetCommand());
}

TEST_F(ExecuteCommandWithoutClosingMenuTest, OnReturnKey) {
  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());

  DispatchKey(ui::VKEY_DOWN);
  DispatchKey(ui::VKEY_RETURN);

  EXPECT_EQ(0, menu_controller_delegate()->on_menu_closed_called());
  EXPECT_TRUE(showing());
  EXPECT_EQ(menu_delegate()->execute_command_id(),
            menu_item()->GetSubmenu()->GetMenuItemAt(0)->GetCommand());
}

// Simple test to ensure child menu open direction is correctly set and
// retrieved.
TEST_F(MenuControllerTest, ChildMenuOpenDirectionStateUpdatesCorrectly) {
  CreateMenu();
  // Before any open directions have been set, the leading direction should
  // be used as the default for any depth value.
  EXPECT_EQ(MenuController::MenuOpenDirection::kLeading,
            GetChildMenuOpenDirectionAtDepth(0));
  EXPECT_EQ(MenuController::MenuOpenDirection::kLeading,
            GetChildMenuOpenDirectionAtDepth(1));
  EXPECT_EQ(MenuController::MenuOpenDirection::kLeading,
            GetChildMenuOpenDirectionAtDepth(10));

  // Set alternating open directions, this should be correctly reflected in
  // subsequent open direction queries.
  SetChildMenuOpenDirectionAtDepth(1,
                                   MenuController::MenuOpenDirection::kLeading);
  SetChildMenuOpenDirectionAtDepth(
      2, MenuController::MenuOpenDirection::kTrailing);
  SetChildMenuOpenDirectionAtDepth(3,
                                   MenuController::MenuOpenDirection::kLeading);
  SetChildMenuOpenDirectionAtDepth(
      4, MenuController::MenuOpenDirection::kTrailing);

  EXPECT_EQ(MenuController::MenuOpenDirection::kLeading,
            GetChildMenuOpenDirectionAtDepth(0));
  EXPECT_EQ(MenuController::MenuOpenDirection::kLeading,
            GetChildMenuOpenDirectionAtDepth(1));
  EXPECT_EQ(MenuController::MenuOpenDirection::kTrailing,
            GetChildMenuOpenDirectionAtDepth(2));
  EXPECT_EQ(MenuController::MenuOpenDirection::kLeading,
            GetChildMenuOpenDirectionAtDepth(3));
  EXPECT_EQ(MenuController::MenuOpenDirection::kTrailing,
            GetChildMenuOpenDirectionAtDepth(4));
  EXPECT_EQ(MenuController::MenuOpenDirection::kLeading,
            GetChildMenuOpenDirectionAtDepth(10));
}

TEST_F(MenuControllerTest, MenuHostHasCorrectZOrderLevel) {
  CreateMenu();
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuHost* const host = menu_host_for_submenu(submenu);

  // Ensure that the menu host has the correct z order level.
  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow, host->GetZOrderLevel());
}

// The menu has no bottom inset while its last item is a highlighted footnote,
// which paints the rounded bottom corners itself. Removing or restoring the
// footnote after the menu is shown must update the border accordingly.
TEST_F(MenuControllerTest, BorderFollowsHighlightedFootnote) {
  CreateMenu({.show = false});
  MenuItemView* const footnote = menu_item()->AppendMenuItemImpl(
      5, u"Footnote", ui::ImageModel(), MenuItemView::Type::kHighlighted);
  CreateMenu();
  MenuScrollViewContainer* const container =
      menu_item()->GetSubmenu()->GetScrollViewContainer();
  ASSERT_TRUE(container);
  const gfx::Insets insets_with_footnote = container->GetInsets();

  // Removing the footnote restores the bottom inset.
  menu_item()->RemoveMenuItem(footnote);
  menu_item()->ChildrenChanged();
  const gfx::Insets insets_without_footnote = container->GetInsets();
  EXPECT_GT(insets_without_footnote.bottom(), insets_with_footnote.bottom());
  EXPECT_EQ(insets_without_footnote.top(), insets_with_footnote.top());

  // Adding a footnote back drops it again.
  menu_item()->AppendMenuItemImpl(6, u"Footnote", ui::ImageModel(),
                                  MenuItemView::Type::kHighlighted);
  menu_item()->ChildrenChanged();
  EXPECT_EQ(container->GetInsets(), insets_with_footnote);
}

// `SubmenuView::set_suppress_top_border_inset(true)` removes the container's
// top vertical border inset when the border is created or recreated.
TEST_F(MenuControllerTest, BorderFollowsSuppressedTopInset) {
  CreateMenu({.show = false});
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  submenu->set_suppress_top_border_inset(true);
  CreateMenu();

  MenuScrollViewContainer* const container = submenu->GetScrollViewContainer();
  ASSERT_TRUE(container);
  const gfx::Insets insets_with_suppressed_top = container->GetInsets();

  submenu->set_suppress_top_border_inset(false);
  container->OnThemeChanged();
  const gfx::Insets insets_with_default_top = container->GetInsets();
  EXPECT_GT(insets_with_default_top.top(), insets_with_suppressed_top.top());
  EXPECT_EQ(insets_with_default_top.bottom(),
            insets_with_suppressed_top.bottom());

  submenu->set_suppress_top_border_inset(true);
  container->OnThemeChanged();
  EXPECT_EQ(container->GetInsets(), insets_with_suppressed_top);
}

TEST_F(MenuControllerTest, BubbleBorderFollowsSuppressedTopInset) {
  CreateMenu({.show = false});
  SubmenuView* const root_submenu = menu_item()->GetSubmenu();
  root_submenu->set_suppress_top_border_inset(true);
  CreateMenu({.position = MenuAnchorPosition::kBubbleRight});

  MenuScrollViewContainer* const container =
      root_submenu->GetScrollViewContainer();
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->HasBubbleBorder());
  const gfx::Insets insets_with_suppressed_top = container->GetInsets();
  const int suppressed_top_inset = container->top_border_inset();
  EXPECT_EQ(insets_with_suppressed_top.top() -
                container->outside_border_insets().top(),
            suppressed_top_inset);

  root_submenu->set_suppress_top_border_inset(false);
  container->OnThemeChanged();
  const gfx::Insets insets_with_default_top = container->GetInsets();
  const int default_top_inset = container->top_border_inset();
  EXPECT_GT(insets_with_default_top.top(), insets_with_suppressed_top.top());
  EXPECT_GT(default_top_inset, suppressed_top_inset);
  EXPECT_EQ(
      insets_with_default_top.top() - container->outside_border_insets().top(),
      default_top_inset);

  // Child submenu bubble positioning accounts for `top_border_inset()`.
  MenuItemView* const sub_item = menu_item()->AppendSubMenu(5, u"Submenu");
  sub_item->CreateSubmenu();
  SubmenuView* const child_submenu = sub_item->GetSubmenu();
  sub_item->AppendMenuItem(6, u"SubRow");
  menu_item()->ChildrenChanged();

  ShowSubmenu(root_submenu, [&](auto& params) {
    params.bounds = gfx::Rect(100, 100, 200, 30);
    params.bounds.Inset(-root_submenu->GetScrollViewContainer()->GetInsets());
  });
  MenuScrollViewContainer* const sub_container =
      child_submenu->GetScrollViewContainer();
  ASSERT_TRUE(sub_container);
  // `AppendSubMenu` above creates `sub_container` eagerly once `menu_item()`
  // has a controller, so recreate its border after toggling the flag.
  child_submenu->set_suppress_top_border_inset(true);
  const MenuBoundsOptions options = {
      .monitor_bounds = gfx::Rect(0, 0, 2000, 2000),
      .menu_anchor = MenuAnchorPosition::kBubbleRight};
  SetUpMenuControllerForCalculateBounds(options, sub_item);
  sub_container->OnThemeChanged();
  ASSERT_TRUE(sub_container->HasBubbleBorder());
  const int sub_suppressed_top_inset = sub_container->top_border_inset();
  const gfx::Rect sub_bounds_suppressed =
      CalculateBubbleMenuBoundsWithoutInsets(options, sub_item);

  child_submenu->set_suppress_top_border_inset(false);
  sub_container->OnThemeChanged();
  const int sub_default_top_inset = sub_container->top_border_inset();
  EXPECT_GT(sub_default_top_inset, sub_suppressed_top_inset);
  const gfx::Rect sub_bounds_default =
      CalculateBubbleMenuBoundsWithoutInsets(options, sub_item);
  EXPECT_GT(sub_bounds_suppressed.y(), sub_bounds_default.y());
}

// Tests that updating an empty menu's children, while the "empty item"
// placeholder is selected correctly transfers selection to the parent.
TEST_F(MenuControllerTest, RemoveEmptyMenuMenuItemWhileSelected) {
  CreateMenu();
  views::MenuItemView* const root_menu = menu_item();
  OpenMenu(root_menu);

  // Remove all items.
  root_menu->RemoveAllMenuItems();
  root_menu->ChildrenChanged();
  SubmenuView* const submenu = root_menu->GetSubmenu();
  ASSERT_TRUE(submenu);

  // The menu should only have an empty-menu menu item as a placeholder.
  ASSERT_EQ(1u, submenu->children().size());
  auto* const empty_child =
      AsViewClass<EmptyMenuMenuItem>(submenu->children()[0]);
  ASSERT_NE(empty_child, nullptr);
  menu_controller()->SelectItemAndOpenSubmenu(empty_child);
  ASSERT_TRUE(empty_child->IsSelected());

  // Adding a new item will remove the empty-menu menu item.
  // Selection should be transferred gracefully.
  views::MenuItemView* const item = root_menu->AppendMenuItem(1, u"item 1");
  item->SetVisible(true);
  root_menu->ChildrenChanged();

  // The parent should be selected and the remaining view should be the added
  // menu item.
  EXPECT_TRUE(root_menu->IsSelected());
  ASSERT_EQ(1u, submenu->children().size());
  EXPECT_EQ(item, submenu->children()[0]);
}

TEST_F(MenuControllerTest, FirstMenuItemSelectedWhenOpenedFromKeyboard) {
  // Don't show menu yet; test runs menu with kKeyboard source type.
  CreateMenu({.show = false});
  if (!PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    GTEST_SKIP() << "Behavior not present on this platform";
  }
  // Use existing menu items from the test setup.
  MenuItemView* root = menu_item();
  MenuItemView* item1 = root->GetSubmenu()->GetMenuItemAt(0);
  MenuItemView* item2 = root->GetSubmenu()->GetMenuItemAt(1);
  MenuItemView* item3 = root->GetSubmenu()->GetMenuItemAt(2);

  // Open the menu via keyboard input.
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, root,
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kKeyboard,
                         /*menu_type=*/MenuController::MenuType::kNormal,
                         /*is_nested_drag=*/false);

  EXPECT_TRUE(item1->IsSelected());
  EXPECT_FALSE(item2->IsSelected());
  EXPECT_FALSE(item3->IsSelected());
}

TEST_F(MenuControllerTest, NoItemSelectedWhenOpenedFromMouse) {
  // Don't show menu yet; test runs menu with kMouse source type.
  CreateMenu({.show = false});
  if (!PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    GTEST_SKIP() << "Behavior not present on this platform";
  }
  // Use existing menu items from the test setup.
  MenuItemView* root = menu_item();
  MenuItemView* item1 = root->GetSubmenu()->GetMenuItemAt(0);
  MenuItemView* item2 = root->GetSubmenu()->GetMenuItemAt(1);
  MenuItemView* item3 = root->GetSubmenu()->GetMenuItemAt(2);

  // Open the menu via mouse click.
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, root,
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kMouse,
                         /*menu_type=*/MenuController::MenuType::kNormal,
                         /*is_nested_drag=*/false);

  EXPECT_FALSE(item1->IsSelected());
  EXPECT_FALSE(item2->IsSelected());
  EXPECT_FALSE(item3->IsSelected());
}

TEST_F(MenuControllerTest,
       FirstMenuItemButtonHotTrackedWhenOpenedFromKeyboard) {
  // Don't show menu yet; test runs menu with kKeyboard source type.
  CreateMenu({.show = false});
  if (!PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    GTEST_SKIP() << "Behavior not present on this platform";
  }

  // Set up a menu with one button in the first menu item.
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* first_item = submenu->GetMenuItemAt(0);
  first_item->SetTitle(std::u16string());
  const View* const buttons_view = submenu->children()[0];
  first_item
      ->AddChildView(
          std::make_unique<LabelButton>(Button::PressedCallback(), u"Label"))
      // This is an in-menu button. Hence it must be always focusable.
      ->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Open the menu via keyboard input.
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kKeyboard,
                         /*menu_type=*/MenuController::MenuType::kNormal,
                         /*is_nested_drag=*/false);

  EXPECT_TRUE(first_item->IsSelected());

  // Access the button inside the first menu item.
  GET_CHILD_BUTTON(button1, buttons_view, 0);

  EXPECT_TRUE(button1->IsHotTracked());
}

TEST_F(MenuControllerTest,
       FirstMenuItemButtonNotHotTrackedWhenOpenedFromMouse) {
  // Don't show menu yet; test runs menu with kMouse source type.
  CreateMenu({.show = false});
  if (!PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    GTEST_SKIP() << "Behavior not present on this platform";
  }
  // Set up a menu with one button in the first menu item.
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* first_item = submenu->GetMenuItemAt(0);
  first_item->SetTitle(std::u16string());
  const View* const buttons_view = submenu->children()[0];
  first_item
      ->AddChildView(
          std::make_unique<LabelButton>(Button::PressedCallback(), u"Label"))
      // This is an in-menu button. Hence it must be always focusable.
      ->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Open the menu via mouse input.
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kMouse,
                         /*menu_type=*/MenuController::MenuType::kNormal,
                         /*is_nested_drag=*/false);

  EXPECT_FALSE(first_item->IsSelected());

  // Access the button inside the first menu item.
  GET_CHILD_BUTTON(button1, buttons_view, 0);

  EXPECT_FALSE(button1->IsHotTracked());
}

// Pressing the APPS key should show the context menu for the selected item
// (keyboard-initiated). Verifies that MenuDelegate::ShowContextMenu is called
// with the currently selected menu item as source.
TEST_F(MenuControllerTest, ContextMenuShownOnAppsKey) {
  CreateMenu();
  // Ensure menu is open and a selection exists.
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  SetPendingStateItem(submenu->GetMenuItemAt(0));

  // Dispatch APPS key and expect a context menu request routed to delegate.
  DispatchKey(ui::VKEY_APPS);

#if !BUILDFLAG(IS_MAC)
  EXPECT_EQ(1, menu_delegate()->show_context_menu_count());
  EXPECT_EQ(pending_state_item(), menu_delegate()->show_context_menu_source());
#else
  EXPECT_EQ(0, menu_delegate()->show_context_menu_count());
#endif
}

// Pressing Shift+F10 should show the context menu for the selected item
TEST_F(MenuControllerTest, ContextMenuShownOnShiftF10Key) {
  CreateMenu();
  // Ensure menu is open and a selection exists.
  ShowSubmenu();
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  SetPendingStateItem(submenu->GetMenuItemAt(0));

  // Dispatch Shift+F10 key and expect a context menu request routed to
  // delegate.
  DispatchKeyWithFlags(ui::VKEY_F10, false, true, false, false);

#if BUILDFLAG(IS_WIN)
  EXPECT_EQ(1, menu_delegate()->show_context_menu_count());
  EXPECT_EQ(pending_state_item(), menu_delegate()->show_context_menu_source());
#else
  EXPECT_EQ(0, menu_delegate()->show_context_menu_count());
#endif
}

// Test that the active descendant on the SubmenuView is updated to the
// selected menu item when selection changes.
TEST_F(MenuControllerTest, ActiveDescendantUpdatedOnMenuItemSelection) {
  CreateMenu();

  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const item1 = submenu->GetMenuItemAt(0);
  const MenuItemView* const item2 = submenu->GetMenuItemAt(1);

  // Arrow down to select the first item.
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(item1, pending_state_item());

  // Verify active descendant is set to item1 on the SubmenuView.
  ui::AXNodeData submenu_data;
  submenu->GetViewAccessibility().GetAccessibleNodeData(&submenu_data);
  EXPECT_TRUE(submenu_data.HasIntAttribute(
      ax::mojom::IntAttribute::kActivedescendantId));
  EXPECT_EQ(submenu_data.GetIntAttribute(
                ax::mojom::IntAttribute::kActivedescendantId),
            item1->GetViewAccessibility().GetUniqueId());

  // Arrow down to select the second item.
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(item2, pending_state_item());

  // Verify active descendant is now set to item2.
  submenu_data = ui::AXNodeData();
  submenu->GetViewAccessibility().GetAccessibleNodeData(&submenu_data);
  EXPECT_TRUE(submenu_data.HasIntAttribute(
      ax::mojom::IntAttribute::kActivedescendantId));
  EXPECT_EQ(submenu_data.GetIntAttribute(
                ax::mojom::IntAttribute::kActivedescendantId),
            item2->GetViewAccessibility().GetUniqueId());
}

// Test that the active descendant on the SubmenuView is updated to the
// hot-tracked button when a button inside a menu item is hot tracked.
TEST_F(MenuControllerTest, ActiveDescendantUpdatedOnHotButtonSet) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();

  // Select the menu item containing buttons (item at index 4, command 5).
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);

  // Navigate to "Four", then increment into the button item.
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());
  IncrementSelection();
  EXPECT_EQ(5, pending_state_item()->GetCommand());
  EXPECT_TRUE(button1->IsHotTracked());
  EXPECT_EQ(button1, hot_button());

  // Verify active descendant is set to button1 on the SubmenuView.
  ui::AXNodeData submenu_data;
  submenu->GetViewAccessibility().GetAccessibleNodeData(&submenu_data);
  EXPECT_TRUE(submenu_data.HasIntAttribute(
      ax::mojom::IntAttribute::kActivedescendantId));
  EXPECT_EQ(submenu_data.GetIntAttribute(
                ax::mojom::IntAttribute::kActivedescendantId),
            button1->GetViewAccessibility().GetUniqueId());

  // Move to the next button (button2).
  IncrementSelection();
  EXPECT_TRUE(button2->IsHotTracked());
  EXPECT_EQ(button2, hot_button());

  // Verify active descendant is now set to button2.
  submenu_data = ui::AXNodeData();
  submenu->GetViewAccessibility().GetAccessibleNodeData(&submenu_data);
  EXPECT_TRUE(submenu_data.HasIntAttribute(
      ax::mojom::IntAttribute::kActivedescendantId));
  EXPECT_EQ(submenu_data.GetIntAttribute(
                ax::mojom::IntAttribute::kActivedescendantId),
            button2->GetViewAccessibility().GetUniqueId());
}

// Test that when the hot button is cleared, the active descendant is restored
// to the selected menu item.
TEST_F(MenuControllerTest, ActiveDescendantRestoredWhenHotButtonCleared) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const MenuItemView* const item_with_buttons = submenu->GetMenuItemAt(4);

  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);

  // Navigate to "Four", then increment into the button item.
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());
  IncrementSelection();
  EXPECT_EQ(item_with_buttons, pending_state_item());
  EXPECT_EQ(button1, hot_button());

  // Verify active descendant is button1.
  ui::AXNodeData submenu_data;
  submenu->GetViewAccessibility().GetAccessibleNodeData(&submenu_data);
  EXPECT_EQ(submenu_data.GetIntAttribute(
                ax::mojom::IntAttribute::kActivedescendantId),
            button1->GetViewAccessibility().GetUniqueId());

  // Clear the hot button.
  SetHotTrackedButton(nullptr);
  EXPECT_EQ(nullptr, hot_button());

  // Verify active descendant is now set back to the menu item.
  submenu_data = ui::AXNodeData();
  submenu->GetViewAccessibility().GetAccessibleNodeData(&submenu_data);
  EXPECT_TRUE(submenu_data.HasIntAttribute(
      ax::mojom::IntAttribute::kActivedescendantId));
  EXPECT_EQ(submenu_data.GetIntAttribute(
                ax::mojom::IntAttribute::kActivedescendantId),
            item_with_buttons->GetViewAccessibility().GetUniqueId());
}

// Test that the kActiveDescendantChanged event is emitted when the selection
// changes.
TEST_F(MenuControllerTest, ActiveDescendantChangedEventOnSelection) {
  CreateMenu();
  const test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kActiveDescendantChanged), 0);

  // Arrow down to select an item, verifying the event is emitted.
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kActiveDescendantChanged), 1);

  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kActiveDescendantChanged), 2);
}

// Test that the kActiveDescendantChanged event is emitted when the hot button
// changes.
TEST_F(MenuControllerTest, ActiveDescendantChangedEventOnHotButton) {
  CreateMenu();
  const test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();

  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);

  // Navigate to "Four", then increment into the button item.
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());
  IncrementSelection();
  EXPECT_EQ(button1, hot_button());

  // Record the count after navigating to the button item.
  const int initial_count =
      ax_counter.GetCount(ax::mojom::Event::kActiveDescendantChanged);

  // Move to the next button - should emit kActiveDescendantChanged.
  IncrementSelection();
  EXPECT_EQ(button2, hot_button());
  EXPECT_GT(ax_counter.GetCount(ax::mojom::Event::kActiveDescendantChanged),
            initial_count);

  // Clear the hot button - should emit kActiveDescendantChanged when restoring
  // to the menu item.
  const int count_before_clear =
      ax_counter.GetCount(ax::mojom::Event::kActiveDescendantChanged);
  SetHotTrackedButton(nullptr);
  EXPECT_GT(ax_counter.GetCount(ax::mojom::Event::kActiveDescendantChanged),
            count_before_clear);
}

// Test that hot-tracking in-menu buttons continues to send selection events in
// addition to updating the active descendant. Windows screen readers use the
// native event mapped from kSelection to announce button-like menu controls.
TEST_F(MenuControllerTest, HotButtonSendsSelectionEvent) {
  CreateMenu();
  const test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();

  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);

  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());

  const int selection_count_before_hot_button =
      ax_counter.GetCount(ax::mojom::Event::kSelection);
  IncrementSelection();
  EXPECT_EQ(button1, hot_button());
  EXPECT_GT(ax_counter.GetCount(ax::mojom::Event::kSelection),
            selection_count_before_hot_button);

  const int selection_count_before_next_hot_button =
      ax_counter.GetCount(ax::mojom::Event::kSelection);
  IncrementSelection();
  EXPECT_EQ(button2, hot_button());
  EXPECT_GT(ax_counter.GetCount(ax::mojom::Event::kSelection),
            selection_count_before_next_hot_button);

  ui::AXNodeData submenu_data;
  submenu->GetViewAccessibility().GetAccessibleNodeData(&submenu_data);
  EXPECT_EQ(submenu_data.GetIntAttribute(
                ax::mojom::IntAttribute::kActivedescendantId),
            button2->GetViewAccessibility().GetUniqueId());
}

// Regression test for crbug.com/487373990. Verifies that drop target pointers
// are cleared when the target MenuItemView is destroyed.
TEST_F(MenuControllerTest, DropTargetClearedWhenEmptyMenuItemDestroyed) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");

  // Populate the empty submenu with an EmptyMenuMenuItem placeholder.
  UpdateEmptyMenusAndMetrics(submenu_item);
  SubmenuView* const submenu = submenu_item->GetSubmenu();

  // GetMenuItems() filters out EmptyMenuMenuItems, so find it directly.
  MenuItemView* empty_item = nullptr;
  for (View* child : submenu->children()) {
    if (IsViewClass<EmptyMenuMenuItem>(child)) {
      empty_item = AsViewClass<MenuItemView>(child);
      break;
    }
  }
  ASSERT_NE(empty_item, nullptr);

  SetDropMenuItem(empty_item, MenuDelegate::DropPosition::kOn);
  EXPECT_EQ(GetDropTarget(), empty_item);
  EXPECT_EQ(GetSubmenuDropItem(submenu), empty_item);

  // Adding a real item and re-running UpdateEmptyMenusAndMetrics destroys the
  // EmptyMenuMenuItem. The drop target references must be cleared.
  submenu_item->AppendMenuItem(11, u"Real Item");
  UpdateEmptyMenusAndMetrics(submenu_item);

  EXPECT_EQ(GetDropTarget(), nullptr);
  EXPECT_EQ(GetSubmenuDropItem(submenu), nullptr);
}

TEST_F(MenuControllerTest, GetForOwnerWidgetAndCancelAllActive) {
  EXPECT_EQ(nullptr, MenuController::GetForOwnerWidget(owner()));
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());

  CreateMenu();
  EXPECT_EQ(menu_controller(), MenuController::GetForOwnerWidget(owner()));
  EXPECT_EQ(menu_controller(), MenuController::GetActiveInstance());

  MenuController::CancelAllActive();
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

// Tests that menus are closed when the owner's window is moved or resized, e.g.
// when the window manager tiles the window, instead of staying detached at
// their old position.
TEST_F(MenuControllerTest, OwnerBoundsChangeCancelsMenu) {
  CreateMenu();
  EXPECT_EQ(MenuController::ExitType::kNone, menu_controller()->exit_type());

  // A notification with unchanged bounds keeps the menu open.
  gfx::Rect bounds = owner()->GetWindowBoundsInScreen();
  menu_controller()->OnWidgetBoundsChanged(owner(), bounds);
  EXPECT_EQ(MenuController::ExitType::kNone, menu_controller()->exit_type());

  bounds.Offset(10, 10);
  bounds.set_width(bounds.width() + 20);
  owner()->SetBounds(bounds);
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
}

// Tests that for a menu owned by a widget anchored to another window (e.g. a
// bubble), moving the owner keeps the menu open but moving its primary window
// closes it.
TEST_F(MenuControllerTest, PrimaryWindowBoundsChangeCancelsMenu) {
  class AnchoredWidget : public Widget {
   public:
    explicit AnchoredWidget(Widget* primary) : primary_(primary) {}
    Widget* GetPrimaryWindowWidget() override { return primary_; }

   private:
    raw_ptr<Widget> primary_;
  };
  AnchoredWidget bubble(owner());
  bubble.Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                           Widget::InitParams::TYPE_WINDOW_FRAMELESS));
  bubble.SetBounds(gfx::Rect(0, 0, 100, 100));
  bubble.Show();

  CreateMenu({.show = false});
  menu_controller()->Run(&bubble, nullptr, menu_item(), gfx::Rect(),
                         MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);
  bubble.SetBounds(gfx::Rect(10, 10, 120, 120));
  EXPECT_EQ(MenuController::ExitType::kNone, menu_controller()->exit_type());

  gfx::Rect bounds = owner()->GetWindowBoundsInScreen();
  bounds.Offset(10, 10);
  owner()->SetBounds(bounds);
  EXPECT_EQ(MenuController::ExitType::kAll, menu_controller()->exit_type());
  bubble.CloseNow();
}

TEST_F(MenuControllerTest, SelectChildButtonViewByMnemonic) {
  if (!MenuConfig::instance().use_mnemonics) {
    GTEST_SKIP() << "Mnemonics are not enabled on this platform";
  }

  CreateMenu();
  SetHasMnemonics(true);
  MenuItemView* const buttons_item = AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  SubmenuView* const root_submenu = menu_item()->GetSubmenu();
  root_submenu->GetMenuItemAt(0)->SetTitle(u"&One");
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);
  GET_CHILD_BUTTON(button3, buttons_view, 2);

  int button1_clicks = 0;
  int button2_clicks = 0;
  int button3_clicks = 0;
  button1->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button1_clicks)));
  button2->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button2_clicks)));
  button3->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button3_clicks)));

  button1->SetProperty(kMenuMnemonicKey, u'z');
  button2->SetProperty(kMenuMnemonicKey, u'o');
  button3->SetProperty(kMenuMnemonicKey, u'o');

  // Unique match on button1 via mnemonic 'z' hot-tracks and activates button1.
  SelectByChar('z');
  EXPECT_EQ(buttons_item, pending_state_item());
  EXPECT_EQ(button1, hot_button());
  EXPECT_EQ(1, button1_clicks);

  // Multiple matches: item 1 has mnemonic 'o', button2 has mnemonic 'o', and
  // button3 has mnemonic 'o'. Pressing 'o' cycles from the currently
  // hot-tracked button1 to button2 -> button3 -> item 1 without triggering any
  // button.
  SelectByChar('o');
  EXPECT_EQ(buttons_item, pending_state_item());
  EXPECT_EQ(button2, hot_button());
  EXPECT_EQ(0, button2_clicks);

  SelectByChar('o');
  EXPECT_EQ(buttons_item, pending_state_item());
  EXPECT_EQ(button3, hot_button());
  EXPECT_EQ(0, button3_clicks);

  // Wrap around back to item 1.
  SelectByChar('o');
  EXPECT_EQ(1, pending_state_item()->GetCommand());
  EXPECT_EQ(nullptr, hot_button());

  // Next 'o' advances to button2 again.
  SelectByChar('o');
  EXPECT_EQ(buttons_item, pending_state_item());
  EXPECT_EQ(button2, hot_button());
  EXPECT_EQ(0, button2_clicks);
}

TEST_F(MenuControllerTest, SelectChildButtonViewWithSubmenuByMnemonic) {
  if (!MenuConfig::instance().use_mnemonics) {
    GTEST_SKIP() << "Mnemonics are not enabled on this platform";
  }

  CreateMenu();
  SetHasMnemonics(true);
  MenuItemView* const buttons_item = AddButtonMenuItems(/*single_child=*/true);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);

  MenuItemView* const anchored_submenu =
      menu_item()->AppendSubMenu(6, std::u16string());
  anchored_submenu->SetVisible(false);
  MenuItemView* const sub_item = anchored_submenu->AppendMenuItem(7, u"About");
  anchored_submenu->SetAnchorView(button1);

  button1->SetProperty(kMenuMnemonicKey, u'e');

  // Pressing 'e' should open the anchored submenu and select its first item.
  SelectByChar('e');
  EXPECT_TRUE(anchored_submenu->SubmenuIsShowing());
  EXPECT_EQ(sub_item, pending_state_item());
  EXPECT_EQ(buttons_item, buttons_item);

  anchored_submenu->SetAnchorView(nullptr);
}

// Tests that prefix selection reaches child buttons that set
// kMenuPrefixTextKey, and that a multi-character prefix continues across them.
TEST_F(MenuControllerTest, PrefixSelectChildButtons) {
  CreateMenu();
  SetComboboxType(MenuController::ComboboxType::kReadonly);
  MenuItemView* const buttons_item = AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);
  GET_CHILD_BUTTON(button3, buttons_view, 2);
  button1->SetProperty(kMenuPrefixTextKey, u"Cut");
  button2->SetProperty(kMenuPrefixTextKey, u"Copy");
  button3->SetProperty(kMenuPrefixTextKey, u"Paste");

  base::SimpleTestTickClock clock;
  clock.Advance(base::Seconds(10));
  menu_controller()->SetPrefixSelectorTickClockForTesting(&clock);

  // "c" matches the first button.
  SelectByChar('c');
  EXPECT_EQ(buttons_item, pending_state_item());
  EXPECT_EQ(button1, hot_button());

  // Continuing the prefix to "co" moves to the next matching button.
  SelectByChar('o');
  EXPECT_EQ(buttons_item, pending_state_item());
  EXPECT_EQ(button2, hot_button());

  // After the prefix times out, "t" selects a menu item and clears the
  // hot-tracked button.
  clock.Advance(base::Seconds(2));
  SelectByChar('t');
  EXPECT_EQ(2, pending_state_item()->GetCommand());
  EXPECT_EQ(nullptr, hot_button());

  // "p" searches forward from the selected item and reaches the last button.
  clock.Advance(base::Seconds(2));
  SelectByChar('p');
  EXPECT_EQ(buttons_item, pending_state_item());
  EXPECT_EQ(button3, hot_button());
  menu_controller()->SetPrefixSelectorTickClockForTesting(
      base::DefaultTickClock::GetInstance());
}

// Tests that buttons without kMenuPrefixTextKey (e.g. icon-only buttons) are
// not prefix-selectable, even if their accessible names match, and don't
// replace the row of the menu item that contains them.
TEST_F(MenuControllerTest, PrefixSelectIgnoresIconOnlyButtons) {
  CreateMenu();
  SetComboboxType(MenuController::ComboboxType::kReadonly);
  MenuItemView* const icons_item = menu_item()->AppendMenuItem(5, u"Five");
  for (const char16_t* name : {u"Forward", u"Zoom in"}) {
    auto* const button =
        icons_item->AddChildView(std::make_unique<ImageButton>());
    button->SetFocusBehavior(View::FocusBehavior::ALWAYS);
    button->GetViewAccessibility().SetName(std::u16string(name));
  }
  ShowSubmenu();

  base::SimpleTestTickClock clock;
  clock.Advance(base::Seconds(10));
  menu_controller()->SetPrefixSelectorTickClockForTesting(&clock);

  // "f" matches "Four" first.
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());
  EXPECT_EQ(nullptr, hot_button());

  // The next "f" reaches the "Five" item itself, not its "Forward" button.
  clock.Advance(base::Seconds(2));
  SelectByChar('f');
  EXPECT_EQ(icons_item, pending_state_item());
  EXPECT_EQ(nullptr, hot_button());

  // And wraps back to "Four".
  clock.Advance(base::Seconds(2));
  SelectByChar('f');
  EXPECT_EQ(4, pending_state_item()->GetCommand());
  EXPECT_EQ(nullptr, hot_button());

  // "z" matches only the "Zoom in" button's accessible name, so nothing
  // changes.
  clock.Advance(base::Seconds(2));
  SelectByChar('z');
  EXPECT_EQ(4, pending_state_item()->GetCommand());
  EXPECT_EQ(nullptr, hot_button());
  menu_controller()->SetPrefixSelectorTickClockForTesting(
      base::DefaultTickClock::GetInstance());
}

// Tests that prefix selection keeps a literal '&' in items with mnemonics
// disabled, and strips it from items with mnemonics enabled.
TEST_F(MenuControllerTest, PrefixSelectRespectsMayHaveMnemonics) {
  CreateMenu();
  SetComboboxType(MenuController::ComboboxType::kReadonly);
  menu_item()->AppendMenuItem(5, u"R&D")->SetMayHaveMnemonics(false);
  menu_item()->AppendMenuItem(6, u"R&Dee");
  ShowSubmenu();

  base::SimpleTestTickClock clock;
  clock.Advance(base::Seconds(10));
  menu_controller()->SetPrefixSelectorTickClockForTesting(&clock);

  // "r" matches "R&D" first.
  SelectByChar('r');
  EXPECT_EQ(5, pending_state_item()->GetCommand());

  // "rd" doesn't match the literal "R&D", but matches "RDee".
  SelectByChar('d');
  EXPECT_EQ(6, pending_state_item()->GetCommand());
  menu_controller()->SetPrefixSelectorTickClockForTesting(
      base::DefaultTickClock::GetInstance());
}

TEST_F(MenuControllerTest, DragBetweenButtonsAndMenuItems) {
  MenuController::TurnOffMenuSelectionHoldForTest();
  CreateMenu();
  menu_delegate()->set_should_execute_command_without_closing_menu(true);
  menu_delegate()->set_should_drag_activate_child_buttons(true);
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);
  MenuItemView* const item1 = submenu->GetMenuItemAt(0);

  int button1_clicks = 0;
  int button2_clicks = 0;
  button1->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button1_clicks)));
  button2->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button2_clicks)));

  const gfx::Point loc1 = View::ConvertPointToTarget(
      button1, submenu, button1->GetLocalBounds().CenterPoint());
  const gfx::Point loc2 = View::ConvertPointToTarget(
      button2, submenu, button2->GetLocalBounds().CenterPoint());
  const gfx::Point loc_item1 = item1->bounds().CenterPoint();

  // 1. Drag from button1 to button2 and release: activates button2.
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, loc1, loc1,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(button1, hot_button());

  ProcessMouseDragged(
      submenu, ui::MouseEvent(ui::EventType::kMouseDragged, loc2, loc2,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(button2, hot_button());

  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, loc2, loc2,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(0, button1_clicks);
  EXPECT_EQ(1, button2_clicks);

  // 2. Drag from item1 to button1 and release: activates button1.
  ProcessMousePressed(
      submenu,
      ui::MouseEvent(ui::EventType::kMousePressed, loc_item1, loc_item1,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(item1, pending_state_item());

  ProcessMouseDragged(
      submenu, ui::MouseEvent(ui::EventType::kMouseDragged, loc1, loc1,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(button1, hot_button());

  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, loc1, loc1,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(1, button1_clicks);

  // 3. Drag from button1 to item1 and release: activates item1.
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, loc1, loc1,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(button1, hot_button());

  ProcessMouseDragged(
      submenu,
      ui::MouseEvent(ui::EventType::kMouseDragged, loc_item1, loc_item1,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(nullptr, hot_button());
  EXPECT_EQ(item1, pending_state_item());

  ProcessMouseReleased(
      submenu,
      ui::MouseEvent(ui::EventType::kMouseReleased, loc_item1, loc_item1,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(1, menu_delegate()->execute_command_id());
}

TEST_F(MenuControllerTest, DragBetweenButtonsDefaultDoesNotActivate) {
  MenuController::TurnOffMenuSelectionHoldForTest();
  CreateMenu();
  menu_delegate()->set_should_execute_command_without_closing_menu(true);
  // Default is ShouldDragActivateChildButtons() == false.
  ASSERT_FALSE(menu_delegate()->ShouldDragActivateChildButtons());
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  GET_CHILD_BUTTON(button2, buttons_view, 1);

  int button1_clicks = 0;
  int button2_clicks = 0;
  button1->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button1_clicks)));
  button2->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button2_clicks)));

  const gfx::Point loc1 = View::ConvertPointToTarget(
      button1, submenu, button1->GetLocalBounds().CenterPoint());
  const gfx::Point loc2 = View::ConvertPointToTarget(
      button2, submenu, button2->GetLocalBounds().CenterPoint());

  // Drag from button1 to button2 and release: button2 is NOT activated because
  // the drag click was cancelled on button1, preserving default button
  // behavior.
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, loc1, loc1,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  ProcessMouseDragged(
      submenu, ui::MouseEvent(ui::EventType::kMouseDragged, loc2, loc2,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, loc2, loc2,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(0, button1_clicks);
  EXPECT_EQ(0, button2_clicks);
}

TEST_F(MenuControllerTest, DragFromMenuItemToButtonDefaultDoesNotActivate) {
  MenuController::TurnOffMenuSelectionHoldForTest();
  CreateMenu();
  menu_delegate()->set_should_execute_command_without_closing_menu(true);
  // Default is ShouldDragActivateChildButtons() == false.
  ASSERT_FALSE(menu_delegate()->ShouldDragActivateChildButtons());
  AddButtonMenuItems(/*single_child=*/false);
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  const View* const buttons_view = submenu->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button1, buttons_view, 0);
  MenuItemView* const item1 = submenu->GetMenuItemAt(0);

  int button1_clicks = 0;
  button1->SetCallback(base::BindRepeating([](int* count) { ++(*count); },
                                           base::Unretained(&button1_clicks)));

  const gfx::Point loc_item1 = item1->bounds().CenterPoint();
  const gfx::Point loc1 = View::ConvertPointToTarget(
      button1, submenu, button1->GetLocalBounds().CenterPoint());

  // Drag from item1 to button1 and release: button1 is NOT activated when
  // ShouldDragActivateChildButtons is false, and this must not crash.
  ProcessMousePressed(
      submenu,
      ui::MouseEvent(ui::EventType::kMousePressed, loc_item1, loc_item1,
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(item1, pending_state_item());

  ProcessMouseDragged(
      submenu, ui::MouseEvent(ui::EventType::kMouseDragged, loc1, loc1,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(nullptr, hot_button());

  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, loc1, loc1,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(0, button1_clicks);
}

namespace {

// Replaces the title of `item` with a focusable Textfield and returns it.
Textfield* AddTextfieldToMenuItem(MenuItemView* item) {
  item->SetTitle(std::u16string());
  auto* const textfield = item->AddChildView(std::make_unique<Textfield>());
  textfield->SetBoundsRect(gfx::Rect(0, 0, 80, 20));
  textfield->GetViewAccessibility().SetName(u"Search");
  return textfield;
}

}  // namespace

// Keyboard focus, key routing, and traversal for a Textfield that shares a
// menu item with a button.
TEST_F(MenuControllerTest, MenuHostedTextfieldKeyboardNavigation) {
  CreateMenu({.show = false});
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const first_item = submenu->GetMenuItemAt(0);
  MenuItemView* const last_item = submenu->GetMenuItemAt(3);
  Textfield* const textfield = AddTextfieldToMenuItem(first_item);
  auto* const sibling_button = first_item->AddChildView(
      std::make_unique<LabelButton>(Button::PressedCallback(), u"Action"));
  sibling_button->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kKeyboard);
  const ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  const test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  auto active_descendant_id = [&] {
    ui::AXNodeData data;
    submenu->GetViewAccessibility().GetAccessibleNodeData(&data);
    return data.GetIntAttribute(ax::mojom::IntAttribute::kActivedescendantId);
  };
  // Returns true if the menu consumed `event`, false if it only marked it
  // handled so the InputMethod can still insert or compose.
  auto consumed = [&](ui::KeyEvent event) {
    const ui::PostDispatchAction action =
        menu_controller()->OnWillDispatchKeyEvent(&event);
    EXPECT_TRUE(event.handled());
    return action == ui::POST_DISPATCH_NONE && event.stopped_propagation();
  };

  // Opening from the keyboard never focuses the textfield, so mnemonics keep
  // working; Windows pre-selects `first_item` for screen readers.
  EXPECT_EQ(views::PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard,
            first_item->IsSelected());
  EXPECT_FALSE(textfield->HasFocus());

  DispatchKey(ui::VKEY_DOWN);
  ASSERT_TRUE(textfield->HasFocus());
  EXPECT_TRUE(menu_controller()->HasFocusedTextfield());
  EXPECT_EQ(nullptr, hot_button());
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kFocus, textfield));
  EXPECT_EQ(textfield->GetViewAccessibility().GetUniqueId(),
            active_descendant_id());

  // Editing keys, including Shift+Down, go to the textfield.
  textfield->SetText(u"ab");
  DispatchKey(ui::VKEY_BACK);
  EXPECT_EQ(u"a", textfield->GetText());
  DispatchKeyWithFlags(ui::VKEY_DOWN, /*alt=*/false, /*shift=*/true,
                       /*control_or_command=*/false, /*caps_lock=*/false);
  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_EQ(first_item, pending_state_item());

  // Unconsumed Return and Tab stop at the menu; key presses stay available to
  // the InputMethod without reaching the owner widget.
  EXPECT_FALSE(consumed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_PROCESSKEY, 0)));
  EXPECT_FALSE(
      consumed(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_C, 0)));
  EXPECT_TRUE(
      consumed(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_RETURN, 0)));
  EXPECT_TRUE(
      consumed(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_TAB, 0)));

  // Character events are typed into the textfield by the menu, once.
  EXPECT_TRUE(consumed(
      ui::KeyEvent::FromCharacter(u'c', ui::VKEY_C, ui::DomCode::NONE, 0)));
  EXPECT_EQ(u"ac", textfield->GetText());

  // Keys the IME passes through mid-composition are not consumed, since that
  // resets the composition; Escape cancels the composition, not the menu.
  ui::CompositionText composition;
  composition.text = u"x";
  textfield->SetCompositionText(composition);
  for (const ui::KeyboardCode key :
       {ui::VKEY_DOWN, ui::VKEY_UP, ui::VKEY_RETURN, ui::VKEY_TAB}) {
    SCOPED_TRACE(key);
    EXPECT_FALSE(consumed(ui::KeyEvent(ui::EventType::kKeyPressed, key, 0)));
    EXPECT_TRUE(textfield->HasCompositionText());
    EXPECT_EQ(first_item, pending_state_item());
  }
  DispatchKey(ui::VKEY_ESCAPE);
  EXPECT_FALSE(textfield->HasCompositionText());
  EXPECT_EQ(MenuController::ExitType::kNone, menu_exit_type());

  // Down moves to the sibling button, then the next item; Up comes back.
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_FALSE(textfield->HasFocus());
  EXPECT_EQ(sibling_button, hot_button());
  EXPECT_EQ(sibling_button->GetViewAccessibility().GetUniqueId(),
            active_descendant_id());
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(nullptr, hot_button());
  EXPECT_EQ(submenu->GetMenuItemAt(1), pending_state_item());
  EXPECT_EQ(submenu->GetMenuItemAt(1)->GetViewAccessibility().GetUniqueId(),
            active_descendant_id());
  DispatchKey(ui::VKEY_UP);
  EXPECT_EQ(sibling_button, hot_button());
  DispatchKey(ui::VKEY_UP);
  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_EQ(nullptr, hot_button());

  // Home that lands on the textfield does not also move its caret.
  DispatchKey(ui::VKEY_DOWN);
  DispatchKey(ui::VKEY_DOWN);
  DispatchKey(ui::VKEY_END);
  ASSERT_EQ(last_item, pending_state_item());
  textfield->SetText(u"ab");
  textfield->SetSelectedRange(gfx::Range(1));
  DispatchKey(ui::VKEY_HOME);
  ASSERT_TRUE(textfield->HasFocus());
  EXPECT_EQ(gfx::Range(1), textfield->GetSelectedRange());

  DispatchKey(ui::VKEY_ESCAPE);
  EXPECT_EQ(MenuController::ExitType::kAll, menu_exit_type());
  EXPECT_FALSE(textfield->HasFocus());
}

// Mouse, wheel, and visibility changes around a focused Textfield keep focus
// and screen-reader focus consistent.
TEST_F(MenuControllerTest, MenuHostedTextfieldMouseAndVisibility) {
  MenuController::TurnOffMenuSelectionHoldForTest();
  CreateMenu({.show = false});
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const first_item = submenu->GetMenuItemAt(0);
  MenuItemView* const second_item = submenu->GetMenuItemAt(1);
  Textfield* const textfield = AddTextfieldToMenuItem(first_item);
  // A non-focusable button inside the textfield, like a search field's clear
  // button.
  auto* const inline_button = textfield->AddChildView(
      std::make_unique<LabelButton>(Button::PressedCallback(), u"X"));
  inline_button->SetFocusBehavior(View::FocusBehavior::NEVER);
  auto* const sibling_button = first_item->AddChildView(
      std::make_unique<LabelButton>(Button::PressedCallback(), u"Action"));
  sibling_button->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kMouse);
  // After layout, so the button sits inside the textfield and clear of its
  // center.
  inline_button->SetBoundsRect(
      gfx::Rect(0, 0, textfield->width() / 4, textfield->height()));
  const ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  const test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  // Reads the popup focus override from whichever store the platform uses
  // (AXPlatformNode with native accessibility, AXAuraObjCache otherwise).
  auto has_popup_focus = [](View* view) {
    return view->GetViewAccessibility().IsFocusedForTesting();
  };
  auto move_to = [&](const gfx::Point& loc, int flags = 0) {
    ProcessMouseMoved(submenu,
                      ui::MouseEvent(ui::EventType::kMouseMoved, loc, loc,
                                     ui::EventTimeForNow(), flags, 0));
  };
  const gfx::Point tf_loc = View::ConvertPointToTarget(
      textfield, submenu, textfield->GetLocalBounds().CenterPoint());
  const gfx::Point second_loc = second_item->bounds().CenterPoint();
  const gfx::Point outside(-50, -50);

  // Clicking the textfield focuses it and selects its item.
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, tf_loc, tf_loc,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, tf_loc, tf_loc,
                              ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                              ui::EF_LEFT_MOUSE_BUTTON));
  ASSERT_TRUE(textfield->HasFocus());
  EXPECT_EQ(first_item, pending_state_item());
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kFocus, textfield));
#if !BUILDFLAG(IS_MAC)
  // macOS skips the override while the app is inactive, as in SetSelection().
  EXPECT_TRUE(has_popup_focus(textfield));
#endif

  // Hovering the inline button, wheel-scrolling over another item, and
  // synthesized moves (e.g. from relayout while typing) keep focus.
  move_to(View::ConvertPointToTarget(
      inline_button, submenu, inline_button->GetLocalBounds().CenterPoint()));
  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_EQ(nullptr, hot_button());
  // The hovered inline button is not the menu's hot button, so arrow keys
  // still start from the textfield.
  ASSERT_EQ(Button::STATE_HOVERED, inline_button->GetState());
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(sibling_button, hot_button());
  DispatchKey(ui::VKEY_UP);
  ASSERT_TRUE(textfield->HasFocus());
  ProcessMouseWheel(
      submenu,
      ui::MouseWheelEvent(gfx::Vector2d(0, -ui::MouseWheelEvent::kWheelDelta),
                          second_loc, second_loc, ui::EventTimeForNow(), 0, 0));
  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_EQ(first_item, pending_state_item());
  move_to(second_loc, ui::EF_IS_SYNTHESIZED);
  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_EQ(first_item, pending_state_item());

  // Leaving the menu keeps focus, the selection, and the popup focus override
  // on the textfield.
  move_to(outside);
  EXPECT_EQ(first_item, pending_state_item());
  EXPECT_TRUE(textfield->HasFocus());
#if !BUILDFLAG(IS_MAC)
  EXPECT_TRUE(has_popup_focus(textfield));
#endif

  // A real move to another item clears focus; Return on the textfield's item
  // focuses it instead of accepting.
  move_to(second_loc);
  EXPECT_FALSE(textfield->HasFocus());
  EXPECT_EQ(second_item, pending_state_item());
  move_to(tf_loc);
  EXPECT_FALSE(textfield->HasFocus());
  DispatchKey(ui::VKEY_RETURN);
  EXPECT_NE(MenuController::ExitType::kAll, menu_exit_type());
  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_EQ(3, ax_counter.GetCount(ax::mojom::Event::kFocus, textfield));

  // Down moves from the textfield to the sibling button and Up returns, also
  // after the pointer leaves the menu.
  move_to(outside);
  EXPECT_TRUE(textfield->HasFocus());
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(first_item, pending_state_item());
  EXPECT_EQ(sibling_button, hot_button());
  EXPECT_FALSE(textfield->HasFocus());
  DispatchKey(ui::VKEY_UP);
  ASSERT_TRUE(textfield->HasFocus());

  // Hiding the textfield clears focus and the override without moving focus to
  // the sibling.
  textfield->SetVisible(false);
  EXPECT_FALSE(textfield->HasFocus());
  EXPECT_FALSE(sibling_button->HasFocus());
  EXPECT_FALSE(has_popup_focus(textfield));

  // Focus requested directly (by the hosting view or a gesture tap) while
  // another item is selected moves the selection to the textfield's item.
  textfield->SetVisible(true);
  move_to(second_loc);
  ASSERT_EQ(second_item, pending_state_item());
  textfield->RequestFocus();
  ASSERT_TRUE(textfield->HasFocus());
  EXPECT_EQ(first_item, pending_state_item());
  EXPECT_EQ(5, ax_counter.GetCount(ax::mojom::Event::kFocus, textfield));
#if !BUILDFLAG(IS_MAC)
  EXPECT_TRUE(has_popup_focus(textfield));
#endif

  menu_controller()->Cancel(MenuController::ExitType::kAll);
  EXPECT_FALSE(has_popup_focus(textfield));
}

// A Textfield in a nested submenu takes focus and input. With
// arrow_key_selection_wraps off (the macOS default), its submenu stops at the
// boundaries like any other submenu.
TEST_F(MenuControllerTest, MenuHostedTextfieldInNestedSubmenu) {
  base::AutoReset<bool> disable_wrap(
      &const_cast<MenuConfig&>(MenuConfig::instance())
           .arrow_key_selection_wraps,
      false);
  CreateMenu({.show = false});
  MenuItemView* const parent_item = menu_item()->GetSubmenu()->GetMenuItemAt(0);
  MenuItemView* const nested_first =
      parent_item->AppendMenuItem(101, std::u16string());
  Textfield* const nested_textfield = AddTextfieldToMenuItem(nested_first);
  MenuItemView* const nested_second =
      parent_item->AppendMenuItem(102, u"Nested Two");
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);

  DispatchKey(ui::VKEY_DOWN);
  ASSERT_EQ(parent_item, pending_state_item());
  DispatchKey(ui::VKEY_RIGHT);
  ASSERT_EQ(nested_first, pending_state_item());
  DispatchKey(ui::VKEY_DOWN);
  ASSERT_TRUE(nested_textfield->HasFocus());
  EXPECT_TRUE(menu_controller()->HasFocusedTextfield());
  nested_textfield->SetText(u"xy");
  DispatchKey(ui::VKEY_BACK);
  EXPECT_EQ(u"x", nested_textfield->GetText());

  DispatchKey(ui::VKEY_UP);
  EXPECT_EQ(nested_first, pending_state_item());
  EXPECT_TRUE(nested_textfield->HasFocus());

  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(nested_second, pending_state_item());
  EXPECT_FALSE(nested_textfield->HasFocus());
  EXPECT_FALSE(menu_controller()->HasFocusedTextfield());
  DispatchKey(ui::VKEY_DOWN);
  EXPECT_EQ(nested_second, pending_state_item());

  menu_controller()->Cancel(MenuController::ExitType::kAll);
}

// Right-clicking a menu-hosted Textfield neither closes the menu nor blurs the
// textfield.
TEST_F(MenuControllerTest, MenuHostedTextfieldRightClickKeepsMenuOpen) {
  MenuController::TurnOffMenuSelectionHoldForTest();
  CreateMenu({.show = false});
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  Textfield* const textfield =
      AddTextfieldToMenuItem(submenu->GetMenuItemAt(0));
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);
  DispatchKey(ui::VKEY_DOWN);
  ASSERT_TRUE(textfield->HasFocus());

  const gfx::Point tf_loc = View::ConvertPointToTarget(
      textfield, submenu, textfield->GetLocalBounds().CenterPoint());
  ProcessMousePressed(
      submenu, ui::MouseEvent(ui::EventType::kMousePressed, tf_loc, tf_loc,
                              ui::EventTimeForNow(), ui::EF_RIGHT_MOUSE_BUTTON,
                              ui::EF_RIGHT_MOUSE_BUTTON));
  ProcessMouseReleased(
      submenu, ui::MouseEvent(ui::EventType::kMouseReleased, tf_loc, tf_loc,
                              ui::EventTimeForNow(), ui::EF_RIGHT_MOUSE_BUTTON,
                              ui::EF_RIGHT_MOUSE_BUTTON));
  EXPECT_EQ(MenuController::ExitType::kNone, menu_exit_type());
  EXPECT_TRUE(textfield->HasFocus());

  menu_controller()->Cancel(MenuController::ExitType::kAll);
}

// Up arrow from a hot-tracked button that became disabled selects the last
// enabled button in the item, as it did before menu-hosted Textfield support.
TEST_F(MenuControllerTest, DecrementSelectionFromDisabledHotButton) {
  CreateMenu();
  AddButtonMenuItems(/*single_child=*/false);
  SelectByChar('f');
  ASSERT_EQ(4, pending_state_item()->GetCommand());

  const View* const buttons_view = menu_item()->GetSubmenu()->children()[4];
  ASSERT_NE(nullptr, buttons_view);
  GET_CHILD_BUTTON(button2, buttons_view, 1);
  GET_CHILD_BUTTON(button3, buttons_view, 2);
  IncrementSelection();
  IncrementSelection();
  ASSERT_EQ(button2, hot_button());

  button2->SetEnabled(false);
  DecrementSelection();
  EXPECT_EQ(button3, hot_button());
}

TEST_F(MenuControllerTest, MenuHostedTextfieldOwnerWidgetDestruction) {
  std::unique_ptr<Widget> active_owner =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* const owner_textfield =
      active_owner->SetContentsView(std::make_unique<Textfield>());
  active_owner->Show();
  owner_textfield->RequestFocus();
  ASSERT_TRUE(owner_textfield->HasFocus());
  ASSERT_EQ(owner_textfield,
            active_owner->GetInputMethod()->GetTextInputClient());

  CreateMenu({.show = false});
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const first_item = submenu->GetMenuItemAt(0);
  first_item->SetTitle(std::u16string());
  auto* const textfield =
      first_item->AddChildView(std::make_unique<Textfield>());
  textfield->GetViewAccessibility().SetName(u"Search");
  auto* const sibling_button = first_item->AddChildView(
      std::make_unique<LabelButton>(Button::PressedCallback(), u"Action"));
  sibling_button->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  menu_controller()->Run(active_owner.get(), /*button_controller=*/nullptr,
                         menu_item(), gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);

  // Focusing a Textfield inside an open MenuHost succeeds without activating
  // the MenuHost widget and attaches the Textfield to the owner's InputMethod.
  textfield->RequestFocus();
  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_FALSE(submenu->GetWidget()->IsActive());
  EXPECT_EQ(textfield,
            submenu->GetWidget()->GetInputMethod()->GetTextInputClient());
  EXPECT_EQ(textfield, active_owner->GetInputMethod()->GetTextInputClient());

  // Hiding the focused Textfield in an inactive MenuHost clears focus without
  // advancing FocusManager focus to sibling_button, and re-attaches the owner
  // widget's focused Textfield to the shared InputMethod.
  textfield->SetVisible(false);
  EXPECT_FALSE(textfield->HasFocus());
  EXPECT_FALSE(sibling_button->HasFocus());
  EXPECT_EQ(owner_textfield,
            active_owner->GetInputMethod()->GetTextInputClient());

  textfield->SetVisible(true);
  textfield->RequestFocus();
  ASSERT_TRUE(textfield->HasFocus());
  ASSERT_EQ(textfield, active_owner->GetInputMethod()->GetTextInputClient());

  // Destroying the owner widget while the menu-hosted textfield is focused
  // cleanly clears focus and exits the menu without UAF.
  active_owner.reset();
  EXPECT_FALSE(textfield->HasFocus());
}

TEST_F(MenuControllerTest, MenuHostedTextfieldYieldsToOwnerFocusChange) {
  std::unique_ptr<Widget> owner =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* const contents = owner->SetContentsView(std::make_unique<View>());
  auto* const owner_textfield =
      contents->AddChildView(std::make_unique<Textfield>());
  auto* const other_owner_textfield =
      contents->AddChildView(std::make_unique<Textfield>());
  owner->Show();
  owner_textfield->RequestFocus();
  ASSERT_TRUE(owner_textfield->HasFocus());

  CreateMenu({.show = false});
  auto* const textfield =
      menu_item()->GetSubmenu()->GetMenuItemAt(0)->AddChildView(
          std::make_unique<Textfield>());
  textfield->GetViewAccessibility().SetName(u"Search");
  menu_controller()->Run(owner.get(), /*button_controller=*/nullptr,
                         menu_item(), gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);
  ui::InputMethod* const input_method = owner->GetInputMethod();

  // Moving the owner's focus takes the shared InputMethod back from the menu
  // and commits the menu Textfield's composition.
  textfield->RequestFocus();
  ASSERT_EQ(textfield, input_method->GetTextInputClient());
  ui::CompositionText composition;
  composition.text = u"ni";
  textfield->SetCompositionText(composition);
  ASSERT_TRUE(textfield->HasCompositionText());
  other_owner_textfield->RequestFocus();
  EXPECT_FALSE(textfield->HasFocus());
  EXPECT_TRUE(other_owner_textfield->HasFocus());
  EXPECT_EQ(other_owner_textfield, input_method->GetTextInputClient());
  EXPECT_FALSE(textfield->HasCompositionText());
  EXPECT_EQ(u"ni", textfield->GetText());

  // Clearing the owner's focus leaves no menu client on the InputMethod.
  textfield->RequestFocus();
  ASSERT_EQ(textfield, input_method->GetTextInputClient());
  owner->GetFocusManager()->ClearFocus();
  EXPECT_FALSE(textfield->HasFocus());
  EXPECT_FALSE(input_method->GetTextInputClient());
}

namespace {

// Reports `point` as the cursor location while in scope, so a test that
// rebuilds menu rows does not depend on where the real pointer is.
class ScopedCursorScreenPoint : public display::ScreenBase {
 public:
  explicit ScopedCursorScreenPoint(const gfx::Point& point)
      : point_(point),
        previous_screen_(display::Screen::SetScreenInstance(nullptr)) {
    ProcessDisplayChanged(previous_screen_->GetPrimaryDisplay(),
                          /*is_primary=*/true);
    display::Screen::SetScreenInstance(this);
  }

  ScopedCursorScreenPoint(const ScopedCursorScreenPoint&) = delete;
  ScopedCursorScreenPoint& operator=(const ScopedCursorScreenPoint&) = delete;

  ~ScopedCursorScreenPoint() override {
    display::Screen::SetScreenInstance(nullptr);
    display::Screen::SetScreenInstance(previous_screen_);
  }

  // display::ScreenBase:
  gfx::Point GetCursorScreenPoint() override { return point_; }

 private:
  const gfx::Point point_;
  const raw_ptr<display::Screen> previous_screen_;
};

}  // namespace

// Replacing the rows around a focused menu-hosted Textfield, as a search field
// does on every query change, keeps the Textfield focused and attached to the
// InputMethod, so an IME composition survives. This holds even when the pointer
// rests over another row. Regression test for crbug.com/582788496.
TEST_F(MenuControllerTest, MenuHostedTextfieldKeepsFocusWhenSiblingRowsChange) {
  CreateMenu({.show = false});
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const first_item = submenu->GetMenuItemAt(0);
  MenuItemView* const third_item = submenu->GetMenuItemAt(2);
  Textfield* const textfield = AddTextfieldToMenuItem(first_item);
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);
  DispatchKey(ui::VKEY_DOWN);
  ASSERT_TRUE(textfield->HasFocus());
  ui::InputMethod* const input_method = textfield->GetInputMethod();
  ASSERT_EQ(textfield, input_method->GetTextInputClient());
  ui::CompositionText composition;
  composition.text = u"ni";
  textfield->SetCompositionText(composition);
  ASSERT_TRUE(textfield->HasCompositionText());

  menu_item()->RemoveMenuItem(submenu->GetMenuItemAt(1));
  menu_item()->AppendMenuItem(100, u"Result");
  {
    const ScopedCursorScreenPoint cursor(
        third_item->GetBoundsInScreen().CenterPoint());
    menu_item()->ChildrenChanged();
  }

  EXPECT_TRUE(textfield->HasFocus());
  EXPECT_TRUE(menu_controller()->HasFocusedTextfield());
  EXPECT_EQ(textfield, input_method->GetTextInputClient());
  EXPECT_TRUE(textfield->HasCompositionText());
  EXPECT_EQ(u"ni", textfield->GetText());
  EXPECT_EQ(first_item, pending_state_item());

  menu_controller()->Cancel(MenuController::ExitType::kAll);
}

// Moving the selection off a Textfield confirms its IME composition. The
// platform ends the IME session when the Textfield blurs. A composition left
// in it would still be there when focus returns, and the menu would leave keys
// such as Backspace to an IME that is no longer composing.
TEST_F(MenuControllerTest, MenuHostedTextfieldBlurConfirmsComposition) {
  CreateMenu({.show = false});
  SubmenuView* const submenu = menu_item()->GetSubmenu();
  MenuItemView* const second_item = submenu->GetMenuItemAt(1);
  Textfield* const textfield =
      AddTextfieldToMenuItem(submenu->GetMenuItemAt(0));
  menu_controller()->Run(owner(), /*button_controller=*/nullptr, menu_item(),
                         gfx::Rect(), MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kNone);
  textfield->RequestFocus();
  ASSERT_TRUE(textfield->HasFocus());
  ui::CompositionText composition;
  composition.text = u"x";
  textfield->SetCompositionText(composition);
  ASSERT_TRUE(textfield->HasCompositionText());

  const gfx::Point second_loc = second_item->bounds().CenterPoint();
  ProcessMouseMoved(submenu,
                    ui::MouseEvent(ui::EventType::kMouseMoved, second_loc,
                                   second_loc, ui::EventTimeForNow(), 0, 0));

  ASSERT_EQ(second_item, pending_state_item());
  EXPECT_FALSE(textfield->HasFocus());
  EXPECT_FALSE(textfield->HasCompositionText());
  EXPECT_EQ(u"x", textfield->GetText());

  menu_controller()->Cancel(MenuController::ExitType::kAll);
}

namespace {

class MultiDisplayTestScreen : public display::ScreenBase {
 public:
  MultiDisplayTestScreen(const display::Display& primary_display,
                         const display::Display& window_display,
                         gfx::NativeWindow target_window)
      : window_display_id_(window_display.id()),
        target_window_(target_window),
        previous_screen_(display::Screen::SetScreenInstance(nullptr)) {
    display::Screen::SetScreenInstance(this);
    ProcessDisplayChanged(primary_display, /*is_primary=*/true);
    ProcessDisplayChanged(window_display, /*is_primary=*/false);
  }

  MultiDisplayTestScreen(const MultiDisplayTestScreen&) = delete;
  MultiDisplayTestScreen& operator=(const MultiDisplayTestScreen&) = delete;

  ~MultiDisplayTestScreen() override {
    display::Screen::SetScreenInstance(nullptr);
    display::Screen::SetScreenInstance(previous_screen_);
  }

  display::Display GetDisplayNearestWindow(
      gfx::NativeWindow window) const override {
    if (window && window == target_window_) {
      display::Display display;
      if (GetDisplayWithDisplayId(window_display_id_, &display)) {
        return display;
      }
    }
    return GetPrimaryDisplay();
  }

 private:
  const int64_t window_display_id_;
  const gfx::NativeWindow target_window_;
  const raw_ptr<display::Screen> previous_screen_;
};

}  // namespace

// Regression test for crbug.com/331956476: When the owning widget is on a
// larger offset secondary display and global screen coordinates are not
// supported (e.g. Ozone/Wayland), UpdateInitialLocation() must query the
// display from the owning widget and normalize monitor_bounds to a (0, 0)
// origin so tall menus are not clamped to the smaller primary display or
// miscalculated against an offset work-area origin.
TEST_F(MenuControllerTest,
       UpdateInitialLocationUsesOwnerDisplayOnOffsetDisplays) {
  display::Display primary_display(/*id=*/1, gfx::Rect(0, 0, 2048, 1152));
  primary_display.set_work_area(gfx::Rect(0, 32, 2048, 1120));

  constexpr gfx::Point kSecondaryOrigins[] = {
      gfx::Point(2048, 0),
      gfx::Point(0, -1440),
  };

  for (const gfx::Point& secondary_origin : kSecondaryOrigins) {
    SCOPED_TRACE(secondary_origin.ToString());
    display::Display secondary_display(
        /*id=*/2, gfx::Rect(secondary_origin, gfx::Size(2560, 1440)));
    secondary_display.set_work_area(gfx::Rect(
        secondary_origin + gfx::Vector2d(0, 32), gfx::Size(2560, 1408)));

    CreateMenu({.show = false});
    constexpr gfx::Size kTallMenuSize(220, 1250);
    menu_item()->GetSubmenu()->GetScrollViewContainer()->SetPreferredSize(
        kTallMenuSize);

    {
      MultiDisplayTestScreen test_screen(primary_display, secondary_display,
                                         owner()->GetNativeWindow());
      const gfx::Rect anchor_bounds =
          ShouldIgnoreScreenBoundsForMenus()
              ? gfx::Rect(100, 85, 90, 28)
              : gfx::Rect(secondary_display.work_area().origin() +
                              gfx::Vector2d(100, 85),
                          gfx::Size(90, 28));

      menu_controller()->Run(
          owner(), /*button_controller=*/nullptr, menu_item(), anchor_bounds,
          MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone);

      const gfx::Rect expected_monitor_bounds =
          ShouldIgnoreScreenBoundsForMenus()
              ? gfx::Rect(gfx::Point(0, 0),
                          secondary_display.work_area().size())
              : secondary_display.work_area();
      EXPECT_EQ(expected_monitor_bounds, state_monitor_bounds());
      EXPECT_EQ(kTallMenuSize.height(),
                menu_item()->GetSubmenu()->GetScrollViewContainer()->height());

      ExitMenuRun();
    }
    DestroyMenuController();
  }
}

// Defers removed target destruction and clears refs during commit.
TEST_F(MenuControllerTest,
       SetSelectionDefersRemovedItemDestructionDuringCommit) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  MenuItemView* const sub_child = submenu_item->AppendMenuItem(11, u"SubChild");
  MenuItemView* const target_item = menu_item()->AppendMenuItem(12, u"Target");

  SetSelectionImmediately(sub_child);
  ASSERT_TRUE(submenu_item->SubmenuIsShowing());
  SetDropMenuItem(target_item, MenuDelegate::DropPosition::kOn);
  ASSERT_EQ(target_item, GetDropTarget());

  ViewTracker target_tracker(target_item);
  bool popup_end_fired = false;
  bool active_descendant_fired_after_removal = false;

  ScopedAXEventCallback active_descendant_guard(
      menu_item()->GetSubmenu(), ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([&] {
        if (popup_end_fired) {
          active_descendant_fired_after_removal = true;
        }
      }),
      /*once=*/false);

  ScopedAXEventCallback popup_end_guard(
      submenu_item->GetSubmenu(), ax::mojom::Event::kMenuPopupEnd,
      base::BindLambdaForTesting([&] {
        popup_end_fired = true;
        menu_item()->RemoveMenuItem(target_item);
        menu_item()->ChildrenChanged();
        // Alive until unwind, but controller refs are cleared.
        EXPECT_NE(nullptr, target_tracker.view());
        EXPECT_EQ(nullptr, GetDropTarget());
      }));

  SetSelectionImmediately(target_item);

  EXPECT_TRUE(popup_end_fired);
  EXPECT_FALSE(active_descendant_fired_after_removal);
  EXPECT_EQ(nullptr, target_tracker.view());
  EXPECT_EQ(nullptr, GetDropTarget());
  EXPECT_NE(nullptr, menu_controller());
  EXPECT_EQ(menu_item(), pending_state_item());
}

// Defers removed `new_path` submenu during `CloseMenu()` and aborts open.
TEST_F(MenuControllerTest,
       CommitPendingSelectionDefersRemovedNewPathSubmenuDuringClose) {
  CreateMenu();
  MenuItemView* const submenu1 = menu_item()->AppendSubMenu(10, u"Submenu1");
  MenuItemView* const sub1_child = submenu1->AppendMenuItem(11, u"Sub1Child");
  MenuItemView* const submenu2 = menu_item()->AppendSubMenu(20, u"Submenu2");
  MenuItemView* const sub2_child = submenu2->AppendMenuItem(21, u"Sub2Child");

  SetSelectionImmediately(sub1_child);
  ASSERT_TRUE(submenu1->SubmenuIsShowing());

  ViewTracker submenu2_tracker(submenu2);
  ViewTracker sub2_child_tracker(sub2_child);
  bool popup_end_fired = false;

  ScopedAXEventCallback popup_end_guard(
      submenu1->GetSubmenu(), ax::mojom::Event::kMenuPopupEnd,
      base::BindLambdaForTesting([&] {
        popup_end_fired = true;
        menu_item()->RemoveMenuItem(submenu2);
        menu_item()->ChildrenChanged();
        EXPECT_NE(nullptr, submenu2_tracker.view());
        EXPECT_NE(nullptr, sub2_child_tracker.view());
      }));

  SetSelectionImmediately(sub2_child);

  EXPECT_TRUE(popup_end_fired);
  EXPECT_EQ(nullptr, submenu2_tracker.view());
  EXPECT_EQ(nullptr, sub2_child_tracker.view());
  EXPECT_NE(nullptr, menu_controller());
  EXPECT_EQ(menu_item(), pending_state_item());
}

// Skips active descendant update if controller is destroyed during commit.
TEST_F(MenuControllerTest,
       SetSelectionSkipsActiveDescendantWhenControllerDestroyedDuringCommit) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  MenuItemView* const sub_child = submenu_item->AppendMenuItem(11, u"SubChild");
  MenuItemView* const target_item = menu_item()->AppendMenuItem(12, u"Target");

  SetSelectionImmediately(sub_child);
  ASSERT_TRUE(submenu_item->SubmenuIsShowing());

  bool popup_end_fired = false;
  bool active_descendant_fired_after_destroy = false;

  ScopedAXEventCallback active_descendant_guard(
      menu_item()->GetSubmenu(), ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([&] {
        if (popup_end_fired) {
          active_descendant_fired_after_destroy = true;
        }
      }),
      /*once=*/false);

  ScopedAXEventCallback popup_end_guard(submenu_item->GetSubmenu(),
                                        ax::mojom::Event::kMenuPopupEnd,
                                        base::BindLambdaForTesting([&] {
                                          popup_end_fired = true;
                                          DestroyMenuController();
                                        }));

  SetSelectionImmediately(target_item);

  EXPECT_TRUE(popup_end_fired);
  EXPECT_FALSE(active_descendant_fired_after_destroy);
  EXPECT_EQ(nullptr, menu_controller());
}

// Clears stacked `hot_button` when its item is removed during a nested run.
TEST_F(MenuControllerTest, RemovingItemClearsNestedHotButtonReference) {
  CreateMenu();
  MenuItemView* const hosting_item = AddButtonMenuItems(/*single_child=*/true);
  Button* const button = Button::AsButton(hosting_item->children().front());
  ASSERT_NE(nullptr, button);
  SetHotTrackedButton(button);
  ASSERT_EQ(button, hot_button());

  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  auto nested_menu_delegate = std::make_unique<test::TestMenuDelegate>();
  auto nested_root = std::make_unique<MenuItemView>(nested_menu_delegate.get());
  nested_root->SetController(menu_controller());
  nested_root->AppendMenuItem(100, u"Nested");
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  menu_controller()->Run(owner(), nullptr, nested_root.get(), {},
                         MenuAnchorPosition::kTopLeft);
  ASSERT_EQ(nullptr, hot_button());

  menu_item()->RemoveMenuItem(hosting_item);
  menu_item()->ChildrenChanged();

  menu_controller()->Cancel(MenuController::ExitType::kOutermost);
  EXPECT_EQ(nullptr, hot_button());
}

// Guards controller/runner during `ChildrenChanged()` ->
// `UpdateSubmenuSelection()`.
TEST_F(MenuControllerTest,
       ChildrenChangedDefersRunnerDestructionDuringUpdateSubmenuSelection) {
  test::TestMenuDelegate delegate;
  auto root = std::make_unique<MenuItemView>(&delegate);
  MenuItemView* const root_ptr = root.get();
  MenuItemView* const extra = root_ptr->AppendMenuItem(1, u"Extra");
  root_ptr->AppendMenuItem(2, u"Item");

  auto runner = std::make_unique<MenuRunner>(std::move(root), /*run_types=*/0);
  runner->RunMenuAt(owner(), /*button_controller=*/nullptr, {},
                    MenuAnchorPosition::kTopLeft,
                    ui::mojom::MenuSourceType::kNone);
  ASSERT_TRUE(runner->IsRunning());

  // Put cursor over row 0 so removing `extra` moves `Item` under it.
  event_generator()->MoveMouseTo(extra->GetBoundsInScreen().CenterPoint());

  ViewTracker root_tracker(root_ptr);
  ViewTracker extra_tracker(extra);
  bool active_descendant_fired = false;

  ScopedAXEventCallback active_descendant_guard(
      root_ptr->GetSubmenu(), ax::mojom::Event::kActiveDescendantChanged,
      base::BindLambdaForTesting([&] {
        active_descendant_fired = true;
        runner.reset();
        EXPECT_NE(nullptr, root_tracker.view());
        EXPECT_NE(nullptr, extra_tracker.view());
      }));

  root_ptr->RemoveMenuItem(extra);
  root_ptr->ChildrenChanged();

  EXPECT_TRUE(active_descendant_fired);
  EXPECT_EQ(nullptr, root_tracker.view());
  EXPECT_EQ(nullptr, extra_tracker.view());
  EXPECT_EQ(nullptr, MenuController::GetActiveInstance());
}

// Aborts `SetSelection()` before storing a target item removed mid-selection.
TEST_F(MenuControllerTest, SetSelectionDoesNotStoreRemovedTargetItem) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  MenuItemView* const sub_child = submenu_item->AppendMenuItem(11, u"SubChild");
  MenuItemView* const target_item = menu_item()->AppendMenuItem(12, u"Target");

  SetSelectionImmediately(sub_child);
  ASSERT_TRUE(submenu_item->SubmenuIsShowing());

  ViewTracker target_tracker(target_item);
  bool selection_fired = false;

  ScopedAXEventCallback selection_guard(
      target_item, ax::mojom::Event::kSelection,
      base::BindLambdaForTesting([&] {
        selection_fired = true;
        menu_item()->RemoveMenuItem(target_item);
        menu_item()->ChildrenChanged();
        EXPECT_NE(nullptr, target_tracker.view());
      }));

  SetSelectionImmediately(target_item);

  EXPECT_TRUE(selection_fired);
  EXPECT_EQ(nullptr, target_tracker.view());
  EXPECT_EQ(menu_item(), pending_state_item());
}

// Clears stacked `EmptyMenuMenuItem` selection when its submenu is removed.
TEST_F(MenuControllerTest,
       RemovingSubmenuClearsSelectedEmptyMenuMenuItemInMenuStack) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  submenu_item->CreateSubmenu();
  menu_controller()->SelectItemAndOpenSubmenu(submenu_item);
  ASSERT_TRUE(submenu_item->SubmenuIsShowing());
  auto* const empty_item = AsViewClass<EmptyMenuMenuItem>(
      submenu_item->GetSubmenu()->children().front());
  ASSERT_NE(nullptr, empty_item);
  SetSelectionImmediately(empty_item);
  ASSERT_EQ(empty_item, pending_state_item());

  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  auto nested_menu_delegate = std::make_unique<test::TestMenuDelegate>();
  auto nested_root = std::make_unique<MenuItemView>(nested_menu_delegate.get());
  nested_root->SetController(menu_controller());
  nested_root->AppendMenuItem(100, u"Nested");
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  menu_controller()->Run(owner(), nullptr, nested_root.get(), {},
                         MenuAnchorPosition::kTopLeft);

  ViewTracker empty_tracker(empty_item);
  menu_item()->RemoveMenuItem(submenu_item);
  menu_item()->ChildrenChanged();
  EXPECT_EQ(nullptr, empty_tracker.view());

  menu_controller()->Cancel(MenuController::ExitType::kOutermost);
  EXPECT_EQ(nullptr, pending_state_item());
}

// Clears stacked selection for items pending in a removed submenu's
// `removed_items_`.
TEST_F(MenuControllerTest,
       RemovingSubmenuClearsStackedSelectionInRemovedItems) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  MenuItemView* const sub_child = submenu_item->AppendMenuItem(11, u"SubChild");
  SetSelectionImmediately(sub_child);

  auto nested_delegate = std::make_unique<TestMenuControllerDelegate>();
  auto nested_menu_delegate = std::make_unique<test::TestMenuDelegate>();
  auto nested_root = std::make_unique<MenuItemView>(nested_menu_delegate.get());
  nested_root->SetController(menu_controller());
  nested_root->AppendMenuItem(100, u"Nested");
  menu_controller()->AddNestedDelegate(nested_delegate.get());
  menu_controller()->Run(owner(), nullptr, nested_root.get(), {},
                         MenuAnchorPosition::kTopLeft);

  ViewTracker sub_child_tracker(sub_child);
  submenu_item->RemoveMenuItem(sub_child);
  menu_item()->RemoveMenuItem(submenu_item);
  menu_item()->ChildrenChanged();
  EXPECT_EQ(nullptr, sub_child_tracker.view());

  menu_controller()->Cancel(MenuController::ExitType::kOutermost);
  EXPECT_EQ(nullptr, pending_state_item());
}

// Flushes `removed_items_` even when the controller is destroyed during
// `ChildrenChanged()`.
TEST_F(MenuControllerTest,
       ChildrenChangedFlushesRemovedItemsWhenControllerDestroyed) {
  CreateMenu();
  MenuItemView* const submenu_item = menu_item()->AppendSubMenu(10, u"Submenu");
  MenuItemView* const sub_child = submenu_item->AppendMenuItem(11, u"SubChild");
  MenuItemView* const extra = menu_item()->AppendMenuItem(12, u"Extra");
  SetSelectionImmediately(sub_child);
  ASSERT_TRUE(submenu_item->SubmenuIsShowing());

  ViewTracker extra_tracker(extra);
  bool popup_end_fired = false;

  ScopedAXEventCallback popup_end_guard(submenu_item->GetSubmenu(),
                                        ax::mojom::Event::kMenuPopupEnd,
                                        base::BindLambdaForTesting([&] {
                                          popup_end_fired = true;
                                          DestroyMenuController();
                                        }));

  menu_item()->RemoveMenuItem(extra);
  menu_item()->ChildrenChanged();

  EXPECT_TRUE(popup_end_fired);
  EXPECT_EQ(nullptr, menu_controller());
  EXPECT_EQ(nullptr, extra_tracker.view());
}

// Does not overwrite `pending_state_.item` when `SetSelected()` re-entrantly
// selects another still-attached item.
TEST_F(MenuControllerTest, SetSelectionDoesNotOverwriteReentrantSelection) {
  CreateMenu();
  MenuItemView* const first = menu_item()->AppendMenuItem(10, u"First");
  MenuItemView* const second = menu_item()->AppendMenuItem(11, u"Second");
  MenuItemView* const third = menu_item()->AppendMenuItem(12, u"Third");
  SetSelectionImmediately(first);

  bool selection_fired = false;
  ScopedAXEventCallback selection_guard(second, ax::mojom::Event::kSelection,
                                        base::BindLambdaForTesting([&] {
                                          selection_fired = true;
                                          SetSelectionImmediately(third);
                                        }));

  SetSelectionImmediately(second);

  EXPECT_TRUE(selection_fired);
  EXPECT_EQ(third, pending_state_item());
}

namespace {

class RecordingMenuDelegate : public test::TestMenuDelegate {
 public:
  using test::TestMenuDelegate::ExecuteCommand;

  void ExecuteCommand(int id, int mouse_event_flags) override {
    execute_command_event_time =
        ui::ScopedTime::GetCurrent(ui::kInputEventTime);
    MenuDelegate::ExecuteCommand(id, mouse_event_flags);
  }

  void OnMenuClosed(MenuItemView* menu) override {
    on_menu_closed_event_time = ui::ScopedTime::GetCurrent(ui::kInputEventTime);
    TestMenuDelegate::OnMenuClosed(menu);
  }

  base::TimeTicks execute_command_event_time;
  base::TimeTicks on_menu_closed_event_time;
};

}  // namespace

class MenuControllerInputEventTimeTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    owner_ = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
    owner_->Show();
    MenuController::TurnOffMenuSelectionHoldForTest();
    root_ = std::make_unique<MenuItemView>(&delegate_);
    item1_ = root_->AppendMenuItem(1, u"&One");
    root_->AppendMenuItem(2, u"&Two");
  }

  void TearDown() override {
    item1_ = nullptr;
    runner_.reset();
    root_.reset();
    owner_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  void RunMenu() {
    runner_ = std::make_unique<MenuRunner>(std::move(root_),
                                           MenuRunner::HAS_MNEMONICS);
    runner_->RunMenuAt(owner_.get(), /*button_controller=*/nullptr, gfx::Rect(),
                       MenuAnchorPosition::kTopLeft,
                       ui::mojom::MenuSourceType::kNone);
    ASSERT_TRUE(runner_->IsRunning());
  }

  MenuController* controller() { return MenuController::GetActiveInstance(); }
  SubmenuView* submenu() { return item1_->GetParentMenuItem()->GetSubmenu(); }

  void PressKey(ui::KeyboardCode key_code, base::TimeTicks time_stamp) {
    ui::KeyEvent key_event(ui::EventType::kKeyPressed, key_code, ui::EF_NONE,
                           time_stamp);
    controller()->OnWillDispatchKeyEvent(&key_event);
  }

  void ExpectExecutedWithTime(base::TimeTicks expected) {
    views::test::WaitForMenuClosureAnimation();
    EXPECT_FALSE(runner_->IsRunning());
    EXPECT_EQ(1, delegate_.execute_command_id());
    EXPECT_EQ(expected, delegate_.execute_command_event_time);
    EXPECT_TRUE(ui::ScopedTime::GetCurrent(ui::kInputEventTime).is_null());
  }

  const base::TimeTicks event_time_ =
      base::TimeTicks::Now() - base::Milliseconds(25);
  std::unique_ptr<Widget> owner_;
  RecordingMenuDelegate delegate_;
  std::unique_ptr<MenuItemView> root_;
  raw_ptr<MenuItemView> item1_ = nullptr;
  std::unique_ptr<MenuRunner> runner_;
#if BUILDFLAG(IS_MAC)
  // test::WaitForMenuClosureAnimation() only completes the closure when
  // animations are disabled.
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations_;
#endif
};

TEST_F(MenuControllerInputEventTimeTest, MouseRelease) {
  RunMenu();
  const gfx::Point center = item1_->bounds().CenterPoint();
  View* const source = submenu();
  View* const root_view = source->GetWidget()->GetRootView();
  const ui::MouseEvent press(ui::EventType::kMousePressed, center, center,
                             event_time_ - base::Milliseconds(10),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  controller()->OnMousePressed(submenu(),
                               ui::MouseEvent(press, source, root_view));
  const ui::MouseEvent release(ui::EventType::kMouseReleased, center, center,
                               event_time_, ui::EF_LEFT_MOUSE_BUTTON,
                               ui::EF_LEFT_MOUSE_BUTTON);
  controller()->OnMouseReleased(submenu(),
                                ui::MouseEvent(release, source, root_view));
  ExpectExecutedWithTime(event_time_);
}

TEST_F(MenuControllerInputEventTimeTest, GestureTap) {
  RunMenu();
  const gfx::Point center = item1_->bounds().CenterPoint();
  View* const source = submenu();
  const ui::GestureEvent tap(
      center.x(), center.y(), /*flags=*/0, event_time_,
      ui::GestureEventDetails(ui::EventType::kGestureTap));
  ui::GestureEvent converted(tap, source, source->GetWidget()->GetRootView());
  controller()->OnGestureEvent(submenu(), &converted);
  ExpectExecutedWithTime(event_time_);
}

TEST_F(MenuControllerInputEventTimeTest, KeyReturn) {
  RunMenu();
  PressKey(ui::VKEY_DOWN, event_time_ - base::Milliseconds(10));
  PressKey(ui::VKEY_RETURN, event_time_);
  ExpectExecutedWithTime(event_time_);
}

TEST_F(MenuControllerInputEventTimeTest, KeyMnemonic) {
  if (MenuConfig::instance().all_menus_use_prefix_selection) {
    GTEST_SKIP();
  }
  RunMenu();
  ui::KeyEvent mnemonic = ui::KeyEvent::FromCharacter(
      'o', ui::VKEY_UNKNOWN, ui::DomCode::NONE, ui::EF_NONE, event_time_);
  controller()->OnWillDispatchKeyEvent(&mnemonic);
  ExpectExecutedWithTime(event_time_);
}

TEST_F(MenuControllerInputEventTimeTest, KeyEscapeCancelClearsEventTime) {
  RunMenu();
  PressKey(ui::VKEY_ESCAPE, event_time_);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(runner_->IsRunning());
  EXPECT_EQ(test::TestMenuDelegate::kInvalidExecuteCommandId,
            delegate_.execute_command_id());
  EXPECT_EQ(1, delegate_.on_menu_closed_called());
  EXPECT_EQ(base::TimeTicks(), delegate_.on_menu_closed_event_time);
  EXPECT_TRUE(ui::ScopedTime::GetCurrent(ui::kInputEventTime).is_null());
}

TEST_F(MenuControllerInputEventTimeTest, HotTrackedButtonKeyReturn) {
  item1_->SetTitle({});
  base::TimeTicks button_event_time;
  base::TimeTicks button_scoped_time;
  Button* const button = item1_->AddChildView(std::make_unique<LabelButton>(
      base::BindLambdaForTesting([&](const ui::Event& event) {
        button_event_time = event.time_stamp();
        button_scoped_time = ui::ScopedTime::GetCurrent(ui::kInputEventTime);
      }),
      u"Action"));
  button->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  RunMenu();
  PressKey(ui::VKEY_DOWN, event_time_ - base::Milliseconds(10));
  ASSERT_TRUE(button->IsHotTracked());
  PressKey(ui::VKEY_RETURN, event_time_);
  EXPECT_EQ(event_time_, button_event_time);
  EXPECT_EQ(event_time_, button_scoped_time);
  EXPECT_TRUE(ui::ScopedTime::GetCurrent(ui::kInputEventTime).is_null());
}

}  // namespace views
