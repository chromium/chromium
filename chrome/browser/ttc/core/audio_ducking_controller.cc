// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/audio_ducking_controller.h"

#include "build/build_config.h"

#if !BUILDFLAG(IS_ANDROID)
#include <optional>

#include "content/public/browser/browser_thread.h"
#include "content/public/browser/media_session_service.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace ttc {

AudioDuckingController::AudioDuckingController() {
#if !BUILDFLAG(IS_ANDROID)
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  content::GetMediaSessionService().BindAudioFocusManager(
      audio_focus_remote_.BindNewPipeAndPassReceiver());
  audio_focus_remote_->StartDuckingAllAudio(
      /*exempted_request_id=*/std::nullopt);
#endif  // !BUILDFLAG(IS_ANDROID)
}

AudioDuckingController::~AudioDuckingController() {
#if !BUILDFLAG(IS_ANDROID)
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
#endif  // !BUILDFLAG(IS_ANDROID)
}

}  // namespace ttc
