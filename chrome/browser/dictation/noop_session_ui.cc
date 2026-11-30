// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/noop_session_ui.h"

#include "base/functional/bind.h"
#include "chrome/browser/dictation/session_ui_delegate.h"

namespace dictation {

NoopSessionUi::NoopSessionUi(tabs::TabInterface& tab,
                             SessionUiDelegate& delegate)
    : controller_(delegate) {
  tab_detach_subscription_ = tab.RegisterWillDetach(base::BindRepeating(
      &NoopSessionUi::OnTabWillDetach, base::Unretained(this)));
}

NoopSessionUi::~NoopSessionUi() = default;

void NoopSessionUi::OnError(StreamType stream_type, StreamErrorReason reason) {}

void NoopSessionUi::OnStopped() {}

void NoopSessionUi::UpdateAudioLevel(float audio_level) {}

void NoopSessionUi::OnStartedStream(content::GlobalDOMNodeId target_id) {}

bool NoopSessionUi::ShouldShowTabIndicator() const {
  return false;
}

bool NoopSessionUi::ShouldRegisterGlobalHotkey() const {
  return false;
}

base::TimeDelta NoopSessionUi::GetAutoSessionEndDelay() const {
  return base::TimeDelta();
}

void NoopSessionUi::OnTabWillDetach(tabs::TabInterface* tab,
                                    tabs::TabInterface::DetachReason reason) {
  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    controller_->HostTabDidClose();
    // WARNING: Do not add code below, `this` is deleted.
  }
}

}  // namespace dictation
