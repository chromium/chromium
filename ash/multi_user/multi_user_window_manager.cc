// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/multi_user/multi_user_window_manager.h"

#include <set>
#include <vector>

#include "ash/focus/ash_focus_rules.h"
#include "ash/media/media_controller_impl.h"
#include "ash/multi_user/multi_user_window_manager_observer.h"
#include "ash/multi_user/user_switch_animator.h"
#include "ash/public/cpp/shell_window_ids.h"
#include "ash/session/session_controller_impl.h"
#include "ash/shell.h"
#include "ash/wm/desks/desks_util.h"
#include "ash/wm/tablet_mode/tablet_mode_controller.h"
#include "ash/wm/window_util.h"
#include "base/auto_reset.h"
#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tracker.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/display/tablet_state.h"
#include "ui/events/event.h"
#include "ui/wm/core/transient_window_manager.h"
#include "ui/wm/core/window_animations.h"
#include "ui/wm/core/window_util.h"
#include "ui/wm/public/activation_client.h"

namespace ash {
namespace {

// The animation time for a single window that is fading in / out.
constexpr base::TimeDelta kAnimationTime = base::Milliseconds(100);

// The animation time for the fade in and / or out when switching users.
constexpr base::TimeDelta kUserFadeTime = base::Milliseconds(110);

// The animation time in ms for a window which get teleported to another screen.
constexpr base::TimeDelta kTeleportAnimationTime = base::Milliseconds(300);

MultiUserWindowManager* g_instance = nullptr;

bool g_multi_user_window_manager_enabled = true;

bool HasSystemModalTransientChildWindow(aura::Window* window) {
  CHECK(window);
  CHECK(window->GetRootWindow());

  aura::Window* system_modal_container = window->GetRootWindow()->GetChildById(
      ash::kShellWindowId_SystemModalContainer);
  if (window->parent() == system_modal_container &&
      window->GetProperty(aura::client::kModalKey) ==
          ui::mojom::ModalType::kSystem) {
    return true;
  }

  for (aura::Window* transient_child : ::wm::GetTransientChildren(window)) {
    if (HasSystemModalTransientChildWindow(transient_child)) {
      return true;
    }
  }
  return false;
}

// Clears activation to null when `window` or a transient descendant is active,
// so transient popups that dismiss on deactivation hide themselves while still
// visible and update `transient_window_to_visibility_`. Clearing to null avoids
// activating another transient child of `window` before it is hidden. Returns
// true if activation was cleared.
bool ClearActivationForHiddenWindow(aura::Window* window) {
  aura::Window* root_window = window->GetRootWindow();
  if (!root_window) {
    return false;
  }
  ::wm::ActivationClient* activation_client =
      ::wm::GetActivationClient(root_window);
  if (!activation_client) {
    return false;
  }
  aura::Window* active_window = activation_client->GetActiveWindow();
  if (!active_window || (active_window != window &&
                         !::wm::HasTransientAncestor(active_window, window))) {
    return false;
  }
  activation_client->ActivateWindow(nullptr);
  return true;
}

// Activates the next activatable window after `hidden_window` has been hidden,
// if nothing else claimed activation in the meantime.
void ActivateNextWindowAfterHide(aura::Window* hidden_window) {
  aura::Window* root_window = hidden_window->GetRootWindow();
  if (!root_window) {
    return;
  }
  ::wm::ActivationClient* activation_client =
      ::wm::GetActivationClient(root_window);
  if (!activation_client || activation_client->GetActiveWindow()) {
    return;
  }
  AshFocusRules* focus_rules = Shell::Get()->focus_rules();
  if (!focus_rules) {
    return;
  }
  if (aura::Window* next_window =
          focus_rules->GetNextActivatableWindow(hidden_window)) {
    ::wm::ActivateWindow(next_window);
  }
}

}  // namespace

// A class to temporarily change the animation properties for a window.
class AnimationSetter {
 public:
  AnimationSetter(aura::Window* window, base::TimeDelta animation_time)
      : window_(window),
        previous_animation_type_(
            ::wm::GetWindowVisibilityAnimationType(window_)),
        previous_animation_time_(
            ::wm::GetWindowVisibilityAnimationDuration(*window_)) {
    ::wm::SetWindowVisibilityAnimationType(
        window_, ::wm::WINDOW_VISIBILITY_ANIMATION_TYPE_FADE);
    ::wm::SetWindowVisibilityAnimationDuration(window_, animation_time);
  }

  AnimationSetter(const AnimationSetter&) = delete;
  AnimationSetter& operator=(const AnimationSetter&) = delete;

  ~AnimationSetter() {
    ::wm::SetWindowVisibilityAnimationType(window_, previous_animation_type_);
    ::wm::SetWindowVisibilityAnimationDuration(window_,
                                               previous_animation_time_);
  }

 private:
  // The window which gets used.
  raw_ptr<aura::Window> window_;

  // Previous animation type.
  const int previous_animation_type_;

  // Previous animation time.
  const base::TimeDelta previous_animation_time_;
};

MultiUserWindowManager::WindowEntry::WindowEntry(const AccountId& account_id)
    : owner_(account_id), show_for_user_(account_id) {}

MultiUserWindowManager::WindowEntry::~WindowEntry() = default;

MultiUserWindowManager::MultiUserWindowManager() {
  g_instance = this;
  Shell::Get()->session_controller()->AddObserver(this);
}

MultiUserWindowManager::~MultiUserWindowManager() {
  // When the MultiUserWindowManager gets destroyed, ash::Shell is mostly gone.
  // As such we should not try to finalize any outstanding user animations.
  // Note that the destruction of the object can be done later.
  if (animation_.get())
    animation_->CancelAnimation();

  // Remove all window observers.
  while (!window_to_entry_.empty()) {
    // Explicitly remove this from window observer list since OnWindowDestroyed
    // no longer does that.
    aura::Window* window = window_to_entry_.begin()->first;
    window->RemoveObserver(this);
    RemoveTransientOwnerRecursive(window);
    OnWindowDestroyed(window);
  }

  Shell::Get()->session_controller()->RemoveObserver(this);
  g_instance = nullptr;
}

// static
MultiUserWindowManager* MultiUserWindowManager::Get() {
  return g_instance;
}

// static
bool MultiUserWindowManager::IsEnabled() {
  return g_multi_user_window_manager_enabled;
}

// static
base::AutoReset<bool> MultiUserWindowManager::DisableForTesting() {
  CHECK(g_multi_user_window_manager_enabled)
      << "MultiUserSignIn is already disabled";
  base::AutoReset resetter(&g_multi_user_window_manager_enabled, false);
  return resetter;
}

void MultiUserWindowManager::SetWindowOwner(aura::Window* window,
                                            const AccountId& account_id) {
  // Make sure the window is valid and there was no owner yet.
  DCHECK(window);
  DCHECK(account_id.is_valid());

  if (GetWindowOwner(window) == account_id) {
    return;
  }

  // Transient window ownership is tracked by the parent window's ownership.
  if (GetOwningWindowInTransientChain(window)) {
    return;
  }

  DCHECK(GetWindowOwner(window).empty());
  std::unique_ptr<WindowEntry> window_entry_ptr =
      std::make_unique<WindowEntry>(account_id);
  WindowEntry* window_entry = window_entry_ptr.get();
  window_to_entry_[window] = std::move(window_entry_ptr);

  // Remember the initial visibility of the window.
  window_entry->set_show(window->TargetVisibility());

  // Add observers to track state changes.
  window->AddObserver(this);
  ::wm::TransientWindowManager::GetOrCreate(window)->AddObserver(this);

  // Only transfer a cross-user window created by a user gesture to the active
  // user's desktop if the currently active window on that desktop already
  // belongs to `account_id` (e.g. a popup opened from a teleported window).
  // Otherwise a background user's window stays on its owner's desktop.
  if (current_account_id_.has_value() && account_id != *current_account_id_ &&
      window->GetProperty(aura::client::kCreatedByUserGesture)) {
    if (aura::Window* active_window = window_util::GetActiveWindow()) {
      aura::Window* owner_window =
          GetOwningWindowInTransientChain(active_window);
      if (!owner_window) {
        owner_window = active_window;
      }
      if (GetWindowOwner(owner_window) == account_id &&
          IsWindowOnDesktopOfUser(owner_window, *current_account_id_)) {
        window_entry->set_show_for_user(*current_account_id_);
      }
    }
  }

  // Add all transient children to our set of windows. Note that the function
  // will add the children but not the owner to the transient children map.
  AddTransientOwnerRecursive(window, window);

  if (current_account_id_.has_value() &&
      !IsWindowOnDesktopOfUser(window, *current_account_id_)) {
    // When assigning ownership of a window (or a window with a transient child)
    // that is a system modal dialog to a background user, switch to that user
    // instead of hiding it so the modal dialog is presented to its owner.
    if (MaybeSwitchActiveUserForSystemModalWindow(window)) {
      return;
    }
    SetWindowVisibility(window, false);
  }
}

void MultiUserWindowManager::ShowWindowForUser(aura::Window* window,
                                               const AccountId& account_id) {
  DCHECK(window);
  const AccountId previous_owner(GetUserPresentingWindow(window));
  if (!ShowWindowForUserIntern(window, account_id))
    return;
  // The window switched to a new desktop and we have to switch to that desktop,
  // but only when it was on the visible desktop and the the target is not the
  // visible desktop.
  if (account_id == current_account_id_ ||
      previous_owner != current_account_id_)
    return;

  Shell::Get()->session_controller()->SwitchActiveUser(account_id);
}

void MultiUserWindowManager::ShowWindowForCurrentUser(aura::Window* window) {
  DCHECK(window);
  if (!current_account_id_.has_value()) {
    return;
  }
  if (!IsWindowOnDesktopOfUser(window, *current_account_id_)) {
    ShowWindowForUser(window, *current_account_id_);
  }
}

const AccountId& MultiUserWindowManager::GetWindowOwner(
    const aura::Window* window) const {
  WindowToEntryMap::const_iterator it =
      window_to_entry_.find(const_cast<aura::Window*>(window));
  return it != window_to_entry_.end() ? it->second->owner() : EmptyAccountId();
}

bool MultiUserWindowManager::AreWindowsSharedAmongUsers() const {
  for (auto& window_pair : window_to_entry_) {
    if (window_pair.second->owner() != window_pair.second->show_for_user())
      return true;
  }
  return false;
}

std::set<AccountId> MultiUserWindowManager::GetOwnersOfVisibleWindows() const {
  std::set<AccountId> result;
  for (auto& window_pair : window_to_entry_) {
    if (window_pair.first->IsVisible())
      result.insert(window_pair.second->owner());
  }
  return result;
}

const AccountId& MultiUserWindowManager::GetUserPresentingWindow(
    const aura::Window* window) const {
  auto iter = window_to_entry_.find(const_cast<aura::Window*>(window));
  // If the window is not owned by anyone it is shown on all desktops and we
  // return the empty string.
  return (iter == window_to_entry_.end()) ? EmptyAccountId()
                                          : iter->second->show_for_user();
}

bool MultiUserWindowManager::CanShowWindowForCurrentUser(
    const aura::Window* window) const {
  CHECK(window);
  // `current_account_id_` is set when the first (primary) user session becomes
  // active, and is never reset after that. So it is unset only before any
  // user session starts, e.g. on the login screen or in OOBE. No window is
  // hidden for another user in that state, so treat every window as showable.
  if (!current_account_id_.has_value()) {
    return true;
  }

  const AccountId& owner = GetWindowOwner(window);
  if (!owner.is_valid() || owner == *current_account_id_) {
    return true;
  }

  // The window is owned by another user. It can be shown only if it is
  // presented on the current user's desktop (i.e. teleported).
  return GetUserPresentingWindow(window) == *current_account_id_;
}

const AccountId& MultiUserWindowManager::CurrentAccountId() const {
  CHECK(current_account_id_.has_value());
  return *current_account_id_;
}

void MultiUserWindowManager::AddObserver(
    MultiUserWindowManagerObserver* observer) {
  observers_.AddObserver(observer);
}

void MultiUserWindowManager::RemoveObserver(
    MultiUserWindowManagerObserver* observer) {
  observers_.RemoveObserver(observer);
}

bool MultiUserWindowManager::IsWindowOnDesktopOfUser(
    aura::Window* window,
    const AccountId& account_id) const {
  const AccountId& presenting_user = GetUserPresentingWindow(window);
  return (!presenting_user.is_valid()) || presenting_user == account_id;
}

void MultiUserWindowManager::OnActiveUserSessionChanged(
    const AccountId& account_id) {
  CHECK(current_account_id_ != account_id);
  bool for_primary_user = !current_account_id_.has_value();

  // This needs to be set before the animation starts.
  current_account_id_ = account_id;

  if (for_primary_user) {
    // For primary user activation, it is not transition from another user
    // so we do not run animation.
    return;
  }

  // Here to avoid a very nasty race condition, we must destruct any previously
  // created animation before creating a new one. Otherwise, the newly
  // constructed will hide all windows of the old user in the first step of the
  // animation only to be reshown again by the destructor of the old animation.
  animation_.reset();
  animation_ = std::make_unique<UserSwitchAnimator>(
      this, *current_account_id_, GetAdjustedAnimationTime(kUserFadeTime));

  // Call RequestCaptureState here instead of having MediaClient observe
  // ActiveUserChanged because it must happen after
  // MultiUserWindowManager is notified.
  Shell::Get()->media_controller()->RequestCaptureState();
}

void MultiUserWindowManager::OnWindowDestroyed(aura::Window* window) {
  if (GetWindowOwner(window).empty()) {
    // This must be a window in the transient chain - remove it and its
    // children from the owner.
    RemoveTransientOwnerRecursive(window);
    return;
  }

  ::wm::TransientWindowManager::GetOrCreate(window)->RemoveObserver(this);
  window_to_entry_.erase(window);
}

void MultiUserWindowManager::OnWindowVisibilityChanging(aura::Window* window,
                                                        bool visible) {
  // This command gets called first and immediately when show or hide gets
  // called. We remember here the desired state for restoration IF we were
  // not ourselves issuing the call.
  // Note also that using the OnWindowVisibilityChanged callback cannot be
  // used for this.
  if (suppress_visibility_changes_)
    return;

  // If the window is not owned by anyone it is shown on all desktops.
  if (WindowToEntryMap::iterator it = window_to_entry_.find(window);
      it != window_to_entry_.end()) {
    // Remember what was asked for so that we can restore this when the user's
    // desktop gets restored.
    it->second->set_show(visible);
    return;
  }

  if (TransientWindowToVisibility::iterator it =
          transient_window_to_visibility_.find(window);
      it != transient_window_to_visibility_.end()) {
    it->second = visible;
  }
}

void MultiUserWindowManager::OnWindowVisibilityChanged(aura::Window* window,
                                                       bool visible) {
  if (suppress_visibility_changes_ || !current_account_id_.has_value()) {
    return;
  }

  CHECK(current_account_id_.has_value());

  // Don't allow to make the window visible if it shouldn't be.
  if (visible && !IsWindowOnDesktopOfUser(window, *current_account_id_)) {
    // When a system modal dialog (or a window with a system modal transient
    // child) is shown for a background user, switch to that user instead of
    // suppressing the window so the dialog can be addressed.
    if (MaybeSwitchActiveUserForSystemModalWindow(window)) {
      return;
    }
    SetWindowVisibility(window, false);
    return;
  }
  aura::Window* owned_parent = GetOwningWindowInTransientChain(window);
  if (owned_parent && owned_parent != window && visible &&
      !IsWindowOnDesktopOfUser(owned_parent, *current_account_id_)) {
    // Similarly, if an unowned transient child is shown and its owning window
    // in the transient chain has a system modal transient child, switch to
    // the owning window's user instead of hiding it.
    if (MaybeSwitchActiveUserForSystemModalWindow(owned_parent)) {
      return;
    }
    SetWindowVisibility(window, false);
  }
}

void MultiUserWindowManager::OnTransientChildAdded(
    aura::Window* window,
    aura::Window* transient_window) {
  if (!GetWindowOwner(window).empty()) {
    AddTransientOwnerRecursive(transient_window, window);
    return;
  }
  aura::Window* owned_parent =
      GetOwningWindowInTransientChain(transient_window);
  if (!owned_parent)
    return;

  AddTransientOwnerRecursive(transient_window, owned_parent);
}

void MultiUserWindowManager::OnTransientChildRemoved(
    aura::Window* window,
    aura::Window* transient_window) {
  // Remove the transient child if the window itself is owned, or one of the
  // windows in its transient parents chain.
  if (!GetWindowOwner(window).empty() ||
      GetOwningWindowInTransientChain(window)) {
    RemoveTransientOwnerRecursive(transient_window);
  }
}

void MultiUserWindowManager::OnDisplayTabletStateChanged(
    display::TabletState state) {
  if (state != display::TabletState::kInTabletMode) {
    return;
  }

  for (auto& entry : window_to_entry_)
    Shell::Get()->tablet_mode_controller()->AddWindow(entry.first);
}

void MultiUserWindowManager::SetAnimationSpeedForTest(
    MultiUserWindowManager::AnimationSpeed speed) {
  animation_speed_ = speed;
}

bool MultiUserWindowManager::IsAnimationRunningForTest() {
  return animation_ && !animation_->IsAnimationFinished();
}

const AccountId& MultiUserWindowManager::GetCurrentUserForTest() const {
  CHECK(current_account_id_.has_value());
  return *current_account_id_;
}

bool MultiUserWindowManager::ShowWindowForUserIntern(
    aura::Window* window,
    const AccountId& account_id) {
  // If there is either no owner, or the owner is the current user, no action
  // is required.
  const AccountId& owner = GetWindowOwner(window);
  if ((!owner.is_valid()) ||
      (owner == account_id && IsWindowOnDesktopOfUser(window, account_id)))
    return false;

  bool minimized =
      wm::WindowStateIs(window, ui::mojom::WindowShowState::kMinimized);
  // Check that we are not trying to transfer ownership of a minimized window.
  if (account_id != owner && minimized)
    return false;

  WindowEntry* window_entry = window_to_entry_[window].get();
  window_entry->set_show_for_user(account_id);

  const bool teleported = !IsWindowOnDesktopOfUser(window, owner);

  // Show the window if the added user is the current one.
  if (account_id == current_account_id_) {
    // Only show the window if it should be shown according to its state.
    if (window_entry->show())
      SetWindowVisibility(window, true, kTeleportAnimationTime);
  } else {
    SetWindowVisibility(window, false, kTeleportAnimationTime);
  }

  observers_.Notify(&MultiUserWindowManagerObserver::OnWindowOwnerEntryChanged,
                    window, account_id, minimized, teleported);
  return true;
}

bool MultiUserWindowManager::MaybeSwitchActiveUserForSystemModalWindow(
    aura::Window* window) {
  CHECK(window);
  CHECK(window->GetRootWindow());
  if (!HasSystemModalTransientChildWindow(window)) {
    return false;
  }
  AccountId account_id = GetUserPresentingWindow(window);
  if (!account_id.is_valid()) {
    aura::Window* owning_window = GetOwningWindowInTransientChain(window);
    CHECK(owning_window);
    account_id = GetUserPresentingWindow(owning_window);
    CHECK(account_id.is_valid());
  }
  Shell::Get()->session_controller()->SwitchActiveUser(account_id);
  return true;
}

void MultiUserWindowManager::SetWindowVisibility(aura::Window* window,
                                                 bool visible,
                                                 base::TimeDelta animation_time,
                                                 bool activate_next) {
  if (desks_util::BelongsToActiveDesk(window) && window->IsVisible() == visible)
    return;

  bool deactivated = false;
  aura::WindowTracker tracker;
  if (!visible) {
    tracker.Add(window);
    deactivated = ClearActivationForHiddenWindow(window);
    if (!tracker.Contains(window)) {
      return;
    }
  }

  if (!deactivated || !desks_util::BelongsToActiveDesk(window) ||
      window->IsVisible() != visible) {
    // To avoid that these commands are recorded as any other commands, we are
    // suppressing any window entry changes while this is going on.
    base::AutoReset<bool> suppressor(&suppress_visibility_changes_, true);

    if (visible) {
      ShowWithTransientChildrenRecursive(window, animation_time);
    } else {
      SetWindowVisible(window, false, animation_time);
    }
  }

  if (deactivated && activate_next && tracker.Contains(window)) {
    ActivateNextWindowAfterHide(window);
  }
}

void MultiUserWindowManager::ShowWithTransientChildrenRecursive(
    aura::Window* window,
    base::TimeDelta animation_time) {
  for (aura::Window* transient_child : ::wm::GetTransientChildren(window))
    ShowWithTransientChildrenRecursive(transient_child, animation_time);

  // We show all children which were not explicitly hidden.
  TransientWindowToVisibility::iterator it =
      transient_window_to_visibility_.find(window);
  if (it == transient_window_to_visibility_.end() || it->second)
    SetWindowVisible(window, true, animation_time);
}

aura::Window* MultiUserWindowManager::GetOwningWindowInTransientChain(
    aura::Window* window) const {
  if (!GetWindowOwner(window).empty())
    return nullptr;
  aura::Window* parent = ::wm::GetTransientParent(window);
  while (parent) {
    if (!GetWindowOwner(parent).empty())
      return parent;
    parent = ::wm::GetTransientParent(parent);
  }
  return nullptr;
}

void MultiUserWindowManager::AddTransientOwnerRecursive(
    aura::Window* window,
    aura::Window* owned_parent) {
  // First add all child windows.
  for (aura::Window* transient_child : ::wm::GetTransientChildren(window))
    AddTransientOwnerRecursive(transient_child, owned_parent);

  // If this window is the owned window, we do not have to handle it again.
  if (window == owned_parent)
    return;

  // Remember the current visibility.
  DCHECK(!transient_window_to_visibility_.contains(window));
  transient_window_to_visibility_[window] = window->IsVisible();

  // Add observers to track state changes.
  window->AddObserver(this);
  ::wm::TransientWindowManager::GetOrCreate(window)->AddObserver(this);

  // Hide the window if it should not be shown. Note that this hide operation
  // will hide recursively this and all children - but we have already collected
  // their initial view state.
  if (!IsWindowOnDesktopOfUser(owned_parent, *current_account_id_)) {
    SetWindowVisibility(window, false, kAnimationTime);
  }
}

void MultiUserWindowManager::RemoveTransientOwnerRecursive(
    aura::Window* window) {
  // First remove all child windows.
  for (aura::Window* transient_child : ::wm::GetTransientChildren(window)) {
    RemoveTransientOwnerRecursive(transient_child);
  }

  if (!GetWindowOwner(window).empty()) {
    return;
  }

  // Find from transient window storage the visibility for the given window,
  // set the visibility accordingly and delete the window from the map.
  TransientWindowToVisibility::iterator visibility_item =
      transient_window_to_visibility_.find(window);
  DCHECK(visibility_item != transient_window_to_visibility_.end());

  window->RemoveObserver(this);
  ::wm::TransientWindowManager::GetOrCreate(window)->RemoveObserver(this);

  bool unowned_view_state = visibility_item->second;
  transient_window_to_visibility_.erase(visibility_item);
  // Don't restore the visibility of a window that is being destroyed, e.g. a
  // hidden transient window that gets removed from its transient parent as part
  // of its own destruction. `aura::Window::Show()` must not be called on it.
  if (unowned_view_state && !window->is_destroying() && !window->IsVisible() &&
      desks_util::BelongsToActiveDesk(window)) {
    // To prevent these commands from being recorded as any other commands, we
    // are suppressing any window entry changes while this is going on.
    // Instead of calling SetWindowVisible, only show gets called here since all
    // dependents have been shown previously already.
    base::AutoReset<bool> suppressor(&suppress_visibility_changes_, true);
    window->Show();
  }
}

void MultiUserWindowManager::SetWindowVisible(aura::Window* window,
                                              bool visible,
                                              base::TimeDelta animation_time) {
  // The TabletModeWindowManager will not handle invisible windows since they
  // are not user activatable. Since invisible windows are not being tracked,
  // we tell it to maximize / track this window now before it gets shown, to
  // reduce animation jank from multiple resizes.
  if (visible)
    Shell::Get()->tablet_mode_controller()->AddWindow(window);

  AnimationSetter animation_setter(window,
                                   GetAdjustedAnimationTime(animation_time));
  if (visible)
    window->Show();
  else
    window->Hide();
}

base::TimeDelta MultiUserWindowManager::GetAdjustedAnimationTime(
    base::TimeDelta default_time) const {
  return animation_speed_ == ANIMATION_SPEED_NORMAL
             ? default_time
             : (animation_speed_ == ANIMATION_SPEED_FAST
                    ? base::Milliseconds(10)
                    : base::TimeDelta());
}

}  // namespace ash
