// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TOOL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TOOL_H_

#include <memory>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "build/build_config.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/sessions/core/session_id.h"
#include "url/gurl.h"

class BrowserWindowInterface;

namespace content {
class RenderFrameHost;
}  // namespace content

namespace optimization_guide::proto {
class AnnotatedPageContent;
}  // namespace optimization_guide::proto

namespace actor {

class ActorTask;
class AggregatedJournal;

// Interface all actor tools implement. A tool is held by the ToolController and
// validated and invoked from there. The controller makes no guarantees about
// when the tool will be destroyed.
class Tool {
 public:
  Tool(TaskId task_id, ToolDelegate& tool_delegate);
  virtual ~Tool();

  // Not copyable or movable.
  Tool(const Tool& other) = delete;
  Tool(Tool&& other) = delete;

  // Perform any browser-side validation on the tool. The given callback must be
  // invoked by the tool when validation is completed. If the result given to
  // the callback indicates success, the framework will call Invoke. Otherwise,
  // the tool will be destroyed.
  virtual void Validate(DeprecatedToolCallback callback) = 0;

  // Perform any synchronous time-of-use checks just before invoking the tool.
  // These are typically TOCTOU (time-of-check/time-of-use) validations that the
  // live state of the page/browser still matches what the client can see as of
  // the last observation snapshot. This is a synchronous check so there are no
  // further opportunities for changes to the live browser state before invoking
  // the tool.
  virtual mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation);

  // Perform the action of the tool. The given callback must be invoked when the
  // tool has finished its actions. Has a default `NOTREACHED()` implementation
  // so subclasses can migrate to overriding `Invoke(ToolResultCallback)` one at
  // a time.
  // TODO(crbug.com/574534362): Remove once all tools migrate to
  // `Invoke(ToolResultCallback)`, and make `Invoke(ToolResultCallback)` pure
  // virtual.
  virtual void Invoke(DeprecatedToolCallback callback);

  // Perform the action of the tool. The given callback must be invoked when the
  // tool has finished its actions.
  virtual void Invoke(ToolResultCallback callback);

  // Cancels execution of the tool.
  //
  // This is a hook tools can use to stop their progress and clean up any
  // intermediate state they're in, but the ActorTask progresses without delay.
  //
  // The tool will be deleted synchronously after this method returns.
  virtual void Cancel();

  // Notifies the tool that its execution has been paused to await user
  // interaction.
  //
  // This is a hook tools can use to cancel any time-sensitive actions or timers
  // that may fire, because the user may take an arbitrary amount of time to
  // complete the request.
  virtual void NotifyPaused();

  // Provides a human readable description of the tool useful for log and
  // debugging purposes.
  virtual std::string DebugString() const = 0;

  // Provides the URL to be recorded in journal entries for this tool. This can
  // be an empty URL for tool not associated with a tab/frame or if the
  // tab/frame is no longer available.
  virtual GURL JournalURL() const;

  // Provides a journal event name.
  virtual std::string JournalEvent() const = 0;

  // Returns an optional delay object that can be used to delay completion of
  // the tool until some external conditions are met, typically waiting on a
  // loading navigation to settle.
  virtual std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig
          page_stability_config) = 0;

  // Gives the tool an opportunity to update the task's state before being
  // invoked.
  virtual void UpdateTaskBeforeInvoke(ActorTask& task,
                                      DeprecatedToolCallback callback) const;

  // Gives the tool an opportunity to update the task's state after being
  // invoked.
  virtual void UpdateTaskAfterInvoke(ActorTask& task,
                                     ToolResult result,
                                     ToolResultCallback callback) const;

  // Returns the handle of the surface that this tool targets, or a null handle
  // if the tool doesn't target a surface. Tools should store the handle of the
  // surface they were created for, so the handle stays non-null (and Get()
  // returns null) once the surface goes away.
  virtual ActorSurfaceHandle GetTargetActorSurface() const = 0;

  // Returns the target frame of this tool, or nullptr if the tool doesn't
  // target a specific frame or the frame is unavailable. For `PageTool`s,
  // `TimeOfUseValidation()` must have completed before calling this (it CHECKs
  // `has_completed_time_of_use_`).
  virtual content::RenderFrameHost* GetTargetFrame() const;

 protected:
  TaskId task_id() const { return task_id_; }
  AggregatedJournal& journal() { return tool_delegate().GetJournal(); }
  ToolDelegate& tool_delegate() { return *tool_delegate_; }

  // Finds the BrowserWindowInterface matching `window_id`, or nullptr if none
  // exists.
  BrowserWindowInterface* FindBrowserWindow(SessionID window_id) const;

  // Validates that `browser` exists and belongs to the profile returned by
  // `tool_delegate()`.
  // - If `!browser`, returns ActionResult with `kWindowWentAway`.
  // - If `browser->GetProfile() != &tool_delegate().GetProfile()`, returns
  //   ActionResult with `kActionTargetCrossProfile`.
  // - Otherwise, returns `MakeOkResult()`.
  mojom::ActionResultPtr ValidateBrowserWindow(
      const BrowserWindowInterface* browser) const;
  mojom::ActionResultPtr ValidateWindowId(SessionID window_id) const;

 private:
  TaskId task_id_;
  raw_ref<ToolDelegate> tool_delegate_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TOOL_H_
