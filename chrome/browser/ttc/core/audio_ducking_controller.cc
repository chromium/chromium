// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/audio_ducking_controller.h"

#include <optional>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/features.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/media_session_service.h"

namespace ttc {

AudioDuckingController::AudioDuckingController() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
}

AudioDuckingController::~AudioDuckingController() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
}

void AudioDuckingController::OnSpeakerChanged(Speaker speaker) {
  if (finished_ || speaker_ == speaker) {
    return;
  }

  const Speaker previous_speaker = speaker_;
  speaker_ = speaker;

  if (!base::FeatureList::IsEnabled(kTtcAudioDucking)) {
    return;
  }

  if (speaker_ != Speaker::kIdle) {
    unduck_timer_.Stop();
    StartDucking();
    return;
  }

  const base::TimeDelta unduck_delay =
      kTtcAudioDuckingUserSpeechUnduckDelay.Get();
  if (previous_speaker == Speaker::kUser && unduck_delay.is_positive()) {
    // Unretained is safe: `this` owns `unduck_timer_`.
    unduck_timer_.Start(FROM_HERE, unduck_delay,
                        base::BindOnce(&AudioDuckingController::StopDucking,
                                       base::Unretained(this)));
    return;
  }

  StopDucking();
}

void AudioDuckingController::OnSessionFinished() {
  finished_ = true;
  unduck_timer_.Stop();
  StopDucking();
}

void AudioDuckingController::StartDucking() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (audio_focus_remote_.is_bound()) {
    return;
  }
  content::GetMediaSessionService().BindAudioFocusManager(
      audio_focus_remote_.BindNewPipeAndPassReceiver());
  audio_focus_remote_->StartDuckingAllAudio(
      /*exempted_request_id=*/std::nullopt);
}

void AudioDuckingController::StopDucking() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  audio_focus_remote_.reset();
}

}  // namespace ttc
