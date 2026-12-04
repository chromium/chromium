// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/speech/speech_audio_level_observer.h"

#include "base/check_op.h"

namespace speech {

SpeechAudioLevelObserver::SpeechAudioLevelObserver(
    content::WebContents* contents)
    : content::WebContentsUserData<SpeechAudioLevelObserver>(*contents) {}

SpeechAudioLevelObserver::~SpeechAudioLevelObserver() = default;

void SpeechAudioLevelObserver::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void SpeechAudioLevelObserver::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void SpeechAudioLevelObserver::NotifySpeechAudioLevelChanged(float level) {
  DCHECK_GE(level, 0.0f);
  DCHECK_LE(level, 1.0f);
  for (auto& observer : observers_) {
    observer.OnSpeechAudioLevelChanged(level);
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(SpeechAudioLevelObserver);

}  // namespace speech
