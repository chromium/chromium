// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_AUDIO_DUCKING_CONTROLLER_H_
#define CHROME_BROWSER_TTC_CORE_AUDIO_DUCKING_CONTROLLER_H_

#include "build/build_config.h"

#if !BUILDFLAG(IS_ANDROID)
#include "mojo/public/cpp/bindings/remote.h"
#include "services/media_session/public/mojom/audio_focus.mojom.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace ttc {

// RAII controller that ducks playing Chrome tab audio via the browser-process
// MediaSession AudioFocusManager while the model is speaking. No-op on Android,
// where platform audio focus handles ducking. Must be constructed and destroyed
// on BrowserThread::UI.
class AudioDuckingController {
 public:
  AudioDuckingController();
  AudioDuckingController(const AudioDuckingController&) = delete;
  AudioDuckingController& operator=(const AudioDuckingController&) = delete;
  ~AudioDuckingController();

 private:
#if !BUILDFLAG(IS_ANDROID)
  mojo::Remote<media_session::mojom::AudioFocusManager> audio_focus_remote_;
#endif  // !BUILDFLAG(IS_ANDROID)
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_AUDIO_DUCKING_CONTROLLER_H_
