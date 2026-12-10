// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/app/user_audio_end_signaller.h"

#include <utility>

#include "base/check.h"

namespace ttc {

UserAudioEndSignaller::UserAudioEndSignaller(
    base::RepeatingClosure send_audio_stream_end)
    : send_audio_stream_end_(std::move(send_audio_stream_end)) {
  CHECK(send_audio_stream_end_);
}

UserAudioEndSignaller::~UserAudioEndSignaller() = default;

void UserAudioEndSignaller::OnAudioSent() {
  audio_sent_since_stream_end_ = true;
}

void UserAudioEndSignaller::DidChangeMute(bool muted) {
  if (!muted || !audio_sent_since_stream_end_) {
    return;
  }
  audio_sent_since_stream_end_ = false;
  send_audio_stream_end_.Run();
}

void UserAudioEndSignaller::OnAudioInterrupted() {
  audio_sent_since_stream_end_ = false;
}

}  // namespace ttc
