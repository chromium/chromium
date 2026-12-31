// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/arc/compat_mode/arc_resize_lock_manager.h"

#include <memory>

#include "ash/game_dashboard/game_dashboard_controller.h"
#include "ash/public/cpp/app_types_util.h"
#include "ash/public/cpp/arc_resize_lock_type.h"
#include "ash/public/cpp/window_properties.h"
#include "ash/shell.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "chromeos/ash/experiences/arc/arc_browser_context_keyed_service_factory_base.h"
#include "chromeos/ash/experiences/arc/arc_features.h"
#include "chromeos/ash/experiences/arc/compat_mode/arc_resize_lock_shadow.h"
#include "chromeos/ash/experiences/arc/compat_mode/arc_splash_screen_dialog_view.h"
#include "chromeos/ash/experiences/arc/compat_mode/arc_window_property_util.h"
#include "chromeos/ash/experiences/arc/compat_mode/compat_mode_button_controller.h"
#include "chromeos/ash/experiences/arc/compat_mode/metrics.h"
#include "chromeos/ash/experiences/arc/compat_mode/overlay_dialog.h"
#include "chromeos/ash/experiences/arc/compat_mode/touch_mode_mouse_rewriter.h"
#include "chromeos/ui/base/window_properties.h"
#include "chromeos/ui/frame/frame_utils.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window_observer.h"
#include "ui/aura/window_tree_host.h"
#include "ui/compositor/layer.h"
#include "ui/decoration/decoration.h"
#include "ui/display/tablet_state.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/wm/public/activation_client.h"

namespace arc {

namespace {

// Singleton factory for ArcResizeLockManager.
class ArcResizeLockManagerFactory
    : public internal::ArcBrowserContextKeyedServiceFactoryBase<
          ArcResizeLockManager,
          ArcResizeLockManagerFactory> {
 public:
  static constexpr const char* kName = "ArcResizeLockManagerFactory";

  static ArcResizeLockManagerFactory* GetInstance() {
    static base::NoDestructor<ArcResizeLockManagerFactory> instance;
    return instance.get();
  }

 private:
  friend base::NoDestructor<ArcResizeLockManagerFactory>;
  ArcResizeLockManagerFactory() = default;
  ~ArcResizeLockManagerFactory() override = default;
};

// A self-deleting window activation observer that runs the given callback when
// its associated window gets activated.
class WindowActivationObserver : public wm::ActivationChangeObserver,
                                 public aura::WindowObserver {
 public:
  WindowActivationObserver(const WindowActivationObserver&) = delete;
  WindowActivationObserver& operator=(const WindowActivationObserver&) = delete;

  static void RunOnActivated(aura::Window* window,
                             base::OnceClosure on_activated) {
    // ash::Shell can be null in unittests.
    if (!ash::Shell::HasInstance()) {
      return;
    }

    if (ash::Shell::Get()->activation_client()->GetActiveWindow() == window) {
      std::move(on_activated).Run();
      return;
    }

    // The following instance self-destructs when the window gets activated or
    // destroyed before getting activated.
    new WindowActivationObserver(window, std::move(on_activated));
  }

  // aura::WindowObserver:
  void OnWindowDestroying(aura::Window* window) override {
    DCHECK(observer_.IsObservingSource(window));
    delete this;
  }

  // wm::ActivationChangeObserver:
  void OnWindowActivated(ActivationReason reason,
                         aura::Window* gained_active,
                         aura::Window* lost_active) override {
    if (gained_active != window_) {
      return;
    }
    RemoveAllObservers();
    // To avoid nested-activation, here we post the task to the queue.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(on_activated_));
    delete this;
  }

 private:
  WindowActivationObserver(aura::Window* window, base::OnceClosure on_activated)
      : window_(window), on_activated_(std::move(on_activated)) {
    DCHECK(!on_activated_.is_null());
    ash::Shell::Get()->activation_client()->AddObserver(this);
    observer_.Observe(window_.get());
  }

  ~WindowActivationObserver() override { RemoveAllObservers(); }

  void RemoveAllObservers() {
    observer_.Reset();
    ash::Shell::Get()->activation_client()->RemoveObserver(this);
  }

  const raw_ptr<aura::Window> window_;
  base::OnceClosure on_activated_;
  base::ScopedObservation<aura::Window, aura::WindowObserver> observer_{this};
};

bool ShouldEnableResizeLock(ash::ArcResizeLockType type) {
  return type != ash::ArcResizeLockType::NONE &&
         type != ash::ArcResizeLockType::RESIZE_ENABLED_TOGGLABLE;
}

gfx::RoundedCornersF GetWindowRoundedCorners(const aura::Window* window) {
  if (!window->GetProperty(chromeos::kWindowHasRoundedCornersKey)) {
    return gfx::RoundedCornersF();
  }
  const gfx::RoundedCornersF* radii =
      window->GetProperty(aura::client::kWindowRoundedCornersKey);
  return radii ? *radii : gfx::RoundedCornersF();
}

}  // namespace

// static
ArcResizeLockManager* ArcResizeLockManager::GetForBrowserContext(
    content::BrowserContext* context) {
  return ArcResizeLockManagerFactory::GetForBrowserContext(context);
}

ArcResizeLockManager::ArcResizeLockManager(
    content::BrowserContext* browser_context,
    ArcBridgeService* arc_bridge_service)
    : compat_mode_button_controller_(
          std::make_unique<CompatModeButtonController>()),
      touch_mode_mouse_rewriter_(std::make_unique<TouchModeMouseRewriter>()) {
  if (aura::Env::HasInstance()) {
    env_observation.Observe(aura::Env::GetInstance());
  }
}

ArcResizeLockManager::~ArcResizeLockManager() = default;

void ArcResizeLockManager::OnWindowInitialized(aura::Window* new_window) {
  if (!ash::IsArcWindow(new_window)) {
    return;
  }

  if (window_observations_.IsObservingSource(new_window)) {
    return;
  }

  window_observations_.AddObservation(new_window);

  RunWhenAppIdReady(
      new_window,
      base::BindOnce(
          [](base::WeakPtr<ArcResizeLockManager> manager,
             aura::Window* window) {
            if (!manager) {
              return;
            }
            if (!manager->pref_delegate_) {
              return;
            }
            const auto state =
                manager->pref_delegate_->GetResizeLockState(*GetAppId(window));
            RecordResizeLockStateHistogram(
                ResizeLockStateHistogramType::InitialState, state);
          },
          weak_ptr_factory_.GetWeakPtr(), new_window));
}

void ArcResizeLockManager::OnWindowPropertyChanged(aura::Window* window,
                                                   const void* key,
                                                   intptr_t old) {
  // TODO(b/344640055): Replace below simple fix.
  // The overlay layer might be added before `chromeos::kIsGameKey` is set for
  // splash screen dialog. Once `chromeos::kIsGameKey` is set to true, remove
  // the overlay layer.
  if (key == chromeos::kIsGameKey &&
      window->GetProperty(chromeos::kIsGameKey)) {
    OverlayDialog::CloseIfAny(window);
    return;
  }

  if (key == ash::kAppIDKey) {
    if (GetAppId(window)) {
      if (auto callbacks = pending_app_id_callbacks_.extract(window);
          callbacks) {
        for (auto& callback : callbacks.mapped()) {
          std::move(callback).Run();
        }
      }
    }
    return;
  }

  if (key == chromeos::kWindowStateTypeKey ||
      key == ash::kDecorationHiderCountKey ||
      chromeos::CanPropertyEffectWindowRoundedCorners(key)) {
    UpdateShadow(window);
    return;
  }

  if (key != ash::kArcResizeLockTypeKey) {
    return;
  }

  const auto new_value = window->GetProperty(ash::kArcResizeLockTypeKey);
  const auto old_value = static_cast<ash::ArcResizeLockType>(old);

  if (new_value != old_value) {
    RunWhenAppIdReady(
        window, base::BindOnce(
                    [](base::WeakPtr<ArcResizeLockManager> manager,
                       aura::Window* window) {
                      if (!manager) {
                        return;
                      }
                      if (ShouldEnableResizeLock(window->GetProperty(
                              ash::kArcResizeLockTypeKey))) {
                        manager->EnableResizeLock(window);
                      } else {
                        manager->DisableResizeLock(window);
                      }
                      // EnableResizeLock() and DisableResizeLock() are supposed
                      // to be called only when resizability is toggled while
                      // resize lock state may need to be updated even when
                      // resizability doesn't change (e.g.NONE ->
                      // RESIZE_ENABLED_TOGGLABLE)
                      manager->UpdateResizeLockState(window);
                    },
                    weak_ptr_factory_.GetWeakPtr(), window));
  }

  // We need to always trigger UpdateCompatModeButton regardless of value
  // change because it need to be called even when the property is set to
  // ArcResizeLockType::NONE, which is the the default value of
  // kArcResizeLockTypeKey, and the new value is the same as |old| in that case.
  RunWhenAppIdReady(
      window,
      base::BindOnce(&CompatModeButtonController::Update,
                     compat_mode_button_controller_->GetWeakPtr(), window));
}

void ArcResizeLockManager::Shutdown() {
  compat_mode_button_controller_->ClearPrefDelegate();
  pref_delegate_ = nullptr;
}

void ArcResizeLockManager::OnWindowBoundsChanged(
    aura::Window* window,
    const gfx::Rect& old_bounds,
    const gfx::Rect& new_bounds,
    ui::PropertyChangeReason reason) {
  if (auto it = resize_lock_shadows_.find(window);
      it != resize_lock_shadows_.end()) {
    it->second->SetContentBounds(gfx::Rect(new_bounds.size()));
  }
  compat_mode_button_controller_->Update(window);
}

void ArcResizeLockManager::OnWindowDestroying(aura::Window* window) {
  pending_app_id_callbacks_.erase(window);
  resize_lock_shadows_.erase(window);
  if (window_observations_.IsObservingSource(window)) {
    window_observations_.RemoveObservation(window);
  }
}

void ArcResizeLockManager::OnDisplayTabletStateChanged(
    display::TabletState state) {
  for (auto& entry : resize_lock_shadows_) {
    UpdateShadow(entry.first);
  }
}

void ArcResizeLockManager::SetPrefDelegate(
    ArcResizeLockPrefDelegate* delegate) {
  CHECK(!pref_delegate_);
  pref_delegate_ = delegate;
  compat_mode_button_controller_->SetPrefDelegate(delegate);
}

void ArcResizeLockManager::EnableResizeLock(aura::Window* window) {
  if (!resize_lock_shadows_.try_emplace(window).second) {
    return;
  }
  UpdateShadow(window);

  // TODO(tetsui): Reconsider the trigger condition after experimenting i.e.
  // whether it is reasonable to have it enabled when ResizeLock is enabled.
  touch_mode_mouse_rewriter_->EnableForWindow(window);

  const auto app_id = GetAppId(window);
  DCHECK(app_id);
  const bool is_fully_locked =
      window->GetProperty(ash::kArcResizeLockTypeKey) ==
      ash::ArcResizeLockType::RESIZE_DISABLED_NONTOGGLABLE;

  // The state is |ArcResizeLockState::READY| only when we enable the resize
  // lock for an app for the first time. UpdateResizeLockState() may overwrite
  // the ResizeLockState so this check must be done before it's called.
  const bool is_first_launch = pref_delegate_->GetResizeLockState(*app_id) ==
                               mojom::ArcResizeLockState::READY;
  UpdateResizeLockState(window);

  // No need to show splash screen dialog for game apps.
  if (is_first_launch && ShouldShowSplashScreenDialog(pref_delegate_) &&
      !ash::GameDashboardController::IsGameWindow(window)) {
    // UpdateResizeLockState() must be called beforehand as compat-mode button
    // must exist before showing the splash dialog because it's used as the
    // anchoring target.
    ShowSplashScreenDialog(window, is_fully_locked);
  }

  if (!is_fully_locked) {
    window->SetProperty(ash::kUnresizableSnappedSizeKey,
                        new gfx::Size(GetUnresizableSnappedWidth(window), 0));
  } else {
    window->ClearProperty(ash::kUnresizableSnappedSizeKey);
  }
}

void ArcResizeLockManager::DisableResizeLock(aura::Window* window) {
  if (!resize_lock_shadows_.erase(window)) {
    return;
  }

  touch_mode_mouse_rewriter_->DisableForWindow(window);

  window->ClearProperty(ash::kUnresizableSnappedSizeKey);
}

void ArcResizeLockManager::UpdateResizeLockState(aura::Window* window) {
  const auto app_id = GetAppId(window);
  DCHECK(app_id);
  const auto resize_lock_type = window->GetProperty(ash::kArcResizeLockTypeKey);
  switch (resize_lock_type) {
    case ash::ArcResizeLockType::RESIZE_DISABLED_TOGGLABLE:
      pref_delegate_->SetResizeLockState(*app_id,
                                         mojom::ArcResizeLockState::ON);
      break;
    case ash::ArcResizeLockType::RESIZE_DISABLED_NONTOGGLABLE:
      pref_delegate_->SetResizeLockState(
          *app_id, mojom::ArcResizeLockState::FULLY_LOCKED);
      break;
    case ash::ArcResizeLockType::RESIZE_ENABLED_TOGGLABLE:
      pref_delegate_->SetResizeLockState(*app_id,
                                         mojom::ArcResizeLockState::OFF);
      break;
    case ash::ArcResizeLockType::NONE:
      // Maximizing an app with RESIZE_ENABLED_TOGGLABLE can lead to this case.
      // Resize lock state shouldn't be updated as the pre-maximized state
      // needs to be restored later.
      break;
  }

  // As we updated the resize lock state above, we need to update compat mode
  // button.
  compat_mode_button_controller_->Update(window);
}

void ArcResizeLockManager::UpdateShadow(aura::Window* window) {
  auto it = resize_lock_shadows_.find(window);
  if (it == resize_lock_shadows_.end()) {
    return;
  }

  CHECK(window->GetProperty(aura::client::kUseWindowBoundsForShadow));

  static constexpr int kSmallShadowCornerRadius = 6;
  static constexpr int kLargeShadowCornerRadius = 16;

  const gfx::RoundedCornersF window_radii = GetWindowRoundedCorners(window);
  const int shadow_corner_radius =
      chromeos::HasLargeRoundedCorners(window_radii) ? kLargeShadowCornerRadius
                                                     : kSmallShadowCornerRadius;

  std::unique_ptr<ui::Decoration>& shadow = it->second;
  if (!shadow || shadow->GetSourceAs<ArcResizeLockShadow>()->corner_radius() !=
                     shadow_corner_radius) {
    shadow = ArcResizeLockShadow::Create(shadow_corner_radius);
    window->layer()->Add(shadow->layer());
    window->layer()->StackAtBottom(shadow->layer());
  }

  shadow->SetRoundedCorners(window_radii);
  shadow->SetContentBounds(gfx::Rect(window->bounds().size()));
  shadow->layer()->SetVisible(
      window->GetProperty(ash::kDecorationHiderCountKey) == 0 &&
      chromeos::ShouldShowResizeBorder(window));
}

void ArcResizeLockManager::RunWhenAppIdReady(aura::Window* window,
                                             base::OnceClosure callback) {
  if (GetAppId(window)) {
    std::move(callback).Run();
    return;
  }
  pending_app_id_callbacks_[window].push_back(std::move(callback));
}

void ArcResizeLockManager::ShowSplashScreenDialog(aura::Window* window,
                                                  bool is_fully_locked) {
  WindowActivationObserver::RunOnActivated(
      window, base::BindOnce(&ArcSplashScreenDialogView::Show, window,
                             is_fully_locked));
}

// static
void ArcResizeLockManager::EnsureFactoryBuilt() {
  ArcResizeLockManagerFactory::GetInstance();
}

}  // namespace arc
