// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_MANAGER_IMPL_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_MANAGER_IMPL_H_

#include <memory>
#include <optional>
#include <ostream>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/common/observable_value.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/client_load_error.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/browser/glic/host/glic_guest_contents_manager.h"
#include "chrome/browser/glic/host/glic_overlay_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "ui/gfx/geometry/size.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace glic {

class GlicEnabling;
class Host;

// Manages the WebContents instances for Glic.
//
// Hosts the guest web page in a top-level WebContents wrapped in a
// `PrivilegedWebContents`. An on-demand WebUI overlay WebContents
// (`chrome://glic/overlay`) displays initial loading animations and error
// screens (such as sign-in prompts, administrator policy restrictions, or guest
// errors) while the guest is unready, and is destroyed once the guest client
// successfully connects.
//
// Implements `GlicWebContentsManager` to provide the active WebContents to the
// host UI, swapping from the overlay WebContents to the guest WebContents once
// the guest is connected and responsive.
class GlicWebContentsManagerImpl : public GlicWebContentsManager,
                                   public GlicOverlayContentsManager::Delegate {
 public:
  using GuestState = glic::GuestState;

  GlicWebContentsManagerImpl(Profile* profile,
                             GlicEnabling* enabling,
                             bool initially_hidden);
  ~GlicWebContentsManagerImpl() override;
  GlicWebContentsManagerImpl(const GlicWebContentsManagerImpl&) = delete;
  GlicWebContentsManagerImpl& operator=(const GlicWebContentsManagerImpl&) =
      delete;

  // GlicWebContentsManager implementation:
  void AttachToHost(Host* host) override;
  void AttachModalDialogManagerDelegate(
      ScopedModalDialogManagerDelegate& delegate) override;
  void SetVisibility(content::Visibility visibility) override;
  content::WebContents* active_web_contents() const override;
  bool IsShowingNativeLoading() const override;
  void OnPanelSizeChanged() override;
  base::CallbackListSubscription RegisterNativeLoadingChangedCallback(
      NativeLoadingChangedCallback callback) override;
  content::WebContents* overlay_contents() const override;
  content::WebContents* guest_contents() const override;
  std::optional<GuestState> GetGuestState() const override;
  base::CallbackListSubscription RegisterWebContentsChangedCallback(
      WebContentsChangedCallback callback) override;
  GlicGuestContentsManager& guest_contents_manager() override;
  bool ShouldReloadOnShow() const override;
  bool IsCrashed() const override;
  void Zoom(mojom::ZoomAction zoom_action, ZoomSource source) override;
  void SetErrorCallback(base::RepeatingClosure callback) override;

  // GlicOverlayContentsManager::Delegate implementation:
  void OnOverlayResized(const gfx::Size& size) override;
  void OnOverlayUserInteraction() override;
  void OnOverlayRetryClicked() override;
  void OnOverlaySignInClicked() override;
  void OnOverlayClosePanelClicked() override;
  void OnOverlayShowErrorClicked() override;
  void OnOverlayProviderSwitchNoticeContinueClicked() override;
  void OnOverlayAssistantChoiceAcceptClicked() override;
  void OnOverlayAssistantChoiceDeclineClicked() override;

  // Lifecycle display states of the container.
  enum class DisplayState {
    // In warming pool, guest loading in background, overlay not created.
    kWarming,
    // Attached to Host, but hidden; overlay not created.
    kAttachedHidden,
    // Visible to user, guest not yet ready; native loading placeholder is
    // showing and WebUI overlay is not created.
    kShowingNativeLoading,
    // Visible to user, guest is ready and attached to the view, but the native
    // loading placeholder remains visible until the guest commits a frame (or
    // the hold timer expires).
    kRevealingGuest,
    // Visible to user, guest not yet ready or error active; overlay is created
    // and showing.
    kShowingOverlay,
    // Guest connected and active; overlay is destroyed.
    kShowingGuest,
  };

  DisplayState state() const { return state_; }

  Profile* profile() const { return profile_; }

  // Transitions the manager into an error state, showing the corresponding
  // error panel on the overlay UI. If warming in the background or hidden,
  // the error is recorded without creating the overlay WebContents until shown.
  //
  // `error_type` selects the panel to render; `reason` records why the client
  // failed. They are separate arguments because several distinct causes share
  // the generic ErrorPanelType::kError panel, and callers are the only ones
  // that still know which cause applies. Requiring both means a new error path
  // cannot be added without deciding how it is reported.
  void SetErrorState(mojom::ErrorPanelType error_type,
                     const ClientLoadError& error);

  // Clears any active error state from the overlay UI and updates display
  // state.
  void ClearErrorState();

  std::optional<mojom::ErrorPanelType> error_type() const {
    const std::optional<GuestError>& error = ActiveError();
    return error ? std::optional(error->panel_type) : std::nullopt;
  }

  GuestState guest_state() const {
    return guest_manager_.guest_status()->state;
  }

  // Returns the Mojo page handler for the overlay UI, used for testing.
  mojom::GlicOverlayPageHandler* GetOverlayPageHandlerForTesting();

  mojom::OverlayStatePtr GetOverlayStateForTesting() {
    return overlay_manager_.DetermineOverlayState();
  }

  mojom::LoadingStyle GetLoadingStyleForTesting() {
    mojom::OverlayStatePtr state = GetOverlayStateForTesting();
    if (state && state->is_loading()) {
      return state->get_loading();
    }
    return mojom::LoadingStyle::kSidePanel;
  }

  const base::OneShotTimer& overlay_deletion_timer_for_testing() const {
    return overlay_deletion_timer_;
  }

  base::OneShotTimer& loading_timer_for_testing() {
    return guest_manager_.loading_timer_for_testing();
  }

  base::OneShotTimer& unconnected_hibernation_timer_for_testing() {
    return unconnected_hibernation_timer_;
  }

  base::OneShotTimer& reveal_hold_timer_for_testing() {
    return reveal_hold_timer_;
  }

 private:
  class Metrics;
  // Ensures that the overlay WebContents exists and returns it.
  content::WebContents* EnsureOverlayContents();

  // Destroys the overlay WebContents to reclaim memory once the guest is ready.
  void DestroyOverlayContents();

  // Schedules deletion of the overlay WebContents after `delay`. If a deletion
  // is already pending, this replaces/reschedules it. Shortcuts if no overlay
  // exists.
  void ScheduleOverlayDeletion(base::TimeDelta delay);

  // Cancels any scheduled overlay deletion.
  void CancelOverlayDeletion();

  // Notifies registered subscribers that the active WebContents has changed
  // (e.g. when swapping between overlay and guest).
  void NotifyWebContentsChanged();

  // Returns the active error panel, giving `blocking_error_` precedence over
  // guest errors.
  const std::optional<GuestError>& ActiveError() const;

  // Evaluates current visibility, guest readiness, and error state to determine
  // the desired display state.
  DisplayState CalculateDesiredState() const;

  // Returns the active `ClientLoadErrorReason` when the client is stuck in a
  // load failure state (`GuestState::kGuestError` maps to
  // `ClientLoadErrorReason::kGuestErrorPage`), or `std::nullopt` otherwise.
  std::optional<ClientLoadErrorReason> CurrentClientLoadErrorReason() const;

  // Reports `CurrentClientLoadErrorReason()` to the Host.
  void UpdateClientLoadFailed();

  // Re-evaluates and applies the desired display state, coordinating
  // transitions and cleaning up overlay resources.
  void UpdateDisplayState();
  void OnGuestStatusChanged(const GuestStatus& status);

  // Transitions the manager to `next_state`, coordinating overlay allocation,
  // destruction, and active WebContents change notifications.
  void TransitionTo(DisplayState next_state);

  // Used in `DisplayState::kRevealingGuest` with
  // `kGlicSyncGuestSizeBeforeReveal`. Asks the guest renderer to report when it
  // has committed a frame so the native loading placeholder can be hidden.
  void RequestRevealFrame();
  void OnRevealFrame(bool updated);
  void FinishReveal();

  void OnProfileReadyStateChanged();
  // Called when the attached host's provider change state changes because of
  // something the user did elsewhere, e.g. continued from the provider switch
  // notice in another instance.
  void OnProviderChangeStateChanged();
  void UpdateForProfileReadyState(bool is_initial);
  // Shows the relaunch panel if the attached host's instance was created with
  // a pending provider change, or the user chose the provider they aren't
  // latched to. Returns whether it did.
  bool MaybeSetPendingProviderChangeError();
  // Shows the assistant choice prompt if the attached host has one. Returns
  // whether it did.
  bool MaybeSetAssistantChoicePrompt();
  // Shows the provider switch notice if the attached host has one. Returns
  // whether it did.
  bool MaybeSetProviderSwitchNotice();
  // Shows the panel for a pending provider change, assistant choice prompt or
  // provider switch notice, if any, in that order of priority. These panels
  // take priority over profile and guest errors. Returns whether one is shown.
  bool MaybeShowProviderChangePanel();
  // Latches an owner-level blocking error (profile, policy, or provider
  // change) that supersedes guest errors and pauses guest bootstrap/timeouts.
  void SetBlockingError(GuestError error);
  // Whether a non-transient error panel (e.g. sign-in, disabled by admin, or a
  // provider change panel) is showing. Transient errors don't block the guest.
  bool HasNonTransientError() const;
  void OnHibernationTimerExpired();

  raw_ptr<Profile> profile_;
  raw_ptr<GlicEnabling> enabling_ = nullptr;
  raw_ptr<Host> host_ = nullptr;
  std::unique_ptr<Metrics> metrics_;

  // Owner-level non-transient blocking error (pending provider change,
  // assistant choice prompt, provider switch notice, or non-transient profile
  // ready-state error). Takes precedence over guest errors.
  ObservableValue<std::optional<GuestError>> blocking_error_;

  GlicGuestContentsManager guest_manager_;
  GlicOverlayContentsManager overlay_manager_;

  // Current display lifecycle state.
  DisplayState state_ = DisplayState::kWarming;

  // True if Glic is currently visible to the user.
  bool is_visible_ = false;

  // Bounds how long `DisplayState::kRevealingGuest` keeps the native loading
  // placeholder up while waiting for the guest's first frame.
  base::OneShotTimer reveal_hold_timer_;

  base::RepeatingCallbackList<void(content::WebContents*)>
      web_contents_changed_callbacks_;
  base::RepeatingCallbackList<void(bool)> native_loading_changed_callbacks_;

  base::OneShotTimer overlay_deletion_timer_;
  base::OneShotTimer unconnected_hibernation_timer_;
  base::RepeatingClosure error_callback_;

  // Subscriptions declared after timers, callback lists, `overlay_manager_`,
  // and `guest_manager_` so callbacks disconnect before any state they
  // access is torn down.
  base::CallbackListSubscription blocking_error_subscription_;
  base::CallbackListSubscription guest_status_subscription_;
  base::CallbackListSubscription profile_ready_subscription_;
  base::CallbackListSubscription provider_change_state_subscription_;
  base::CallbackListSubscription sign_in_completed_subscription_;

  base::WeakPtrFactory<GlicWebContentsManagerImpl> reveal_frame_weak_factory_{
      this};
  base::WeakPtrFactory<GlicWebContentsManagerImpl> weak_ptr_factory_{this};
};

inline std::ostream& operator<<(
    std::ostream& os,
    GlicWebContentsManagerImpl::DisplayState state) {
  switch (state) {
    case GlicWebContentsManagerImpl::DisplayState::kWarming:
      return os << "kWarming";
    case GlicWebContentsManagerImpl::DisplayState::kAttachedHidden:
      return os << "kAttachedHidden";
    case GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading:
      return os << "kShowingNativeLoading";
    case GlicWebContentsManagerImpl::DisplayState::kRevealingGuest:
      return os << "kRevealingGuest";
    case GlicWebContentsManagerImpl::DisplayState::kShowingOverlay:
      return os << "kShowingOverlay";
    case GlicWebContentsManagerImpl::DisplayState::kShowingGuest:
      return os << "kShowingGuest";
  }
}

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_MANAGER_IMPL_H_
