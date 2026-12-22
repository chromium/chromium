// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/composebox/shared/metrics/voice_search_manual_handoff_tracker.h"

#include <algorithm>
#include <utility>

#include "base/i18n/case_conversion.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"

namespace {

// Returns `text` lowercased and without leading, trailing or repeated
// whitespace, so that whitespace or casing differences introduced by the
// omnibox (e.g. lowercased search suggestions) don't count as edits.
std::u16string NormalizeText(std::u16string_view text) {
  return base::i18n::ToLower(base::CollapseWhitespace(
      text, /*trim_sequences_with_line_breaks=*/false));
}

// Records `outcome` to `IOS.VoiceSearch.ManualHandoffOutcome`.
void RecordOutcome(VoiceSearchManualHandoffOutcome outcome) {
  base::UmaHistogramEnumeration(kVoiceSearchManualHandoffOutcomeHistogram,
                                outcome);
}

}  // namespace

VoiceSearchManualHandoffTracker::HandoffState::HandoffState() = default;
VoiceSearchManualHandoffTracker::HandoffState::~HandoffState() = default;

VoiceSearchManualHandoffTracker::VoiceSearchManualHandoffTracker() = default;

VoiceSearchManualHandoffTracker::~VoiceSearchManualHandoffTracker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool VoiceSearchManualHandoffTracker::IsActive() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return handoff_.has_value();
}

void VoiceSearchManualHandoffTracker::StartHandoff(
    std::u16string_view transcript,
    std::set<base::UnguessableToken> attachment_ids,
    omnibox::ToolMode tool_mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::u16string normalized = NormalizeText(transcript);
  if (normalized.empty()) {
    return;
  }
  HandoffState& state = handoff_.emplace();
  state.normalized_transcript = std::move(normalized);
  state.attachment_ids = std::move(attachment_ids);
  state.tool_mode = tool_mode;
}

void VoiceSearchManualHandoffTracker::RecordSubmission(
    const Submission& submission) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!handoff_) {
    return;
  }
  VoiceSearchManualHandoffOutcome outcome =
      ClassifySubmission(*handoff_, submission);
  handoff_.reset();
  RecordOutcome(outcome);
}

// static
VoiceSearchManualHandoffOutcome
VoiceSearchManualHandoffTracker::ClassifySubmission(
    const HandoffState& state,
    const Submission& submission) {
  if (submission.destination == Destination::kURL) {
    return VoiceSearchManualHandoffOutcome::kNavigatedToURL;
  }

  const bool added_attachment = std::ranges::any_of(
      submission.attachment_ids, [&state](const base::UnguessableToken& id) {
        return !state.attachment_ids.contains(id);
      });
  // Deselecting the tool active at the handoff (back to the default
  // `TOOL_MODE_UNSPECIFIED`) removes context rather than adding it.
  const bool added_tool =
      submission.tool_mode != omnibox::ToolMode::TOOL_MODE_UNSPECIFIED &&
      submission.tool_mode != state.tool_mode;
  if (added_attachment || added_tool) {
    return VoiceSearchManualHandoffOutcome::kAddedContextAndSubmitted;
  }

  const bool edited =
      NormalizeText(submission.text) != state.normalized_transcript;
  if (submission.destination == Destination::kAIMode) {
    return edited ? VoiceSearchManualHandoffOutcome::kEditedAndSubmittedAIM
                  : VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedAIM;
  }
  return edited ? VoiceSearchManualHandoffOutcome::kEditedAndSubmittedSRP
                : VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedSRP;
}

void VoiceSearchManualHandoffTracker::RecordAbandoned() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!handoff_) {
    return;
  }
  handoff_.reset();
  RecordOutcome(VoiceSearchManualHandoffOutcome::kAbandoned);
}
