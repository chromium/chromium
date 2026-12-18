// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_METRICS_VOICE_SEARCH_MANUAL_HANDOFF_TRACKER_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_METRICS_VOICE_SEARCH_MANUAL_HANDOFF_TRACKER_H_

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/stack_allocated.h"
#include "base/sequence_checker.h"
#include "base/unguessable_token.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"

enum class VoiceSearchManualHandoffOutcome;

// Tracks a Voice Plate Stop-to-Edit or manual idle-timeout handoff into
// Composebox and records `IOS.VoiceSearch.ManualHandoffOutcome` at most once
// per handoff.
class VoiceSearchManualHandoffTracker {
 public:
  // Where a submission after a handoff goes.
  enum class Destination {
    // Navigates directly to a URL instead of searching.
    kURL,
    // Searches on the Search results page.
    kSearchResultsPage,
    // Searches in AI Mode.
    kAIMode,
  };

  // Composebox state when the user submits after a handoff.
  struct Submission {
    // The submitted text.
    std::u16string_view text;
    // Identifiers of the attachments explicitly added by the user.
    std::vector<base::UnguessableToken> attachment_ids;
    // The active tool mode.
    omnibox::ToolMode tool_mode = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
    // Where the submission goes.
    Destination destination = Destination::kSearchResultsPage;

    STACK_ALLOCATED();
  };

  VoiceSearchManualHandoffTracker();
  ~VoiceSearchManualHandoffTracker();

  VoiceSearchManualHandoffTracker(const VoiceSearchManualHandoffTracker&) =
      delete;
  VoiceSearchManualHandoffTracker& operator=(
      const VoiceSearchManualHandoffTracker&) = delete;

  // Returns whether a handoff is tracked and its outcome has not yet been
  // recorded.
  bool IsActive() const;

  // Starts tracking a handoff after `transcript` was inserted into the
  // Composebox omnibox. No-op if `transcript` is empty or whitespace-only.
  // `attachment_ids` and `tool_mode` describe the Composebox state at that
  // time, so that only context added afterwards counts as added context.
  // Replaces any active handoff without recording it, since inserting
  // `transcript` overwrites the omnibox text it was tracking. Callers record
  // abandonment explicitly when the user restarts Voice Search.
  void StartHandoff(std::u16string_view transcript,
                    std::set<base::UnguessableToken> attachment_ids,
                    omnibox::ToolMode tool_mode);

  // Records the outcome of the active handoff for `submission`. No-op if no
  // handoff is active.
  void RecordSubmission(const Submission& submission);

  // Records the active handoff as abandoned. No-op if no handoff is active.
  void RecordAbandoned();

 private:
  // State captured when the handoff started.
  struct HandoffState {
    HandoffState();
    ~HandoffState();

    // The inserted transcript with whitespace collapsed, trimmed, and
    // lowercased.
    std::u16string normalized_transcript;
    // Identifiers of all the attachments present at the handoff, including
    // auto-added ones, so that none of them counts as added context later.
    std::set<base::UnguessableToken> attachment_ids;
    // The tool mode active at the handoff.
    omnibox::ToolMode tool_mode = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
  };

  // Returns the outcome of `submission` after the handoff described by
  // `state`.
  static VoiceSearchManualHandoffOutcome ClassifySubmission(
      const HandoffState& state,
      const Submission& submission);

  // Set while a handoff is active, reset once its outcome is recorded.
  std::optional<HandoffState> handoff_;

  SEQUENCE_CHECKER(sequence_checker_);
};

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_METRICS_VOICE_SEARCH_MANUAL_HANDOFF_TRACKER_H_
