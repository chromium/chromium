// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DICTATION_NOOP_SESSION_UI_H_
#define CHROME_BROWSER_DICTATION_NOOP_SESSION_UI_H_

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/dictation/session_ui.h"
#include "components/tabs/public/tab_interface.h"

namespace dictation {

class SessionUiDelegate;

// A SessionUi base/headless implementation that displays no browser-level
// dictation UI (no floating bubble, caret overlay, status toasts, tab
// indicator, or OS-wide global hotkey), while observing tab deletion so the
// session ends synchronously if the host tab closes. Callers rendering their
// own voice input UI can use this directly or subclass it to handle audio
// levels, errors, and session state updates.
class NoopSessionUi : public SessionUi {
 public:
  NoopSessionUi(tabs::TabInterface& tab, SessionUiDelegate& delegate);
  ~NoopSessionUi() override;

  NoopSessionUi(const NoopSessionUi&) = delete;
  NoopSessionUi& operator=(const NoopSessionUi&) = delete;

  // SessionUi:
  void OnError(StreamType stream_type, StreamErrorReason reason) override;
  void OnStopped() override;
  void UpdateAudioLevel(float audio_level) override;
  void OnStartedStream(content::GlobalDOMNodeId target_id) override;
  bool ShouldShowTabIndicator() const override;
  bool ShouldRegisterGlobalHotkey() const override;
  base::TimeDelta GetAutoSessionEndDelay() const override;

 protected:
  SessionUiDelegate& controller() { return *controller_; }

 private:
  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);

  // Owns this.
  const base::raw_ref<SessionUiDelegate> controller_;

  base::CallbackListSubscription tab_detach_subscription_;
};

}  // namespace dictation

#endif  // CHROME_BROWSER_DICTATION_NOOP_SESSION_UI_H_
