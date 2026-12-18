// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/composebox/shared/metrics/voice_search_manual_handoff_tracker.h"

VoiceSearchManualHandoffTracker::VoiceSearchManualHandoffTracker() = default;

VoiceSearchManualHandoffTracker::~VoiceSearchManualHandoffTracker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool VoiceSearchManualHandoffTracker::IsActive() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // TODO(crbug.com/571185104): Implement handoff tracking.
  return false;
}

void VoiceSearchManualHandoffTracker::StartHandoff(
    std::u16string_view transcript,
    std::set<base::UnguessableToken> attachment_ids,
    omnibox::ToolMode tool_mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // TODO(crbug.com/571185104): Implement handoff tracking.
}

void VoiceSearchManualHandoffTracker::RecordSubmission(
    const Submission& submission) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // TODO(crbug.com/571185104): Implement handoff tracking.
}

void VoiceSearchManualHandoffTracker::RecordAbandoned() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // TODO(crbug.com/571185104): Implement handoff tracking.
}
