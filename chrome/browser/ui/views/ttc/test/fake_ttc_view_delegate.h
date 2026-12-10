// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TTC_TEST_FAKE_TTC_VIEW_DELEGATE_H_
#define CHROME_BROWSER_UI_VIEWS_TTC_TEST_FAKE_TTC_VIEW_DELEGATE_H_

#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "chrome/browser/ui/views/ttc/ttc_view_delegate.h"

namespace ttc {

// A TtcViewDelegate that records what TTC's UI asks of the session.
class FakeTtcViewDelegate : public TtcViewDelegate {
 public:
  FakeTtcViewDelegate();
  FakeTtcViewDelegate(const FakeTtcViewDelegate&) = delete;
  FakeTtcViewDelegate& operator=(const FakeTtcViewDelegate&) = delete;
  ~FakeTtcViewDelegate() override;

  int end_session_count() const { return end_session_count_; }
  int toggle_mic_muted_count() const { return toggle_mic_muted_count_; }
  base::RepeatingCallbackList<void(float)>& audio_level_callbacks() {
    return audio_level_callbacks_;
  }
  const std::vector<bool>& decisions() const { return decisions_; }
  void set_on_answer(base::RepeatingClosure on_answer) {
    on_answer_ = std::move(on_answer);
  }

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

 private:
  int end_session_count_ = 0;
  int toggle_mic_muted_count_ = 0;
  base::RepeatingCallbackList<void(float)> audio_level_callbacks_;
  std::vector<bool> decisions_;
  base::RepeatingClosure on_answer_;
  bool pinned_ = false;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_UI_VIEWS_TTC_TEST_FAKE_TTC_VIEW_DELEGATE_H_
