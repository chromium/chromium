// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_APP_USER_AUDIO_END_SIGNALLER_H_
#define CHROME_BROWSER_TTC_APP_USER_AUDIO_END_SIGNALLER_H_

#include "base/functional/callback.h"

namespace ttc {

// Emits `AudioStreamEnd` immediately upon microphone mute whenever user audio
// has been forwarded to the backend since the last signal or interruption.
// Beyond's server-side VAD drops `AUDIO_STREAM_END` if Start-of-Speech has not
// registered yet, so MES handles any short-utterance delay.
class UserAudioEndSignaller {
 public:
  explicit UserAudioEndSignaller(base::RepeatingClosure send_audio_stream_end);
  ~UserAudioEndSignaller();

  UserAudioEndSignaller(const UserAudioEndSignaller&) = delete;
  UserAudioEndSignaller& operator=(const UserAudioEndSignaller&) = delete;

  // Notes that user audio has been forwarded to the backend.
  void OnAudioSent();

  // Notifies the signaller that microphone mute state changed. When muted and
  // audio has been sent since the last signal or interruption, clears the state
  // and runs `send_audio_stream_end_`.
  void DidChangeMute(bool muted);

  // Clears pending audio state without emitting `AudioStreamEnd` (e.g. when
  // audio forwarding to the backend is interrupted or stopped).
  void OnAudioInterrupted();

 private:
  base::RepeatingClosure send_audio_stream_end_;
  bool audio_sent_since_stream_end_ = false;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_APP_USER_AUDIO_END_SIGNALLER_H_
