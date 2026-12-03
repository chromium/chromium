// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_HOTL_HOTL_OBSERVER_H_
#define CHROME_BROWSER_TTC_CORE_HOTL_HOTL_OBSERVER_H_

#include "base/observer_list_types.h"

namespace ttc {

struct HotlConfirmationArgs;

// Observes Human-on-the-Loop (HOTL) confirmation prompts for one TTC session.
class HotlObserver : public base::CheckedObserver {
 public:
  // The session asked the user to confirm `args`, or ended that confirmation.
  // Observers must not synchronously cancel or answer the confirmation (post
  // changes via `SessionViewDelegate::AnswerHotlConfirmationAsync()` or
  // `HotlManager::AnswerConfirmationAsync()` instead).
  virtual void OnHotlConfirmationRequested(const HotlConfirmationArgs& args) {}
  virtual void OnHotlConfirmationEnded() {}
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_HOTL_HOTL_OBSERVER_H_
