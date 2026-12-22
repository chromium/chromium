// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/composebox/shared/metrics/voice_search_manual_handoff_tracker.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/unguessable_token.h"
#include "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using Destination = VoiceSearchManualHandoffTracker::Destination;
using Submission = VoiceSearchManualHandoffTracker::Submission;

class VoiceSearchManualHandoffTrackerTest : public testing::Test {
 protected:
  // Expects that `outcome` is the only recorded handoff outcome.
  void ExpectOutcome(VoiceSearchManualHandoffOutcome outcome) {
    histogram_tester_.ExpectUniqueSample(
        kVoiceSearchManualHandoffOutcomeHistogram, outcome, 1);
  }

  base::HistogramTester histogram_tester_;
  VoiceSearchManualHandoffTracker tracker_;
};

// Tests that nothing is recorded without a handoff.
TEST_F(VoiceSearchManualHandoffTrackerTest, RecordsNothingWithoutHandoff) {
  EXPECT_FALSE(tracker_.IsActive());
  tracker_.RecordSubmission({.text = u"query"});
  tracker_.RecordAbandoned();
  histogram_tester_.ExpectTotalCount(kVoiceSearchManualHandoffOutcomeHistogram,
                                     0);
}

// Tests that an empty or whitespace-only transcript does not start a handoff.
TEST_F(VoiceSearchManualHandoffTrackerTest, EmptyTranscriptDoesNotStart) {
  tracker_.StartHandoff(u"", {}, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_FALSE(tracker_.IsActive());
  tracker_.StartHandoff(u"   ", {}, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_FALSE(tracker_.IsActive());
  tracker_.RecordAbandoned();
  histogram_tester_.ExpectTotalCount(kVoiceSearchManualHandoffOutcomeHistogram,
                                     0);
}

// Tests that submitting the unchanged transcript to SRP records
// `kSubmittedUnmodifiedSRP`, ignoring whitespace and casing differences.
TEST_F(VoiceSearchManualHandoffTrackerTest, SubmittedUnmodifiedSRP) {
  tracker_.StartHandoff(u"Weather in Seattle", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_TRUE(tracker_.IsActive());
  tracker_.RecordSubmission({.text = u" weather  in seattle "});
  EXPECT_FALSE(tracker_.IsActive());
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedSRP);
}

// Tests that submitting the unchanged transcript to AIM records
// `kSubmittedUnmodifiedAIM`, including when AIM was active before the handoff.
TEST_F(VoiceSearchManualHandoffTrackerTest, SubmittedUnmodifiedAIM) {
  tracker_.StartHandoff(u"weather today", {}, omnibox::ToolMode::TOOL_MODE_AIM);
  tracker_.RecordSubmission({.text = u"weather today",
                             .tool_mode = omnibox::ToolMode::TOOL_MODE_AIM,
                             .destination = Destination::kAIMode});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedAIM);
}

// Tests that submitting an edited transcript to SRP records
// `kEditedAndSubmittedSRP`.
TEST_F(VoiceSearchManualHandoffTrackerTest, EditedAndSubmittedSRP) {
  tracker_.StartHandoff(u"weather today", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission({.text = u"weather tomorrow"});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kEditedAndSubmittedSRP);
}

// Tests that submitting an edited transcript to AIM records
// `kEditedAndSubmittedAIM`.
TEST_F(VoiceSearchManualHandoffTrackerTest, EditedAndSubmittedAIM) {
  tracker_.StartHandoff(u"weather today", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission(
      {.text = u"weather tomorrow", .destination = Destination::kAIMode});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kEditedAndSubmittedAIM);
}

// Tests that an attachment added after the handoff records
// `kAddedContextAndSubmitted`, taking precedence over text edits and AIM.
TEST_F(VoiceSearchManualHandoffTrackerTest, AddedAttachment) {
  base::UnguessableToken existing = base::UnguessableToken::Create();
  tracker_.StartHandoff(u"weather today", {existing},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission(
      {.text = u"weather tomorrow",
       .attachment_ids = {existing, base::UnguessableToken::Create()},
       .destination = Destination::kAIMode});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kAddedContextAndSubmitted);
}

// Tests that attachments already present at the handoff are not counted as
// added context.
TEST_F(VoiceSearchManualHandoffTrackerTest, ExistingAttachmentIsNotContext) {
  base::UnguessableToken existing = base::UnguessableToken::Create();
  tracker_.StartHandoff(u"weather today", {existing},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission({.text = u"weather today",
                             .attachment_ids = {existing},
                             .destination = Destination::kAIMode});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedAIM);
}

// Tests that a tool chip selected after the handoff records
// `kAddedContextAndSubmitted`.
TEST_F(VoiceSearchManualHandoffTrackerTest, AddedToolChip) {
  tracker_.StartHandoff(u"weather today", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission({.text = u"weather today",
                             .tool_mode = omnibox::ToolMode::TOOL_MODE_AIM,
                             .destination = Destination::kAIMode});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kAddedContextAndSubmitted);
}

// Tests that deselecting the tool active at the handoff is not counted as added
// context.
TEST_F(VoiceSearchManualHandoffTrackerTest, RemovedToolChipIsNotContext) {
  tracker_.StartHandoff(u"weather today", {}, omnibox::ToolMode::TOOL_MODE_AIM);
  tracker_.RecordSubmission({.text = u"weather today"});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedSRP);
}

// Tests that navigating to a URL records `kNavigatedToURL`, taking precedence
// over added context.
TEST_F(VoiceSearchManualHandoffTrackerTest, NavigatedToURL) {
  tracker_.StartHandoff(u"example dot com", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission(
      {.text = u"example.com",
       .attachment_ids = {base::UnguessableToken::Create()},
       .destination = Destination::kURL});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kNavigatedToURL);
}

// Tests that abandoning records `kAbandoned`.
TEST_F(VoiceSearchManualHandoffTrackerTest, Abandoned) {
  tracker_.StartHandoff(u"weather today", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordAbandoned();
  EXPECT_FALSE(tracker_.IsActive());
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kAbandoned);
}

// Tests that the outcome is recorded only once per handoff.
TEST_F(VoiceSearchManualHandoffTrackerTest, RecordsOncePerHandoff) {
  tracker_.StartHandoff(u"weather today", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission({.text = u"weather today"});
  tracker_.RecordSubmission({.text = u"weather today"});
  tracker_.RecordAbandoned();
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedSRP);
}

// Tests that starting a new handoff replaces the active one without recording
// it, and that the new transcript is the baseline.
TEST_F(VoiceSearchManualHandoffTrackerTest, NewHandoffReplacesActiveHandoff) {
  tracker_.StartHandoff(u"weather today", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.StartHandoff(u"weather tomorrow", {},
                        omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  tracker_.RecordSubmission({.text = u"weather tomorrow"});
  ExpectOutcome(VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedSRP);
}

}  // namespace
