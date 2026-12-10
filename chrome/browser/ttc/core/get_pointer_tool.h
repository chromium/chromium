// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_GET_POINTER_TOOL_H_
#define CHROME_BROWSER_TTC_CORE_GET_POINTER_TOOL_H_

#include <vector>

#include "base/time/time.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "components/ttc/app/public/tool_types.h"

namespace ttc {

class SessionControllerImpl;

// What a session adds to the get_pointer tool, which tells the model what the
// user pointed at during their turn. The actor's tool of that name captures
// the page and answers, and has the tool's definition; see
// actor::GetPointerTool. ToolController::GetPointer() sends it the request.

// How a get_pointer call ended, for the Ttc.GetPointer.Outcome histogram.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(TtcGetPointerOutcome)
enum class GetPointerOutcome {
  // Answered with an image of what the user pointed at or, if they were not
  // pointing, of the text they had selected.
  kOk = 0,
  // The user was not pointing at anything.
  kNoActivePointer = 1,
  // The page is one that may not be captured, going by its URL or otherwise.
  kPageNotAllowed = 2,
  // The user left the page before the answer was ready.
  kPageChanged = 3,
  // Capturing the page took too long.
  kTimedOut = 4,
  // The page could not be captured, e.g. because the user left it before the
  // capture began, or the image could not be made.
  kCaptureFailed = 5,
  // Any other error, e.g. no tab to capture.
  kOtherError = 6,
  kMaxValue = kOtherError,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ttc/enums.xml:TtcGetPointerOutcome)

// Where a get_pointer call that was answered with an image got what it shows,
// for the Ttc.GetPointer.AnswerSource histogram.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(TtcGetPointerAnswerSource)
enum class GetPointerAnswerSource {
  // Answered from one or more speech-triggered snapshots.
  kWord = 0,
  // Answered from a press during the turn.
  kPress = 1,
  // Answered from a dwell during the turn.
  kDwell = 2,
  // Answered from a moving pointer (no dwell or press).
  kMoving = 3,
  // Answered with what the user had selected.
  kSelection = 4,
  kMaxValue = kSelection,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ttc/enums.xml:TtcGetPointerAnswerSource)

// Returns where the user pointed during their turn in `session_controller`'s
// session, most recent first, for the request to the actor's tool. The session
// must track the pointer (see SessionControllerImpl::pointer_tracker()), as it
// does whenever the tool is enabled.
std::vector<actor::PointerLocation> ResolvePointerLocations(
    SessionControllerImpl& session_controller);

// Records metrics and a journal entry for a call of the tool that took
// `latency` and is answered with `response`, and tells the session's observers
// the places that `response` reports. It leaves out the places that come from
// a spoken word, which the observers were told when the word was heard.
void RecordGetPointerResponse(SessionControllerImpl& session_controller,
                              base::TimeDelta latency,
                              const ToolResponse& response);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_GET_POINTER_TOOL_H_
