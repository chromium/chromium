// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SESSION_VIEW_IMPL_H_
#define CHROME_BROWSER_TTC_CORE_SESSION_VIEW_IMPL_H_

#include <memory>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "build/build_config.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_view.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/warning_codes.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/views/ttc/ttc_view_delegate.h"
#include "components/ttc/app/public/error_codes.h"

namespace gfx {
class Point;
}  // namespace gfx

namespace ttc {

struct HotlConfirmationArgs;
class HoldToSpeakController;
class MicPrivacyIndicator;
class OverlayController;
class SessionViewDelegate;

ToastId GetToastIdForError(ErrorCode error);
ToastId GetToastIdForWarning(WarningCode warning);

class SessionViewImpl : public SessionView, public TtcViewDelegate {
 public:
  explicit SessionViewImpl(SessionViewDelegate& delegate);
  ~SessionViewImpl() override;
  SessionViewImpl(const SessionViewImpl&) = delete;
  SessionViewImpl& operator=(const SessionViewImpl&) = delete;

  // SessionController::Observer:
  void OnError(ErrorCode error) override;
  void OnWarning(WarningCode warning) override;
  void OnUserAudioLevelUpdate(float audio_level) override;
  void OnMicCaptureChanged(bool capturing) override;
  void OnSystemMicMuteChanged(bool muted, bool at_stream_start) override;
  void OnPointerLocationsReported(base::span<const gfx::Point> points) override;
  void OnPageRestricted(PageRestrictionReason reason) override;

  // HotlObserver:
  void OnHotlConfirmationRequested(const HotlConfirmationArgs& args) override;
  void OnHotlConfirmationEnded() override;

  // TtcViewDelegate:
  void EndSessionAsync() override;
  base::CallbackListSubscription RegisterAudioLevelCallback(
      base::RepeatingCallback<void(float)> callback) override;
  void ToggleMicMuted() override;
  bool CanSaveDebugTrace() const override;
  void SaveDebugTrace() override;
  void AnswerHotlConfirmationAsync(bool approved) override;
  bool IsPinnedToToolbar() const override;
  void SetPinnedToToolbar(bool pinned) override;

  OverlayController& overlay_controller_for_testing() {
    return *overlay_controller_;
  }
  HoldToSpeakController* hold_to_speak_controller_for_testing() {
    return hold_to_speak_controller_.get();
  }

 private:
  // SessionView:
  void OnUiStateChanged(UiState state) override;

  // Shows `toast_id` in the window the session is in.
  void ShowToast(ToastId toast_id);

  // The views that show the audio level subscribe to it here.
  base::RepeatingCallbackList<void(float)> audio_level_callbacks_;

  // Owns the UI the session shows on top of the browser window.
  std::unique_ptr<OverlayController> overlay_controller_;

  // Null unless kTtcHoldToSpeak is enabled. Declared after
  // `overlay_controller_`, which it registers its hotkey with, so that it is
  // destroyed first.
  std::unique_ptr<HoldToSpeakController> hold_to_speak_controller_;

#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<MicPrivacyIndicator> mic_privacy_indicator_;
#endif  // BUILDFLAG(IS_CHROMEOS)
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SESSION_VIEW_IMPL_H_
