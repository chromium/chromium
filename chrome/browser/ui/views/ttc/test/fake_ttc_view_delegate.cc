// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/ttc/test/fake_ttc_view_delegate.h"

#include <utility>

#include "base/callback_list.h"
#include "base/functional/callback.h"

namespace ttc {

FakeTtcViewDelegate::FakeTtcViewDelegate() = default;

FakeTtcViewDelegate::~FakeTtcViewDelegate() = default;

void FakeTtcViewDelegate::EndSessionAsync() {
  ++end_session_count_;
}

base::CallbackListSubscription FakeTtcViewDelegate::RegisterAudioLevelCallback(
    base::RepeatingCallback<void(float)> callback) {
  return audio_level_callbacks_.Add(std::move(callback));
}

void FakeTtcViewDelegate::ToggleMicMuted() {
  ++toggle_mic_muted_count_;
}

bool FakeTtcViewDelegate::CanSaveDebugTrace() const {
  return false;
}

void FakeTtcViewDelegate::SaveDebugTrace() {}

void FakeTtcViewDelegate::AnswerHotlConfirmationAsync(bool approved) {
  decisions_.push_back(approved);
  if (on_answer_) {
    on_answer_.Run();
  }
}

bool FakeTtcViewDelegate::IsPinnedToToolbar() const {
  return pinned_;
}

void FakeTtcViewDelegate::SetPinnedToToolbar(bool pinned) {
  pinned_ = pinned;
}

}  // namespace ttc
