// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_GET_POINTER_TOOL_H_
#define CHROME_BROWSER_TTC_CORE_GET_POINTER_TOOL_H_

#include <vector>

#include "base/time/time.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_result_builder.h"
#include "components/ttc/app/public/tool_types.h"

namespace ttc {

class SessionControllerImpl;

// What a session adds to the get_pointer tool, which tells the model what the
// user pointed at during their turn. The actor's tool of that name captures
// the page and answers, and has the tool's definition; see
// actor::GetPointerTool. ToolController::GetPointer() sends it the request.

// Returns where the user pointed during their turn in `session_controller`'s
// session, most recent first, for the request to the actor's tool. The session
// must track the pointer (see SessionControllerImpl::pointer_tracker()), as it
// does whenever the tool is enabled.
std::vector<actor::PointerLocation> ResolvePointerLocations(
    SessionControllerImpl& session_controller);

// Records metrics and a journal entry for a call of the tool that took
// `latency` and is answered with `response`, and shows the session the places
// that `response` reports.
void RecordGetPointerResponse(SessionControllerImpl& session_controller,
                              base::TimeDelta latency,
                              const ToolResponse& response);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_GET_POINTER_TOOL_H_
