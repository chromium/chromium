// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_CONTROLS_MENU_MENU_RUNNER_IMPL_H_
#define UI_VIEWS_CONTROLS_MENU_MENU_RUNNER_IMPL_H_

#include <stdint.h>

#include <memory>
#include <set>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/views/controls/menu/menu_controller_delegate.h"
#include "ui/views/controls/menu/menu_delegate.h"
#include "ui/views/controls/menu/menu_runner_impl_interface.h"
#include "ui/views/views_export.h"

namespace gfx {
class RoundedCornersF;
}  // namespace gfx

namespace ui {
class MenuModel;
}  // namespace ui

namespace views {

class MenuController;
class MenuItemView;

namespace internal {

// A menu runner implementation that uses views::MenuItemView to show a menu.
class VIEWS_EXPORT MenuRunnerImpl : public MenuRunnerImplInterface,
                                    public MenuControllerDelegate {
 public:
  // Creates a MenuRunnerImpl for `menu` and optionally takes ownership of
  // `owned_delegate` so that it outlives `menu` (including when destruction
  // is deferred). `menu` must be non-null, and if `owned_delegate` is
  // non-null it must already be `menu`'s delegate. Call `Release()` to destroy
  // the returned MenuRunnerImpl.
  static MenuRunnerImpl* Create(
      std::unique_ptr<MenuItemView> menu,
      std::unique_ptr<MenuDelegate> owned_delegate = nullptr);

  // Creates a MenuRunnerImpl backed by a MenuModelAdapter for `menu_model`.
  // `menu_model` must be non-null and remain alive until `Release()` is called
  // to destroy the returned MenuRunnerImpl.
  static MenuRunnerImpl* Create(ui::MenuModel* menu_model,
                                base::RepeatingClosure on_menu_closed_callback);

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

  MenuRunnerImpl(std::unique_ptr<MenuItemView> menu,
                 std::unique_ptr<MenuDelegate> owned_delegate);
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
