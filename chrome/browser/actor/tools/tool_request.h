// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TOOL_REQUEST_H_

#include <memory>
#include <optional>
#include <string_view>
#include <variant>

#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "ui/gfx/geometry/point.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

class ExecutionEngine;
class ExecutionEngineDispatcher;
class PageToolRequest;
class Tool;
class ToolDelegate;
class ToolRequestVisitorFunctor;

// Base class for all tool requests. For tools scoped to a tab (e.g. History
// traversal, Navigate) derive from TabToolRequest. For tools operating in a web
// contents, implemented in the renderer, derive from PageToolRequest. Tools not
// scoped to either can derive directly from this class.
class ToolRequest {
 public:
  ToolRequest();
  virtual ~ToolRequest();
  ToolRequest(const ToolRequest& other);
  ToolRequest& operator=(const ToolRequest& other);

  // Returns the model-facing tool schema definition for this request class, or
  // std::nullopt if this request class does not expose a tool schema.
  // Subclasses shadow this method to register their tool schema in
  // ToolRegistry. Unmigrated subclasses inherit this fallback, which returns
  // std::nullopt. In DCHECK-enabled builds it also logs NOTIMPLEMENTED(); the
  // log names ToolRequest::GetToolDefinition(), not the subclass.
  static std::optional<ToolDefinition> GetToolDefinition();

  bool IsTabScoped() const;

  // Returns the URL to record in the journal when recording entries for this
  // request. This may be empty for requests that aren't tied to a frame/tab or
  // if the scoped object no longer exists.
  virtual GURL GetURLForJournal() const;

  // Returns a handle to the actor surface targeted by this request. Defaults to
  // a null handle.
  virtual ActorSurfaceHandle GetActorSurfaceHandle() const;

  // Returns true if this tool interacts with a WebContents.
  //
  // Defaults to true. Override to return false if the tool does not use a
  // WebContents, or can run on a crashed tab (such as navigation or reload
  // tools).
  virtual bool ActsOnWebContents() const;

  // Returns true if this tool takes action within the page of the current tab
  // and thus requires checking the current tab's URL for safety checks.
  // Typically, most tab scoped tools will return true here but, for example, a
  // navigate tool is tab scoped but navigates *away* from the current URL.
  virtual bool RequiresUrlCheckInCurrentTab() const;

  // Returns the surface handle that should be used for safety checks, if any.
  // By default, this is the target actor surface of the request
  // (GetActorSurfaceHandle()).
  virtual ActorSurfaceHandle GetActorSurfaceForValidation() const;

  // Returns the name to use for the journal when recording entries for this
  // request. This should only be overridden if Name() isn't descriptive enough.
  virtual std::string JournalEvent() const;

  // Returns the name of the ToolRequest.
  // NOTE: This value is persisted to UMA logs so do not change after a
  // ToolRequest is added.
  virtual std::string_view Name() const = 0;

  // Returns true if this tool request should skip side effects such as
  // recording UMA metrics, observation policy voting, and dispatching UI
  // events.
  virtual bool SkipsSideEffects() const;

  // Used by ConvertToVariantFn to convert a polymorphic ToolRequest object into
  // the proper ToolRequestVariant type.
  virtual void Apply(ToolRequestVisitorFunctor&) const = 0;

  virtual const PageToolRequest* AsPageToolRequest() const;

  // Returns true if this request was created as a follow-up action.
  bool IsFollowup() const;
  void SetAsFollowup(base::PassKey<ExecutionEngine>);

  struct CreateToolResult {
    CreateToolResult(std::unique_ptr<Tool> tool, mojom::ActionResultPtr result);
    ~CreateToolResult();
    std::unique_ptr<Tool> tool;
    mojom::ActionResultPtr result;
  };

  // Instantiates the tool requested by this object.
  virtual CreateToolResult CreateTool(TaskId task_id,
                                      ToolDelegate& tool_delegate) const = 0;

  // Returns a dispatcher if this request is a composite tool implemented in
  // terms of other ToolRequests, or nullptr for tool instantiating requests.
  // Dispatcher and Tool are mutually exclusive in a ToolRequest: if a request
  // generates a dispatcher, ExecutionEngine will not call CreateTool().
  virtual std::unique_ptr<ExecutionEngineDispatcher> CreateDispatcher() const;

  // Gets origin associated with the tool request, if one exists. Right now only
  // navigate requests have this origin. When origin gating is enabled, these
  // origins are cached and the browser may navigate the browser via link or
  // other means to this origin without prompting the user. Since this is a
  // security feature, new tool requests should not use this method unless it is
  // safe to use their origins as a trust signal.
  virtual std::optional<url::Origin> AssociatedOriginGrant() const;

  // Gets configuration for general page stability on observation.
  virtual ObservationDelayController::PageStabilityConfig
  GetObservationPageStabilityConfig() const;

  // Returns true if the tool should complete as soon as it finishes invoking,
  // without waiting for the page to settle (i.e. without an
  // `ObservationDelayController`).
  bool ShouldSkipObservationDelay() const;
  void SetSkipObservationDelay(bool skip_observation_delay);

  // While acting, navigations are generally forced to happen in the same tab,
  // as we do not currently support multiple tabs (see
  // https://crbug.com/420669167 ). Individual tools that cannot function with
  // this restriction may override this to allow popups. It is up to the tool to
  // special case its handling of the popup until general support for multi-tab
  // is implemented.
  virtual bool RequiresOpeningWebContents() const;

  // Returns true if JavaScript dialogs (`alert`, `confirm`, `prompt`) on the
  // target WebContents should be intercepted and auto-dismissed while this tool
  // is actively invoking (subject to `kActorInterceptJavaScriptDialogs`).
  // Currently overridden only by `ExecuteJsToolRequest` in production, and
  // intentionally not forwarded by `DryRunToolRequestAdapter` so dry runs
  // remain side-effect-free.
  virtual bool InterceptsJavaScriptDialogs() const;

 private:
  bool is_followup_ = false;
  bool skip_observation_delay_ = false;
};

// Tool requests targeting a specific, existing tab should inherit from this
// subclass.
class TabToolRequest : public ToolRequest {
 public:
  explicit TabToolRequest(ActorSurfaceHandle actor_surface_handle);
  ~TabToolRequest() override;
  TabToolRequest(const TabToolRequest& other);
  TabToolRequest& operator=(const TabToolRequest& other);

  // ToolRequest
  GURL GetURLForJournal() const override;

  // Returns a handle to the actor surface targeted by this request. It is never
  // null, but it may point to an actor surface that no longer exists.
  ActorSurfaceHandle GetActorSurfaceHandle() const override;

 private:
  ActorSurfaceHandle actor_surface_handle_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TOOL_REQUEST_H_
