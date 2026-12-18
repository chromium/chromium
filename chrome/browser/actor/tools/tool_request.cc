// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/tool_request.h"

#include <optional>

#include "base/notimplemented.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/tool.h"
#include "components/actor/core/actor_surface.h"
#include "content/public/browser/web_contents.h"

namespace actor {

using ::content::WebContents;

ToolRequest::CreateToolResult::CreateToolResult(std::unique_ptr<Tool> tool,
                                                mojom::ActionResultPtr result)
    : tool(std::move(tool)), result(std::move(result)) {}
ToolRequest::CreateToolResult::~CreateToolResult() = default;

ToolRequest::ToolRequest() = default;
ToolRequest::~ToolRequest() = default;
ToolRequest::ToolRequest(const ToolRequest& other) = default;
ToolRequest& ToolRequest::operator=(const ToolRequest& other) = default;

std::optional<ToolDefinition> ToolRequest::GetToolDefinition() {
  NOTIMPLEMENTED_LOG_ONCE();
  return std::nullopt;
}

const PageToolRequest* ToolRequest::AsPageToolRequest() const {
  return nullptr;
}

bool ToolRequest::IsFollowup() const {
  return is_followup_;
}

void ToolRequest::SetAsFollowup(base::PassKey<ExecutionEngine>) {
  is_followup_ = true;
}

bool ToolRequest::IsTabScoped() const {
  return !GetActorSurfaceHandle().is_null();
}

GURL ToolRequest::GetURLForJournal() const {
  return GURL::EmptyGURL();
}

ActorSurfaceHandle ToolRequest::GetActorSurfaceHandle() const {
  return ActorSurfaceHandle::Null();
}

std::string ToolRequest::JournalEvent() const {
  return std::string(Name());
}

bool ToolRequest::SkipsSideEffects() const {
  return false;
}

// Defaults to true because most tools interact with a WebContents.
// Override to return false if the tool does not use a WebContents,
// or can run on a crashed tab.
bool ToolRequest::ActsOnWebContents() const {
  return true;
}

bool ToolRequest::RequiresUrlCheckInCurrentTab() const {
  // By default, tab scoped tools require current tab URL checks but individual
  // tools can override this.
  return IsTabScoped();
}

ActorSurfaceHandle ToolRequest::GetActorSurfaceForValidation() const {
  return GetActorSurfaceHandle();
}

std::optional<url::Origin> ToolRequest::AssociatedOriginGrant() const {
  return std::nullopt;
}

ObservationDelayController::PageStabilityConfig
ToolRequest::GetObservationPageStabilityConfig() const {
  return ObservationDelayController::PageStabilityConfig();
}

bool ToolRequest::ShouldSkipObservationDelay() const {
  return skip_observation_delay_;
}

void ToolRequest::SetSkipObservationDelay(bool skip_observation_delay) {
  skip_observation_delay_ = skip_observation_delay;
}

bool ToolRequest::RequiresOpeningWebContents() const {
  return false;
}

bool ToolRequest::InterceptsJavaScriptDialogs() const {
  return false;
}

std::unique_ptr<ExecutionEngineDispatcher> ToolRequest::CreateDispatcher()
    const {
  return nullptr;
}

TabToolRequest::TabToolRequest(ActorSurfaceHandle actor_surface_handle)
    : actor_surface_handle_(actor_surface_handle) {
  // The given handle need not be valid - the handle is validated at time of
  // dereferencing when instantiating a tool. However, it must be a non-null
  // value.
  CHECK(!actor_surface_handle.is_null());
}

TabToolRequest::~TabToolRequest() = default;
TabToolRequest::TabToolRequest(const TabToolRequest& other) = default;
TabToolRequest& TabToolRequest::operator=(const TabToolRequest& other) =
    default;

GURL TabToolRequest::GetURLForJournal() const {
  if (ActorSurface* actor_surface = actor_surface_handle_.Get()) {
    return actor_surface->GetWebContents()->GetLastCommittedURL();
  }
  return ToolRequest::GetURLForJournal();
}

ActorSurfaceHandle TabToolRequest::GetActorSurfaceHandle() const {
  return actor_surface_handle_;
}

}  // namespace actor
