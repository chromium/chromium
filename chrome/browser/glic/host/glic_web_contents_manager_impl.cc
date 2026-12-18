// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/host/glic_provider_change_state.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/guest_util_internal.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/size.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/widget/scoped_modal_dialog_manager_delegate.h"
#endif

namespace glic {

namespace {
constexpr base::TimeDelta kHibernateDisconnectedClientDelay = base::Seconds(20);

// The relaunch panel variant for `pending_change`. `prior_user` is whether
// the user had already used the latched provider.
mojom::ErrorPanelType ErrorForPendingProviderChange(
    GlicProviderChange pending_change,
    bool prior_user) {
  switch (pending_change) {
    case GlicProviderChange::kGeminiToGeic:
      return prior_user
                 ? mojom::ErrorPanelType::
                       kPendingProviderChangeGeminiToGeicPriorUser
                 : mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeic;
    case GlicProviderChange::kGeicToGemini:
      return mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini;
    case GlicProviderChange::kGeicToOtherGeic:
      return mojom::ErrorPanelType::kPendingProviderChangeGeicToOtherGeic;
    case GlicProviderChange::kNone:
      NOTREACHED();
  }
}

// The user-initiated relaunch panel variant for `choice`, or nullopt if none.
std::optional<mojom::ErrorPanelType> ErrorForAssistantChoiceRelaunch(
    AssistantChoiceState choice) {
  switch (choice) {
    case AssistantChoiceState::kRelaunchToGeminiEnterprise:
      return mojom::ErrorPanelType::
          kPendingProviderChangeGeminiToGeicUserInitiated;
    case AssistantChoiceState::kRelaunchToGemini:
      return mojom::ErrorPanelType::
          kPendingProviderChangeGeicToGeminiUserInitiated;
    case AssistantChoiceState::kNone:
    case AssistantChoiceState::kPrompt:
      return std::nullopt;
  }
}

// The provider switch notice variant for `notice`, or nullopt if there's none.
std::optional<mojom::ErrorPanelType> ErrorForProviderSwitchNotice(
    GlicProviderChange notice) {
  switch (notice) {
    case GlicProviderChange::kGeminiToGeic:
      return mojom::ErrorPanelType::kProviderSwitchNoticeGeminiToGeic;
    case GlicProviderChange::kGeicToGemini:
      return mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini;
    case GlicProviderChange::kGeicToOtherGeic:
      return mojom::ErrorPanelType::kProviderSwitchNoticeGeicToOtherGeic;
    case GlicProviderChange::kNone:
      return std::nullopt;
  }
}

std::optional<mojom::ErrorPanelType> ErrorForProfileReadyState(
    mojom::ProfileReadyState ready_state) {
  switch (ready_state) {
    case mojom::ProfileReadyState::kReady:
      return std::nullopt;
    case mojom::ProfileReadyState::kSignInRequired:
      return mojom::ErrorPanelType::kSignIn;
    case mojom::ProfileReadyState::kIneligibleAccount:
      return mojom::ErrorPanelType::kIneligibleAccount;
    case mojom::ProfileReadyState::kLocationMismatch:
      return mojom::ErrorPanelType::kLocationMismatch;
    case mojom::ProfileReadyState::kDisabledByAdmin:
      return mojom::ErrorPanelType::kDisabledByAdmin;
    case mojom::ProfileReadyState::kIneligible:
    case mojom::ProfileReadyState::kUnknownError:
      return mojom::ErrorPanelType::kUnavailable;
  }
}

// Maps ProfileReadyState to ClientLoadErrorReason. Only called when
// ErrorForProfileReadyState() returns an error.
ClientLoadErrorReason ReasonForProfileReadyState(
    mojom::ProfileReadyState ready_state) {
  switch (ready_state) {
    case mojom::ProfileReadyState::kReady:
      NOTREACHED();
    case mojom::ProfileReadyState::kSignInRequired:
      return ClientLoadErrorReason::kSignIn;
    case mojom::ProfileReadyState::kIneligibleAccount:
      return ClientLoadErrorReason::kIneligibleAccount;
    case mojom::ProfileReadyState::kLocationMismatch:
      return ClientLoadErrorReason::kLocationMismatch;
    case mojom::ProfileReadyState::kDisabledByAdmin:
      return ClientLoadErrorReason::kDisabledByAdmin;
    case mojom::ProfileReadyState::kIneligible:
    case mojom::ProfileReadyState::kUnknownError:
      return ClientLoadErrorReason::kUnavailable;
  }
}

const char* ErrorPanelTypeToHistogramSuffix(mojom::ErrorPanelType error_type) {
  switch (error_type) {
    case mojom::ErrorPanelType::kOffline:
      return "Offline";
    case mojom::ErrorPanelType::kError:
      return "Error";
    case mojom::ErrorPanelType::kUnavailable:
      return "Unavailable";
    case mojom::ErrorPanelType::kIneligibleAccount:
      return "IneligibleAccount";
    case mojom::ErrorPanelType::kDisabledByAdmin:
    case mojom::ErrorPanelType::kDisabledByAdminWithLink:
      return "DisabledByAdmin";
    case mojom::ErrorPanelType::kSignIn:
      return "SignIn";
    case mojom::ErrorPanelType::kLocationMismatch:
      return "LocationMismatch";
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeic:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToOtherGeic:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicUserInitiated:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToGeminiUserInitiated:
      return "PendingProviderChange";
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeminiToGeic:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToOtherGeic:
      return "ProviderSwitchNotice";
    case mojom::ErrorPanelType::kAssistantChoice:
      return "AssistantChoice";
  }
}

}  // namespace

class GlicWebContentsManagerImpl::Metrics {
 public:
  explicit Metrics(Profile* profile) : metric_reporter_(profile) {}

  void Update(DisplayState state,
              std::optional<mojom::ErrorPanelType> error_type) {
    const bool is_overlay_or_loading =
        state == DisplayState::kShowingOverlay ||
        state == DisplayState::kShowingNativeLoading ||
        state == DisplayState::kRevealingGuest;
    const bool is_loading = is_overlay_or_loading && !error_type.has_value();
    const std::optional<mojom::ErrorPanelType> visible_error =
        is_overlay_or_loading ? error_type : std::nullopt;

    // 1. Total overlay/placeholder duration (spans loading <-> error).
    if (is_overlay_or_loading) {
      if (!total_overlay_timer_) {
        total_overlay_timer_.emplace();
      }
    } else if (total_overlay_timer_) {
      metric_reporter_.RecordCustomTimes(
          "Overlay.DisplayDuration", total_overlay_timer_->Elapsed(),
          base::Milliseconds(1), base::Seconds(60), 50);
      total_overlay_timer_.reset();
    }

    // 2. Loading duration.
    if (is_loading) {
      if (!loading_timer_) {
        loading_timer_.emplace();
      }
    } else if (loading_timer_) {
      const char* histogram =
          state == DisplayState::kShowingGuest
              ? "Overlay.DisplayDuration.LoadingAndCompleted"
              : "Overlay.DisplayDuration.Loading";
      metric_reporter_.RecordCustomTimes(histogram, loading_timer_->Elapsed(),
                                         base::Milliseconds(1),
                                         base::Seconds(60), 50);
      loading_timer_.reset();
    }

    // 3. Error duration (also handles changing from one ErrorPanelType to
    // another).
    if (visible_error != active_error_type_) {
      if (active_error_type_ && error_timer_) {
        metric_reporter_.RecordLongTimes(
            base::StrCat(
                {"Overlay.DisplayDuration.",
                 ErrorPanelTypeToHistogramSuffix(*active_error_type_)}),
            error_timer_->Elapsed());
      }
      active_error_type_ = visible_error;
      if (active_error_type_) {
        error_timer_.emplace();
      } else {
        error_timer_.reset();
      }
    }
  }

 private:
  GlicMetricReporter metric_reporter_;
  std::optional<base::ElapsedTimer> total_overlay_timer_;
  std::optional<base::ElapsedTimer> loading_timer_;
  std::optional<base::ElapsedTimer> error_timer_;
  std::optional<mojom::ErrorPanelType> active_error_type_;
};

GlicWebContentsManagerImpl::GlicWebContentsManagerImpl(Profile* profile,
                                                       GlicEnabling* enabling,
                                                       bool initially_hidden)
    : profile_(profile),
      enabling_(enabling),
      metrics_(std::make_unique<Metrics>(profile)),
      guest_manager_(profile, initially_hidden, *this),
      overlay_manager_(profile,
                       this,
                       blocking_error_,
                       guest_manager_.guest_status()),
      blocking_error_subscription_(blocking_error_.AddObserver(
          this,
          &GlicWebContentsManagerImpl::UpdateDisplayState)),
      guest_status_subscription_(guest_manager_.guest_status().AddObserver(
          this,
          &GlicWebContentsManagerImpl::OnGuestStatusChanged)) {
  CHECK(enabling_);

  profile_ready_subscription_ =
      enabling_->RegisterProfileReadyStateChanged(base::BindRepeating(
          &GlicWebContentsManagerImpl::OnProfileReadyStateChanged,
          base::Unretained(this)));
  // Reload after GEiC sign-in completes if this instance is on the sign-in
  // panel, or is still loading (with no non-transient panel such as a
  // provider change prompt).
  sign_in_completed_subscription_ = RegisterGlicSignInCompletedCallback(
      profile_,
      base::BindRepeating(
          [](GlicWebContentsManagerImpl* self) {
            if (self->error_type() == mojom::ErrorPanelType::kSignIn ||
                (!self->HasNonTransientError() &&
                 self->guest_state() == GuestState::kLoading)) {
              self->guest_manager_.Load();
              self->ClearErrorState();
            }
          },
          base::Unretained(this)));

  UpdateForProfileReadyState(/*is_initial=*/true);
}

GlicWebContentsManagerImpl::~GlicWebContentsManagerImpl() = default;

content::WebContents* GlicWebContentsManagerImpl::guest_contents() const {
  return guest_manager_.web_client_contents();
}

content::WebContents* GlicWebContentsManagerImpl::overlay_contents() const {
  return overlay_manager_.web_contents();
}

mojom::GlicOverlayPageHandler*
GlicWebContentsManagerImpl::GetOverlayPageHandlerForTesting() {
  return overlay_manager_.GetPageHandlerForTesting();  // IN-TEST
}

void GlicWebContentsManagerImpl::OnOverlayResized(const gfx::Size& size) {
  guest_manager_.ApplySize(size);
}

void GlicWebContentsManagerImpl::OnOverlayUserInteraction() {
  if (host_) {
    host_->OnPanelUserInteraction();
  }
}

void GlicWebContentsManagerImpl::OnOverlayRetryClicked() {
  if (host_) {
    // Asynchronously request reload on the host so that Mojo message dispatch
    // and caller promises complete before this manager is destroyed.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Host::Reload, host_->GetWeakPtr()));
  }
}

void GlicWebContentsManagerImpl::OnOverlaySignInClicked() {
  StartGlicSignIn(
      profile_, overlay_contents() ? overlay_contents() : guest_contents(),
      base::BindOnce(
          [](base::WeakPtr<GlicWebContentsManagerImpl> self,
             base::WeakPtr<Host> host) {
            if (self) {
              if (self->error_type() == mojom::ErrorPanelType::kSignIn) {
                self->guest_manager_.Load();
                self->ClearErrorState();
              }
            } else if (host) {
              if (!host->IsAwake()) {
                host->Awaken();
              } else if (host->client_load_error_reason() ==
                         ClientLoadErrorReason::kSignIn) {
                host->Reload();
              }
            }
          },
          weak_ptr_factory_.GetWeakPtr(),
          host_ ? host_->GetWeakPtr() : nullptr));
}

void GlicWebContentsManagerImpl::OnOverlayClosePanelClicked() {
  if (host_) {
    host_->ClosePanel();
  }
}

void GlicWebContentsManagerImpl::OnOverlayShowErrorClicked() {
  if (!guest_contents() || guest_manager_.IsCrashed() ||
      HasNonTransientError()) {
    return;
  }
  guest_manager_.ShowGuestForError();
}

void GlicWebContentsManagerImpl::
    OnOverlayProviderSwitchNoticeContinueClicked() {
  if (!host_ || host_->provider_change_state().provider_switch_notice() ==
                    GlicProviderChange::kNone) {
    return;
  }
  host_->provider_change_state().AcknowledgeProviderSwitchNotice();
  // The profile's ready state hasn't changed. Re-decide what to show now that
  // the notice is gone: a profile error if there is one, else the client.
  UpdateForProfileReadyState(/*is_initial=*/true);
}

void GlicWebContentsManagerImpl::OnOverlayAssistantChoiceAcceptClicked() {
  if (!host_) {
    return;
  }
  // Updates every instance, including this one, through
  // `OnProviderChangeStateChanged()`.
  host_->provider_change_state().AcceptAssistantChoice();
}

void GlicWebContentsManagerImpl::OnOverlayAssistantChoiceDeclineClicked() {
  if (!host_) {
    return;
  }
  // Updates every instance, including this one, through
  // `OnProviderChangeStateChanged()`.
  host_->provider_change_state().DeclineAssistantChoice();
}

content::WebContents* GlicWebContentsManagerImpl::EnsureOverlayContents() {
  return overlay_manager_.EnsureWebContents();
}

void GlicWebContentsManagerImpl::DestroyOverlayContents() {
  CancelOverlayDeletion();
  overlay_manager_.DestroyWebContents();
}

void GlicWebContentsManagerImpl::ScheduleOverlayDeletion(
    base::TimeDelta delay) {
  if (!overlay_contents()) {
    return;
  }
  overlay_deletion_timer_.Start(
      FROM_HERE, delay,
      base::BindOnce(&GlicWebContentsManagerImpl::DestroyOverlayContents,
                     weak_ptr_factory_.GetWeakPtr()));
}

void GlicWebContentsManagerImpl::CancelOverlayDeletion() {
  overlay_deletion_timer_.Stop();
}

void GlicWebContentsManagerImpl::AttachToHost(Host* host) {
  CHECK(!host_);
  host_ = host;
  provider_change_state_subscription_ =
      host_->provider_change_state().AddChangedCallback(base::BindRepeating(
          &GlicWebContentsManagerImpl::OnProviderChangeStateChanged,
          base::Unretained(this)));

  // A pending provider change, assistant choice prompt or provider switch
  // notice takes priority over an error set before the contents were attached,
  // which describes the latched provider.
  if (!MaybeShowProviderChangePanel()) {
    if (const std::optional<GuestError>& error = ActiveError()) {
      host_->ClientLoadErrorOccurred(error->error);
    }
  }

  guest_manager_.AttachToHost(host);
  overlay_manager_.ObservePanelState(host->instance().GetPanelState());
  // Move from warming pool state to attached-hidden state.
  UpdateDisplayState();
}

void GlicWebContentsManagerImpl::AttachModalDialogManagerDelegate(
    ScopedModalDialogManagerDelegate& delegate) {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* overlay = overlay_manager_.web_contents()) {
    delegate.AddWebContents(overlay);
  }
  if (auto* guest = guest_contents()) {
    delegate.AddWebContents(guest);
  }
#endif
}

base::CallbackListSubscription
GlicWebContentsManagerImpl::RegisterWebContentsChangedCallback(
    WebContentsChangedCallback callback) {
  return web_contents_changed_callbacks_.Add(std::move(callback));
}

bool GlicWebContentsManagerImpl::IsShowingNativeLoading() const {
  return state_ == DisplayState::kShowingNativeLoading ||
         state_ == DisplayState::kRevealingGuest;
}

void GlicWebContentsManagerImpl::OnPanelSizeChanged() {
  if (!base::FeatureList::IsEnabled(features::kGlicSyncGuestSizeBeforeReveal) ||
      !guest_contents()) {
    return;
  }
  if (state_ == DisplayState::kShowingNativeLoading) {
    guest_manager_.ApplySize(gfx::Size());
  } else if (state_ == DisplayState::kRevealingGuest) {
    // The guest is already attached to the panel's view, which sizes it. Wait
    // for a frame at the new size while keeping the existing hold timer.
    RequestRevealFrame();
  }
}

void GlicWebContentsManagerImpl::RequestRevealFrame() {
  reveal_frame_weak_factory_.InvalidateWeakPtrs();
  content::RenderFrameHost* rfh =
      guest_contents() ? guest_contents()->GetPrimaryMainFrame() : nullptr;
  if (!rfh || !rfh->IsRenderFrameLive()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&GlicWebContentsManagerImpl::FinishReveal,
                                  reveal_frame_weak_factory_.GetWeakPtr()));
    return;
  }
  // Post the completion so a synchronous `updated=false` fallback inside
  // `RenderWidgetHostImpl::InsertVisualStateCallback()` cannot re-enter resize
  // or transition handling.
  rfh->InsertVisualStateCallback(base::BindPostTaskToCurrentDefault(
      base::BindOnce(&GlicWebContentsManagerImpl::OnRevealFrame,
                     reveal_frame_weak_factory_.GetWeakPtr())));
}

void GlicWebContentsManagerImpl::OnRevealFrame(bool updated) {
  FinishReveal();
}

void GlicWebContentsManagerImpl::FinishReveal() {
  reveal_hold_timer_.Stop();
  reveal_frame_weak_factory_.InvalidateWeakPtrs();
  if (state_ == DisplayState::kRevealingGuest) {
    UpdateDisplayState();
  }
}

base::CallbackListSubscription
GlicWebContentsManagerImpl::RegisterNativeLoadingChangedCallback(
    NativeLoadingChangedCallback callback) {
  return native_loading_changed_callbacks_.Add(std::move(callback));
}

std::optional<GuestState> GlicWebContentsManagerImpl::GetGuestState() const {
  return guest_state();
}

GlicGuestContentsManager& GlicWebContentsManagerImpl::guest_contents_manager() {
  return guest_manager_;
}

bool GlicWebContentsManagerImpl::ShouldReloadOnShow() const {
  if (IsCrashed()) {
    return true;
  }
  if (const std::optional<GuestError>& error = ActiveError()) {
    return error->is_transient();
  }
  return guest_state() == GuestState::kGuestError;
}

bool GlicWebContentsManagerImpl::IsCrashed() const {
  return guest_manager_.IsCrashed() || overlay_manager_.IsCrashed();
}

void GlicWebContentsManagerImpl::Zoom(mojom::ZoomAction zoom_action,
                                      ZoomSource source) {
  guest_manager_.Zoom(zoom_action, source);
}

void GlicWebContentsManagerImpl::SetErrorCallback(
    base::RepeatingClosure callback) {
  error_callback_ = std::move(callback);
  // `GlicWebContentsWarmingPool::TakeContainer()` passes a null `callback` to
  // clear the warming pool's error handler; only post a task if a non-null
  // callback was registered.
  if (error_callback_ && ShouldReloadOnShow()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                             error_callback_);
  }
}

void GlicWebContentsManagerImpl::NotifyWebContentsChanged() {
  web_contents_changed_callbacks_.Notify(active_web_contents());
}

const std::optional<GuestError>& GlicWebContentsManagerImpl::ActiveError()
    const {
  return blocking_error_->has_value() ? blocking_error_.get()
                                      : guest_manager_.guest_status()->error;
}

GlicWebContentsManagerImpl::DisplayState
GlicWebContentsManagerImpl::CalculateDesiredState() const {
  if (!is_visible_) {
    return host_ ? DisplayState::kAttachedHidden : DisplayState::kWarming;
  }
  // When an overlay error is active, keep displaying the overlay UI regardless
  // of whether the guest client connects in the background.
  if (ActiveError().has_value()) {
    return DisplayState::kShowingOverlay;
  }
  if (guest_state() != GuestState::kLoading ||
      ShouldDisableLoadingOverlayForSsr(
          profile_, guest_manager_.guest_status()->main_page_loaded)) {
    if (state_ == DisplayState::kRevealingGuest &&
        reveal_hold_timer_.IsRunning()) {
      return DisplayState::kRevealingGuest;
    }
    if (state_ == DisplayState::kShowingNativeLoading &&
        base::FeatureList::IsEnabled(
            features::kGlicSyncGuestSizeBeforeReveal) &&
        guest_contents() && guest_contents()->GetPrimaryMainFrame() &&
        guest_contents()->GetPrimaryMainFrame()->IsRenderFrameLive()) {
      return DisplayState::kRevealingGuest;
    }
    return DisplayState::kShowingGuest;
  }
  if (features::IsGlicNativeLoadingPlaceholderEnabled()) {
    return DisplayState::kShowingNativeLoading;
  }
  return DisplayState::kShowingOverlay;
}

std::optional<ClientLoadErrorReason>
GlicWebContentsManagerImpl::CurrentClientLoadErrorReason() const {
  // Unresponsiveness is deliberately not included: the client is still
  // connected and can become responsive again without being reloaded.
  if (const std::optional<GuestError>& error = ActiveError()) {
    return error->error.reason;
  }
  if (guest_manager_.web_client_state() == mojom::WebClientState::kError) {
    return ClientLoadErrorReason::kClientError;
  }
  if (guest_state() == GuestState::kGuestError) {
    return ClientLoadErrorReason::kGuestErrorPage;
  }
  return std::nullopt;
}

void GlicWebContentsManagerImpl::UpdateClientLoadFailed() {
  if (!host_) {
    return;
  }
  if (std::optional<ClientLoadErrorReason> reason =
          CurrentClientLoadErrorReason()) {
    host_->SetClientLoadFailed(*reason);
  } else {
    host_->ClearClientLoadFailed();
  }
}

void GlicWebContentsManagerImpl::UpdateDisplayState() {
  UpdateClientLoadFailed();
  DisplayState desired = CalculateDesiredState();
  if (state_ != desired) {
    TransitionTo(desired);
  }
  metrics_->Update(state_, error_type());
}

void GlicWebContentsManagerImpl::OnGuestStatusChanged(
    const GuestStatus& status) {
  if (!blocking_error_->has_value() && status.error && host_) {
    host_->ClientLoadErrorOccurred(status.error->error);
  }
  UpdateDisplayState();
  if (!blocking_error_->has_value() && error_callback_ &&
      ShouldReloadOnShow()) {
    error_callback_.Run();
  }
}

void GlicWebContentsManagerImpl::TransitionTo(DisplayState next_state) {
  if (state_ == next_state) {
    return;
  }
  const DisplayState previous_state = state_;
  const bool was_native_loading = IsShowingNativeLoading();
  reveal_hold_timer_.Stop();
  reveal_frame_weak_factory_.InvalidateWeakPtrs();
  state_ = next_state;

  switch (state_) {
    case DisplayState::kWarming:
    case DisplayState::kAttachedHidden:
      // If the guest is already ready to display, immediately reclaim the
      // overlay. Otherwise debounce overlay deletion during transient hides
      // (e.g. tab switches).
      if (guest_state() != GuestState::kLoading && !ActiveError().has_value()) {
        ScheduleOverlayDeletion(base::Milliseconds(0));
      } else {
        ScheduleOverlayDeletion(base::Milliseconds(100));
      }
      break;

    case DisplayState::kShowingNativeLoading:
      // Notify native loading observers before `NotifyWebContentsChanged()`
      // clears `active_web_contents()` so embedders suppress inactive
      // placeholders and hide native web views prior to detaching
      // `WebContents`.
      if (!was_native_loading) {
        native_loading_changed_callbacks_.Notify(true);
      }
      // Do not call `EnsureOverlayContents()` for loading when the native
      // placeholder is active. Reclaim any prior error overlay immediately.
      ScheduleOverlayDeletion(base::Milliseconds(0));
      NotifyWebContentsChanged();
      if (base::FeatureList::IsEnabled(
              features::kGlicSyncGuestSizeBeforeReveal)) {
        guest_manager_.ApplySize(gfx::Size());
      }
      break;

    case DisplayState::kRevealingGuest:
      CancelOverlayDeletion();
      guest_manager_.ApplySize(gfx::Size());
      NotifyWebContentsChanged();
      ScheduleOverlayDeletion(base::Milliseconds(0));
      // Keep the native loading placeholder up until the attached guest commits
      // a frame at the panel's size, bounded by `reveal_hold_timer_` in case
      // the renderer is stalled.
      reveal_hold_timer_.Start(
          FROM_HERE, features::kGlicSyncGuestSizeBeforeRevealTimeout.Get(),
          base::BindOnce(&GlicWebContentsManagerImpl::FinishReveal,
                         weak_ptr_factory_.GetWeakPtr()));
      RequestRevealFrame();
      break;

    case DisplayState::kShowingOverlay:
      CancelOverlayDeletion();
      EnsureOverlayContents();
      NotifyWebContentsChanged();
      break;

    case DisplayState::kShowingGuest:
      CancelOverlayDeletion();
      if (previous_state != DisplayState::kRevealingGuest) {
        NotifyWebContentsChanged();
        // Destroy the loading overlay once the guest is ready and swapped.
        ScheduleOverlayDeletion(base::Milliseconds(0));
      }
      break;
  }

  // When leaving native loading, notify after attaching the replacement
  // `WebContents` (guest or error overlay) so embedders seamlessly transition.
  if (was_native_loading && !IsShowingNativeLoading()) {
    native_loading_changed_callbacks_.Notify(false);
  }

  // The guest is mounted only while it's the WebContents shown in the panel (as
  // opposed to the loading/error overlay WebContents or placeholder hold).
  guest_manager_.SetGuestMounted(state_ == DisplayState::kShowingGuest);
}

void GlicWebContentsManagerImpl::SetBlockingError(GuestError error) {
  CHECK(!error.is_transient());
  if (blocking_error_.get() == error) {
    return;
  }
  if (host_) {
    host_->ClientLoadErrorOccurred(error.error);
  }
  blocking_error_.Set(std::move(error));
  guest_manager_.SetBlocked(true);
  if (error_callback_ && ShouldReloadOnShow()) {
    error_callback_.Run();
  }
}

void GlicWebContentsManagerImpl::SetErrorState(mojom::ErrorPanelType error_type,
                                               const ClientLoadError& error) {
  GuestError guest_error{error_type, error};
  if (guest_error.is_transient()) {
    if (blocking_error_->has_value()) {
      return;
    }
    guest_manager_.SetGuestError(error_type, error);
    return;
  }
  SetBlockingError(std::move(guest_error));
}

void GlicWebContentsManagerImpl::ClearErrorState() {
  guest_manager_.ClearGuestError();
  const bool had_blocking_error = blocking_error_->has_value();
  blocking_error_.Set(std::nullopt);
  if (had_blocking_error) {
    guest_manager_.SetBlocked(false);
  }
  UpdateDisplayState();
}

void GlicWebContentsManagerImpl::UpdateForProfileReadyState(bool is_initial) {
  // A pending provider change takes priority over profile errors, since a
  // relaunch replaces the provider they describe. The assistant choice prompt
  // and the provider switch notice are shown before them too, until the user
  // responds.
  if (MaybeShowProviderChangePanel()) {
    return;
  }
  mojom::ProfileReadyState ready_state =
      GlicEnabling::GetProfileReadyState(profile_);
  if (std::optional<mojom::ErrorPanelType> error =
          ErrorForProfileReadyState(ready_state)) {
    GuestError next{*error,
                    {.reason = ReasonForProfileReadyState(ready_state)}};
    if (next.is_transient()) {
      // Transient profile errors (e.g. `kUnavailable`) live in `guest_status_`
      // so `blocking_error_` remains strictly non-transient. Since
      // `MaybeShowProviderChangePanel()` just returned false, any active
      // blocking error (such as a dismissed provider change panel or prior
      // profile error) no longer applies — clear it after latching the
      // transient error so we don't flash loading.
      const bool had_blocking_error = blocking_error_->has_value();
      if (had_blocking_error) {
        guest_manager_.ClearGuestError();
      }
      guest_manager_.SetGuestError(next.panel_type, next.error);
      if (had_blocking_error) {
        if (host_) {
          host_->ClientLoadErrorOccurred(next.error);
        }
        blocking_error_.Set(std::nullopt);
        guest_manager_.SetBlocked(false);
        if (error_callback_ && ShouldReloadOnShow()) {
          error_callback_.Run();
        }
      }
    } else {
      SetBlockingError(std::move(next));
    }
  } else if (is_initial || ActiveError().has_value()) {
    // Transitioned back to ready while showing an error, or initially ready;
    // ensure error state is cleared and load the guest. Reset the guest first,
    // so a guest that finished loading behind the error isn't briefly shown.
    guest_manager_.Load();
    ClearErrorState();
  }
}

bool GlicWebContentsManagerImpl::MaybeSetPendingProviderChangeError() {
  // A change the user initiated in the assistant choice prompt shows the
  // user-initiated copy. `pending_provider_change()` is `kNone` then.
  const std::optional<mojom::ErrorPanelType> choice_relaunch =
      host_ ? ErrorForAssistantChoiceRelaunch(
                  host_->provider_change_state().assistant_choice())
            : std::nullopt;
  if (choice_relaunch) {
    SetBlockingError(
        {*choice_relaunch,
         {.reason = ClientLoadErrorReason::kPendingProviderChange}});
    return true;
  }
  // Decided once per instance, when its host is created. Contents that aren't
  // attached to a host yet (e.g. warmed) load normally until they attach.
  GlicProviderChange pending_change =
      host_ ? host_->provider_change_state().pending_provider_change()
            : GlicProviderChange::kNone;
  if (pending_change == GlicProviderChange::kNone) {
    return false;
  }
  SetBlockingError(
      {ErrorForPendingProviderChange(
           pending_change,
           host_->provider_change_state().onboarded_to_latched_provider()),
       {.reason = ClientLoadErrorReason::kPendingProviderChange}});
  return true;
}

bool GlicWebContentsManagerImpl::MaybeSetProviderSwitchNotice() {
  const std::optional<mojom::ErrorPanelType> error =
      host_ ? ErrorForProviderSwitchNotice(
                  host_->provider_change_state().provider_switch_notice())
            : std::nullopt;
  if (!error) {
    return false;
  }
  SetBlockingError(
      {*error, {.reason = ClientLoadErrorReason::kProviderSwitchNotice}});
  return true;
}

bool GlicWebContentsManagerImpl::MaybeSetAssistantChoicePrompt() {
  if (!host_ || host_->provider_change_state().assistant_choice() !=
                    AssistantChoiceState::kPrompt) {
    return false;
  }
  SetBlockingError({mojom::ErrorPanelType::kAssistantChoice,
                    {.reason = ClientLoadErrorReason::kAssistantChoicePrompt}});
  return true;
}

bool GlicWebContentsManagerImpl::MaybeShowProviderChangePanel() {
  return MaybeSetPendingProviderChangeError() ||
         MaybeSetAssistantChoicePrompt() || MaybeSetProviderSwitchNotice();
}

bool GlicWebContentsManagerImpl::HasNonTransientError() const {
  const std::optional<GuestError>& error = ActiveError();
  return error.has_value() && !error->is_transient();
}

void GlicWebContentsManagerImpl::OnProfileReadyStateChanged() {
  UpdateForProfileReadyState(/*is_initial=*/false);
}

void GlicWebContentsManagerImpl::OnProviderChangeStateChanged() {
  // Moves between provider change panels (e.g. prompt to relaunch), or loads
  // the client if a notice, choice prompt, or relaunch panel was cleared.
  UpdateForProfileReadyState(/*is_initial=*/false);
}

void GlicWebContentsManagerImpl::SetVisibility(content::Visibility visibility) {
  is_visible_ = (visibility == content::Visibility::VISIBLE);
  // Don't keep hidden guest contents, if they're not in a good state. Check on
  // delay after hide.
  if (is_visible_) {
    unconnected_hibernation_timer_.Stop();
  } else {
    unconnected_hibernation_timer_.Start(
        FROM_HERE,
        std::max(kHibernateDisconnectedClientDelay, GetMaxLoadingTime()), this,
        &GlicWebContentsManagerImpl::OnHibernationTimerExpired);
  }

  // Update the guest WebContents visibility before `UpdateDisplayState()` so
  // that if transitioning to `kShowingGuest` requests a visual state callback
  // (`InsertVisualStateCallback`) on an already-warmed guest, its
  // `RenderWidgetHost` is already visible and ready to produce a frame.
  guest_manager_.SetVisibility(visibility);
  // Re-evaluate display state on visibility change (swaps to guest/overlay
  // when visible, or tears down/debounces overlay when hidden).
  UpdateDisplayState();

  overlay_manager_.SetVisibility(visibility);
  if (guest_state() == GuestState::kLoading && is_visible_ &&
      overlay_contents() && overlay_contents()->GetRenderWidgetHostView()) {
    gfx::Size size =
        overlay_contents()->GetRenderWidgetHostView()->GetVisibleViewportSize();
    if (!size.IsEmpty()) {
      guest_manager_.ApplySize(size);
    }
  }
}

content::WebContents* GlicWebContentsManagerImpl::active_web_contents() const {
  switch (state_) {
    case DisplayState::kShowingGuest:
    case DisplayState::kRevealingGuest:
      return guest_contents();
    case DisplayState::kShowingOverlay:
      return overlay_contents();
    case DisplayState::kShowingNativeLoading:
    case DisplayState::kAttachedHidden:
    case DisplayState::kWarming:
      return nullptr;
  }
}

void GlicWebContentsManagerImpl::OnHibernationTimerExpired() {
  if (!host_ || host_->IsWebClientConnected()) {
    return;
  }
  // Route through the instance so eligibility stays unified, any active
  // embedder is deactivated, and in-flight show-only invocations are cancelled
  // rather than stranded. May destroy `this` when it returns true.
  if (!host_->instance_delegate().HibernateIfEligible(
          GlicHibernationReason::kDisconnectedClient)) {
    unconnected_hibernation_timer_.Start(
        FROM_HERE,
        std::max(kHibernateDisconnectedClientDelay, GetMaxLoadingTime()), this,
        &GlicWebContentsManagerImpl::OnHibernationTimerExpired);
  }
}

}  // namespace glic
