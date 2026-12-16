// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_CONTROLS_MENU_MENU_RUNNER_IMPL_H_
#define UI_VIEWS_CONTROLS_MENU_MENU_RUNNER_IMPL_H_

#include <stdint.h>

#include <memory>
#include <set>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/views/controls/menu/menu_controller_delegate.h"
#include "ui/views/controls/menu/menu_runner_impl_interface.h"
#include "ui/views/views_export.h"

namespace gfx {
class RoundedCornersF;
}  // namespace gfx

namespace views {

class MenuController;
class MenuDelegate;
class MenuItemView;

namespace internal {

// A menu runner implementation that uses views::MenuItemView to show a menu.
class VIEWS_EXPORT MenuRunnerImpl : public MenuRunnerImplInterface,
                                    public MenuControllerDelegate {
 public:
  explicit MenuRunnerImpl(std::unique_ptr<MenuItemView> menu);
  MenuRunnerImpl(std::unique_ptr<MenuItemView> menu,
                 std::unique_ptr<MenuDelegate> owned_delegate);

  MenuRunnerImpl(const MenuRunnerImpl&) = delete;
  MenuRunnerImpl& operator=(const MenuRunnerImpl&) = delete;

  bool IsRunning() const override;
  void Release() override;
  using MenuRunnerImplInterface::RunMenuAt;
  void RunMenuAt(
      Widget* parent,
      MenuButtonController* button_controller,
      const gfx::Rect& bounds,
      MenuAnchorPosition anchor,
      ui::mojom::MenuSourceType source_type,
      int32_t run_types,
      gfx::NativeView native_view_for_gestures,
      std::optional<gfx::RoundedCornersF> corners,
      std::optional<std::string> show_menu_host_duration_histogram) override;
  void Cancel() override;
  base::TimeTicks GetClosingEventTime() const override;

  // Transfers ownership of `delegate` to `this`, so that it is destroyed
  // together with `this`. Used by MenuRunnerImplAdapter to keep the
  // MenuModelAdapter that built `menu_` alive for as long as `menu_`, since
  // Release() may defer the destruction of `this` (and thus of `menu_`) while
  // the delegate is still in use further up the call stack.
  void TakeOwnershipOfDelegate(std::unique_ptr<MenuDelegate> delegate);

  // MenuControllerDelegate:
  void OnMenuClosed(NotifyType type,
                    MenuItemView* menu,
                    int mouse_event_flags) override;
  void SiblingMenuCreated(MenuItemView* menu) override;

 private:
  friend std::default_delete<MenuRunnerImpl>;

  // RAII helper that tracks active call stack frames on `MenuRunnerImpl` to
  // defer deletion until all active frames unwind.
  class ScopedDeletionGuard;

  enum class LifetimeState {
    // Active and owned by the caller (typically `MenuRunner`).
    kActive,
    // `Release()` has been invoked; pending destruction once the menu is no
    // longer running and all active `MenuRunnerImpl` stack frames unwind.
    kReleased,
    // Ownership has been transferred to `MenuController` via
    // `DeferMenuRunnerDestruction()`.
    kDeferredToController,
  };

  ~MenuRunnerImpl() override;

  // Destroys `this` (or transfers ownership to `controller_` if its stack is
  // active) once released, not running, and no `MenuRunnerImpl` stack frames
  // are active.
  void MaybeDeleteSelf();

  // Returns true if mnemonics should be shown in the menu.
  bool ShouldShowMnemonics(int32_t run_types,
                           ui::mojom::MenuSourceType source_type);

  // Delegate owned by `this`, if any. Declared before `menu_` so that it
  // outlives `menu_` (including when destruction is deferred).
  std::unique_ptr<MenuDelegate> owned_delegate_;

  // Created and set as the delegate of the MenuItemView if Release() is
  // invoked.  This is done to make sure the delegate isn't notified after
  // Release() is invoked. We do this as we assume the delegate is no longer
  // valid if MenuRunner has been deleted.
  std::unique_ptr<MenuDelegate> empty_delegate_;

  // The menu.
  std::unique_ptr<MenuItemView> menu_;

  // Any sibling menus. Does not include |menu_|. We own these too.
  std::set<raw_ptr<MenuItemView, DanglingUntriaged>> sibling_menus_;

  // Are we in run waiting for it to return?
  bool running_ = false;

  // Tracks `Release()` / deferred destruction state of `this`.
  LifetimeState lifetime_state_ = LifetimeState::kActive;

  // Depth of active re-entrant stack frames managed by `ScopedDeletionGuard`.
  int stack_depth_ = 0;

  // Are we running for a drop?
  bool for_drop_ = false;

  // The controller.
  base::WeakPtr<MenuController> controller_;

  // Do we own the controller?
  bool owns_controller_ = false;

  // The timestamp of the event which closed the menu - or 0.
  base::TimeTicks closing_event_time_;
};

}  // namespace internal
}  // namespace views

#endif  // UI_VIEWS_CONTROLS_MENU_MENU_RUNNER_IMPL_H_
