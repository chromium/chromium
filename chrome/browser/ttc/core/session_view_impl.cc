// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/session_view_impl.h"

#include <memory>
#include <utility>

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hold_to_speak_controller.h"
#include "chrome/browser/ttc/core/hotl/hotl_sound_player.h"
#include "chrome/browser/ttc/core/overlay_controller.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_view_delegate.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/voice/hotkeys/application_hotkey_registration_delegate.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/ttc/app/public/session_journal.h"
#include "content/public/browser/web_contents.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "chrome/browser/ttc/core/mic_privacy_indicator_chromeos.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace ttc {

ToastId GetToastIdForError(ErrorCode error) {
  switch (error) {
    case ErrorCode::kUnknown:
    case ErrorCode::kRateLimited:
    case ErrorCode::kInternalBackendError:
    case ErrorCode::kSessionExpired:
    case ErrorCode::kOptimizationGuideUnavailable:
    case ErrorCode::kExecutionSessionCreationFailed:
    case ErrorCode::kAudioUnknownError:
    case ErrorCode::kSetupTimeout:
      return ToastId::kTtcGenericError;

    case ErrorCode::kSafetyBlocked:
      return ToastId::kTtcSafetyBlockedError;

    case ErrorCode::kAudioNoMicrophoneDetected:
    case ErrorCode::kAudioMicrophoneInUse:
      return ToastId::kTtcNoMicrophoneError;

    case ErrorCode::kInactivityTimeout:
      return ToastId::kTtcInactivityTimeout;

    case ErrorCode::kPermissionDenied:
      return ToastId::kTtcPermissionDenied;
  }

  NOTREACHED();
}

ToastId GetToastIdForSpeakerVolumeWarning(SpeakerVolumeWarning warning) {
  switch (warning) {
    case SpeakerVolumeWarning::kMuted:
      return ToastId::kTtcSpeakerMuted;
    case SpeakerVolumeWarning::kLow:
      return ToastId::kTtcSpeakerVolumeLow;
  }
  NOTREACHED();
}

SessionViewImpl::SessionViewImpl(SessionViewDelegate& delegate)
    : SessionView(delegate) {
  overlay_controller_ =
      std::make_unique<OverlayController>(*delegate.GetProfile(), *this);
  if (base::FeatureList::IsEnabled(kTtcHoldToSpeak)) {
    hold_to_speak_controller_ = std::make_unique<HoldToSpeakController>(
        delegate,
        std::make_unique<voice::ApplicationHotkeyRegistrationDelegate>(
            *delegate.GetProfile()),
        *overlay_controller_);
  }
#if BUILDFLAG(IS_CHROMEOS)
  mic_privacy_indicator_ = std::make_unique<MicPrivacyIndicator>();
#endif  // BUILDFLAG(IS_CHROMEOS)
}

SessionViewImpl::~SessionViewImpl() = default;

void SessionViewImpl::OnError(ErrorCode error) {
  ShowToast(GetToastIdForError(error));
}

void SessionViewImpl::OnUserAudioLevelUpdate(float audio_level) {
  audio_level_callbacks_.Notify(audio_level);
}

void SessionViewImpl::OnMicCaptureChanged(bool capturing) {
#if BUILDFLAG(IS_CHROMEOS)
  mic_privacy_indicator_->SetCapturing(capturing);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void SessionViewImpl::OnSystemMicMuteChanged(bool muted, bool at_stream_start) {
  if (!muted) {
    return;
  }
#if BUILDFLAG(IS_CHROMEOS)
  // Without the video conference tray, ChromeOS notifies the user itself when
  // a stream opens muted. The tray's own nudge never sees TTC's stream.
  if (at_stream_start && !ash::features::IsVideoConferenceEnabled()) {
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  ShowToast(ToastId::kTtcMicrophoneMuted);
}

void SessionViewImpl::OnSpeakerVolumeWarning(SpeakerVolumeWarning warning) {
  ShowToast(GetToastIdForSpeakerVolumeWarning(warning));
}

void SessionViewImpl::OnPointerLocationsReported(
    base::span<const gfx::Point> points) {
  // `points` are relative to these contents.
  if (content::WebContents* contents =
          delegate().GetVoiceFocusedWebContents()) {
    overlay_controller_->ShowPointerMarks(*contents, points);
  }
}

void SessionViewImpl::OnPageRestricted(PageRestrictionReason reason) {
  ShowToast(ToastId::kTtcPageRestricted);
}

void SessionViewImpl::OnHotlConfirmationRequested(
    const HotlConfirmationArgs& args) {
  const bool shown = overlay_controller_->ShowConfirmation(args);
  delegate().GetJournal().Log(
      "TtcHotlPromptShown",
      actor::JournalDetailsBuilder().Add("shown", shown).Build());
  if (shown) {
    PlayHotlAttentionChime();
    delegate().GetJournal().Log("TtcHotlChimePlayed", {});
  } else {
    delegate().AnswerHotlConfirmationAsync(/*approved=*/false);
  }
}

void SessionViewImpl::OnHotlConfirmationEnded() {
  overlay_controller_->HideConfirmation();
  delegate().GetJournal().Log("TtcHotlPromptHidden", {});
}

void SessionViewImpl::EndSessionAsync() {
  delegate().EndSessionAsync();
}

base::CallbackListSubscription SessionViewImpl::RegisterAudioLevelCallback(
    base::RepeatingCallback<void(float)> callback) {
  return audio_level_callbacks_.Add(std::move(callback));
}

void SessionViewImpl::ToggleMicMuted() {
  delegate().SetMicMuted(!delegate().IsMicMuted());
}

bool SessionViewImpl::CanSaveDebugTrace() const {
  return delegate().CanSaveDebugTrace();
}

void SessionViewImpl::SaveDebugTrace() {
  delegate().SaveDebugTrace();
}

void SessionViewImpl::AnswerHotlConfirmationAsync(bool approved) {
  delegate().AnswerHotlConfirmationAsync(approved);
}

bool SessionViewImpl::IsPinnedToToolbar() const {
  return CHECK_DEREF(PinnedToolbarActionsModel::Get(delegate().GetProfile()))
      .Contains(kActionTtcToolbar);
}

void SessionViewImpl::SetPinnedToToolbar(bool pinned) {
  CHECK_DEREF(PinnedToolbarActionsModel::Get(delegate().GetProfile()))
      .UpdatePinnedState(kActionTtcToolbar, pinned);
}

void SessionViewImpl::OnUiStateChanged(UiState state) {
  overlay_controller_->ApplyUiState(state);
}

void SessionViewImpl::ShowToast(ToastId toast_id) {
  if (ToastController* toast_controller =
          ToastController::From(delegate().GetBrowserWindowInterface())) {
    toast_controller->MaybeShowToast(ToastParams(toast_id));
  }
}

}  // namespace ttc
