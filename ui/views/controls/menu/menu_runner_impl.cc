// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/menu_runner_impl.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_delegate.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_WIN)
#include "ui/events/win/system_event_state_lookup.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/base/ui_base_features.h"
#include "ui/events/event_constants.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/ozone/public/platform_menu_utils.h"
#endif

namespace views {

namespace {

// This should be called after the menu has closed, to fire a focus event on
// the previously focused node in the parent widget, if one exists.
void FireFocusAfterMenuClose(base::WeakPtr<Widget> widget) {
  if (widget) {
    FocusManager* focus_manager = widget->GetFocusManager();
    if (focus_manager && focus_manager->GetFocusedView()) {
      focus_manager->GetFocusedView()
          ->GetViewAccessibility()
          .FireFocusAfterMenuClose();
    }
  }
}

#if BUILDFLAG(IS_OZONE)
bool IsAltPressed() {
  if (const auto* const platorm_menu_utils =
          ui::OzonePlatform::GetInstance()->GetPlatformMenuUtils()) {
    return (platorm_menu_utils->GetCurrentKeyModifiers() & ui::EF_ALT_DOWN) !=
           0;
  }
  return false;
}
#endif  // BUILDFLAG(IS_OZONE)

}  // namespace

namespace internal {

#if !BUILDFLAG(IS_MAC)
MenuRunnerImplInterface* MenuRunnerImplInterface::Create(
    ui::MenuModel* menu_model,
    int32_t run_types,
    base::RepeatingClosure on_menu_closed_callback) {
  return MenuRunnerImpl::Create(menu_model, std::move(on_menu_closed_callback));
}
#endif

class MenuRunnerImpl::ScopedDeletionGuard {
 public:
  explicit ScopedDeletionGuard(MenuRunnerImpl* runner) : runner_(runner) {
    CHECK(runner_);
    ++runner_->stack_depth_;
  }
  ScopedDeletionGuard(const ScopedDeletionGuard&) = delete;
  ScopedDeletionGuard& operator=(const ScopedDeletionGuard&) = delete;
  ~ScopedDeletionGuard() {
    MenuRunnerImpl* runner = runner_;
    runner_ = nullptr;
    CHECK_GT(runner->stack_depth_, 0);
    --runner->stack_depth_;
    if (runner->stack_depth_ == 0) {
      runner->MaybeDeleteSelf();
    }
  }

 private:
  raw_ptr<MenuRunnerImpl> runner_;
};

// static
MenuRunnerImpl* MenuRunnerImpl::Create(
    std::unique_ptr<MenuItemView> menu,
    std::unique_ptr<MenuDelegate> owned_delegate) {
  return new MenuRunnerImpl(std::move(menu), std::move(owned_delegate));
}

// static
MenuRunnerImpl* MenuRunnerImpl::Create(
    ui::MenuModel* menu_model,
    base::RepeatingClosure on_menu_closed_callback) {
  auto adapter = std::make_unique<MenuModelAdapter>(
      menu_model, std::move(on_menu_closed_callback));
  std::unique_ptr<MenuItemView> menu = adapter->CreateMenu();
  return new MenuRunnerImpl(std::move(menu), std::move(adapter));
}

bool MenuRunnerImpl::IsRunning() const {
  return running_;
}

void MenuRunnerImpl::Release() {
  if (lifetime_state_ != LifetimeState::kActive) {
    return;
  }
  ScopedDeletionGuard guard(this);
  lifetime_state_ = LifetimeState::kReleased;

  // Swap in a different delegate. That way we know the original MenuDelegate
  // won't be notified later on (when it's likely already been deleted).
  CHECK(!empty_delegate_);
  empty_delegate_ = std::make_unique<MenuDelegate>();
  menu_->set_delegate(empty_delegate_.get());
  for (MenuItemView* sibling_menu : sibling_menus_) {
    sibling_menu->set_delegate(empty_delegate_.get());
  }
  if (owned_delegate_) {
    owned_delegate_->OnMenuReleased();
  }

  if (running_) {
    // The menu is currently running, we can't delete it immediately.
    // Instead cancel the menu, and delete ourselves once the menu is closed
    // and all active stack frames have unwound.
    if (controller_) {
      // Release is invoked when MenuRunner is destroyed. Assume this is
      // happening because the object referencing the menu has been destroyed
      // and the menu button is no longer valid.
      controller_->Cancel(MenuController::ExitType::kDestroyed);
    } else {
      // The `MenuController` may have been destroyed out of order.
      running_ = false;
    }
  }
}

void MenuRunnerImpl::RunMenuAt(
    Widget* parent,
    MenuButtonController* button_controller,
    const gfx::Rect& bounds,
    MenuAnchorPosition anchor,
    ui::mojom::MenuSourceType source_type,
    int32_t run_types,
    gfx::NativeView native_view_for_gestures,
    std::optional<gfx::RoundedCornersF> corners,
    std::optional<std::string> show_menu_host_duration_histogram) {
  CHECK_EQ(lifetime_state_, LifetimeState::kActive);
  ScopedDeletionGuard guard(this);
  closing_event_time_ = base::TimeTicks();
  if (running_) {
    if (controller_ && controller_->IsDismissAnimationRunning()) {
      controller_->Cancel(MenuController::ExitType::kAll);
      if (lifetime_state_ != LifetimeState::kActive || running_) {
        return;
      }
    } else {
      // Ignore requests to show the menu while it's already showing.
      // MenuItemView doesn't handle this very well (meaning it crashes).
      return;
    }
  }

  MenuController* controller = nullptr;
  if (run_types & MenuRunner::IS_NESTED) {
    controller = parent ? MenuController::GetForOwnerWidget(parent) : nullptr;
  }

  if (controller) {
    controller->SetMenuRoundedCorners(corners);
    if (controller->for_drop()) {
      controller->Cancel(MenuController::ExitType::kAll);
      controller = nullptr;
    } else {
      controller->AddNestedDelegate(this);
    }
  } else if (MenuController::GetActiveInstance()) {
    const bool was_dismiss_animation_running =
        MenuController::GetActiveInstance()->IsDismissAnimationRunning();
    // There's some other menu open and we're not nested. Cancel the menu.
    MenuController::CancelAllActive();
    if ((run_types & MenuRunner::FOR_DROP) == 0 &&
        !was_dismiss_animation_running) {
      // Avoid opening another non-drop menu while another active menu is
      // being canceled, unless it was already playing its dismiss animation.
      return;
    }
    // Drop menus (or menus replacing a fading-out menu) are allowed to create a
    // new MenuController immediately.
    controller = nullptr;
  }

  if (lifetime_state_ != LifetimeState::kActive || running_) {
    return;
  }

  running_ = true;
  for_drop_ = (run_types & MenuRunner::FOR_DROP) != 0;
  bool has_mnemonics = (run_types & MenuRunner::HAS_MNEMONICS) != 0;
  owns_controller_ = false;
  if (!controller) {
    // No menus are showing, show one.
    controller = new MenuController(for_drop_, this);
    owns_controller_ = true;
    controller->SetMenuRoundedCorners(corners);
  }
  CHECK((run_types & MenuRunner::COMBOBOX) == 0 ||
            (run_types & MenuRunner::EDITABLE_COMBOBOX) == 0,
        base::NotFatalUntil::M163);
  using ComboboxType = MenuController::ComboboxType;
  if (run_types & MenuRunner::COMBOBOX) {
    controller->set_combobox_type(ComboboxType::kReadonly);
  } else if (run_types & MenuRunner::EDITABLE_COMBOBOX) {
    controller->set_combobox_type(ComboboxType::kEditable);
  } else {
    controller->set_combobox_type(ComboboxType::kNone);
  }
  controller->set_send_gesture_events_to_owner(
      (run_types & MenuRunner::SEND_GESTURE_EVENTS_TO_OWNER) != 0);
  controller->set_use_ash_system_ui_layout(
      (run_types & MenuRunner::USE_ASH_SYS_UI_LAYOUT) != 0);
  controller_ = controller->AsWeakPtr();
  menu_->SetController(controller_.get());
  if (source_type == ui::mojom::MenuSourceType::kNone &&
      (run_types & MenuRunner::INVOKED_FROM_KEYBOARD)) {
    source_type = ui::mojom::MenuSourceType::kKeyboard;
  }
  menu_->PrepareForRun(
      has_mnemonics, !for_drop_ && ShouldShowMnemonics(run_types, source_type));
  if (show_menu_host_duration_histogram.has_value() &&
      !show_menu_host_duration_histogram.value().empty()) {
    controller->SetShowMenuHostDurationHistogram(
        std::move(show_menu_host_duration_histogram));
  }

  MenuController::MenuType menu_type = MenuController::MenuType::kNormal;
  if ((run_types & MenuRunner::MENU_ITEM_CONTEXT_MENU) != 0) {
    menu_type = MenuController::MenuType::kMenuItemContextMenu;
  } else if ((run_types & MenuRunner::CONTEXT_MENU) != 0) {
    menu_type = MenuController::MenuType::kContextMenu;
  }

  controller->Run(parent, button_controller, menu_.get(), bounds, anchor,
                  source_type, menu_type,
                  (run_types & MenuRunner::NESTED_DRAG) != 0,
                  native_view_for_gestures);
}

void MenuRunnerImpl::Cancel() {
  ScopedDeletionGuard guard(this);
  if (running_) {
    controller_->Cancel(MenuController::ExitType::kAll);
  }
}

base::TimeTicks MenuRunnerImpl::GetClosingEventTime() const {
  return closing_event_time_;
}

void MenuRunnerImpl::OnMenuClosed(NotifyType type,
                                  MenuItemView* menu,
                                  int mouse_event_flags) {
  ScopedDeletionGuard guard(this);
  base::WeakPtr<Widget> parent_widget;
  if (controller_) {
    closing_event_time_ = controller_->closing_event_time();
    // Get a pointer to the parent widget before destroying the menu.
    if (controller_->owner()) {
      parent_widget = controller_->owner()->GetWeakPtr();
    }
  }

  menu_->SetController(nullptr);
  for (MenuItemView* sibling_menu : sibling_menus_) {
    sibling_menu->SetController(nullptr);
  }

  if (owns_controller_ && controller_) {
    // We created the controller and need to delete it.
    controller_->Destroy();
    owns_controller_ = false;
  }
  // Make sure all the windows we created to show the menus have been
  // destroyed.
  menu_->DestroyAllMenuHosts();

  if (lifetime_state_ != LifetimeState::kActive) {
    FireFocusAfterMenuClose(parent_widget);
    running_ = false;
    return;
  }
  running_ = false;
  if (menu_->GetDelegate()) {
    if (menu && !for_drop_) {
      // Do not execute the menu that was dragged/dropped.
      menu_->GetDelegate()->ExecuteCommand(menu->GetCommand(),
                                           mouse_event_flags);
    }
    // Only notify the delegate if it did not release `this`.
    if (lifetime_state_ == LifetimeState::kActive && type == NOTIFY_DELEGATE) {
      menu_->GetDelegate()->OnMenuClosed(menu);
    }
  }
  FireFocusAfterMenuClose(parent_widget);
}

void MenuRunnerImpl::SiblingMenuCreated(MenuItemView* menu) {
  if (menu != menu_.get() && sibling_menus_.count(menu) == 0) {
    sibling_menus_.insert(menu);
  }
}

MenuRunnerImpl::MenuRunnerImpl(std::unique_ptr<MenuItemView> menu,
                               std::unique_ptr<MenuDelegate> owned_delegate)
    : owned_delegate_(std::move(owned_delegate)), menu_(std::move(menu)) {
  CHECK(menu_);
  CHECK(!owned_delegate_ || menu_->GetDelegate() == owned_delegate_.get());
}

MenuRunnerImpl::~MenuRunnerImpl() {
  CHECK_EQ(stack_depth_, 0);
  for (MenuItemView* sibling_menu : sibling_menus_) {
    delete sibling_menu;
  }
}

void MenuRunnerImpl::MaybeDeleteSelf() {
  if (lifetime_state_ != LifetimeState::kReleased || running_ ||
      stack_depth_ > 0) {
    return;
  }

  if (controller_ && controller_->IsStackActive()) {
    lifetime_state_ = LifetimeState::kDeferredToController;
    // Transfer ownership to controller.
    controller_->DeferMenuRunnerDestruction(base::WrapUnique(this));
    return;
  }

  delete this;
}

bool MenuRunnerImpl::ShouldShowMnemonics(
    int32_t run_types,
    ui::mojom::MenuSourceType source_type) {
  bool show_mnemonics = run_types & MenuRunner::SHOULD_SHOW_MNEMONICS;
  // Show mnemonics if the menu was opened from the keyboard (e.g. Shift+F10 or
  // the Menu key for a context menu).
  show_mnemonics |= source_type == ui::mojom::MenuSourceType::kKeyboard;
  // Show mnemonics if the button has focus or alt is pressed.
#if BUILDFLAG(IS_WIN)
  show_mnemonics |= ui::win::IsAltPressed();
#elif BUILDFLAG(IS_OZONE)
  show_mnemonics |= IsAltPressed();
#elif BUILDFLAG(IS_MAC)
  show_mnemonics = false;
#endif
  return show_mnemonics;
}

}  // namespace internal
}  // namespace views
