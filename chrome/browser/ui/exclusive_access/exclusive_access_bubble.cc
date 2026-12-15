// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble.h"

ExclusiveAccessBubble::ExclusiveAccessBubble(
    const ExclusiveAccessBubbleParams& params)
    : params_(params),
      hide_timeout_(FROM_HERE,
                    kShowTime,
                    base::BindRepeating(&ExclusiveAccessBubble::Hide,
                                        base::Unretained(this))) {
  CHECK(params.has_download || params.type != EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE,
        base::NotFatalUntil::M162);
}

ExclusiveAccessBubble::~ExclusiveAccessBubble() = default;

void ExclusiveAccessBubble::OnUserInput() {
  // Re-show the bubble if no user input occurred during the snooze period.
  if (must_show_next_interaction_ || base::TimeTicks::Now() > snooze_until_) {
    must_show_next_interaction_ = false;
    ShowAndStartTimers();
  }

  Snooze();
}

void ExclusiveAccessBubble::ShowAndStartTimers() {
  Show();
  StartHideTimer();
}

void ExclusiveAccessBubble::StartHideTimer() {
  hide_timeout_.Reset();
  Snooze();
}

void ExclusiveAccessBubble::StopHideTimer() {
  hide_timeout_.Stop();
}

void ExclusiveAccessBubble::Snooze() {
  // Restart the snooze period; to only re-show after a period of inactivity.
  snooze_until_ = base::TimeTicks::Now() + kSnoozeTime;
}

void ExclusiveAccessBubble::SetMustShowOnNextInteraction() {
  must_show_next_interaction_ = true;
}
