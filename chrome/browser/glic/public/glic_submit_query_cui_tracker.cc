// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_submit_query_cui_tracker.h"

namespace glic {

GlicSubmitQueryCuiTracker::GlicSubmitQueryCuiTracker()
    : GlicCuiTracker("Glic.CUI.SubmitQuery") {}

GlicSubmitQueryCuiTracker::~GlicSubmitQueryCuiTracker() = default;

std::optional<GlicCuiOutcome> GlicSubmitQueryCuiTracker::GetEventOutcome(
    GlicInstanceEvent event) const {
  switch (event) {
    case GlicInstanceEvent::kResponseStarted:
      return GlicCuiOutcome::kSuccess;
    case GlicInstanceEvent::kUserInputSubmitted:
      // A new submission supersedes a turn that is still pending.
      return GlicCuiOutcome::kUnknownCancel;
    // TODO(b/534807813): Resolve as kFailed on client load errors (previously
    // triggered by removed WebUiState error events).
    case GlicInstanceEvent::kClose:
    case GlicInstanceEvent::kInstanceHidden:
      return GlicCuiOutcome::kAbandoned;
    default:
      return std::nullopt;
  }
}

}  // namespace glic
