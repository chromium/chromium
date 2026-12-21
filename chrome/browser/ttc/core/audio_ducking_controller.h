// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_AUDIO_DUCKING_CONTROLLER_H_
#define CHROME_BROWSER_TTC_CORE_AUDIO_DUCKING_CONTROLLER_H_

#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/ttc/core/states.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/media_session/public/mojom/audio_focus.mojom.h"

static_assert(
    !BUILDFLAG(IS_ANDROID),
    "AudioDuckingController is not used on Android; platform audio focus "
    "handles ducking.");

namespace ttc {

// Desktop-only controller that ducks playing Chrome tab audio via the
// browser-process MediaSession AudioFocusManager in response to session speaker
// and lifecycle changes. Not used on Android, where platform audio focus
// handles ducking. Must be used and destroyed on BrowserThread::UI.
class AudioDuckingController {
 public:
  // Starts idle (not ducking).
  AudioDuckingController();
  AudioDuckingController(const AudioDuckingController&) = delete;
  AudioDuckingController& operator=(const AudioDuckingController&) = delete;
  // Cancels any pending unduck timer and releases ducking.
  ~AudioDuckingController();

  // Updates ducking state for a speaker transition, delaying unduck after user
  // speech ends.
  void OnSpeakerChanged(Speaker speaker);

  // Marks the session finished, cancels any pending unduck timer, and releases
  // ducking immediately.
  void OnSessionFinished();

 private:
  void StartDucking();
  void StopDucking();

  Speaker speaker_ = Speaker::kIdle;
  bool finished_ = false;
  mojo::Remote<media_session::mojom::AudioFocusManager> audio_focus_remote_;
  // Declared after `audio_focus_remote_` so reverse destruction order cancels
  // the timer before tearing down the remote.
  base::OneShotTimer unduck_timer_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_AUDIO_DUCKING_CONTROLLER_H_
