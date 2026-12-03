// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_TASK_H_
#define CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_TASK_H_

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/time/time.h"
#include "url/gurl.h"

namespace launchpad {

// Gmail reference from which a `LaunchpadTask` was generated.
struct GmailReference {
  GURL url;
  std::string subject;
};

// Chrome history entry reference from which a `LaunchpadTask` was generated.
struct ChromeHistoryEntry {
  GURL url;
  std::string title;
  base::Time visit_timestamp;
};

// Source reference from which a `LaunchpadTask` was generated.
using SourceReference = std::variant<GmailReference, ChromeHistoryEntry>;

// Next-step browser action opened directly by the user.
struct HumanAction {
  GURL target_url;
};

// Next-step browser action that opens cited source references together (e.g.,
// in a tab group).
struct ViewReferencesAction {
  std::vector<SourceReference> references;
};

// Next-step agentic browser action.
struct BrowserTaskAction {
  GURL target_url;
  std::string action_prompt;
};

// Actionable next step associated with a `LaunchpadTask`.
struct LaunchpadAction {
  using Payload =
      std::variant<HumanAction, ViewReferencesAction, BrowserTaskAction>;

  // Concise user-facing CTA button label; may be empty (UI falls back to a
  // default label).
  std::string label;
  Payload payload;
};

// Structure representing a Launchpad task stored in `TasksStore`.
struct LaunchpadTask {
  enum class Status {
    kActive,
    kCompleted,
    kDismissed,
    kMaxValue = kDismissed,
  };

  // Unique identifier for the task, formatted as a UUID string assigned
  // server-side.
  std::string id;
  std::string title;
  std::string description;

  // Status of the task.
  Status status = Status::kActive;

  // Importance score from 0.0 to 1.0.
  float importance_score = 0.0f;

  // Source references from which the task was generated.
  std::vector<SourceReference> source_references;

  // Structured next-step actions for completing or continuing this task.
  std::vector<LaunchpadAction> actions;
};

// Generation state and status metadata tracked by `LaunchpadService`.
struct TasksGenerationMetadata {
  bool is_generating = false;
  // TODO(crbug.com/590316128): Populate this from a server-side value instead
  // of tracking the generation time client-side.
  std::optional<base::Time> last_generation_time;
  bool has_error = false;
};

}  // namespace launchpad

#endif  // CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_TASK_H_
