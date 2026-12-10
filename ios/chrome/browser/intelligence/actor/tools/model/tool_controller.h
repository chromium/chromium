// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_TOOL_CONTROLLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_TOOL_CONTROLLER_H_

#import <memory>
#import <optional>
#import <string>

#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/notimplemented.h"
#import "base/time/time.h"
#import "components/actor/core/aggregated_journal.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/observation_delay_controller.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"

namespace actor {

class ToolDelegate;
class ActorTool;
class ActorToolRequest;

// ToolController manages the lifetime and state transitions of an ActorTool.
//
// Mirrored from chrome/browser/actor/tools/tool_controller.h
class ToolController {
 public:
  using ResultCallback = base::OnceCallback<void(ToolExecutionResult)>;

  enum class State {
    kInit = 0,
    kReady,  // Ready for CreateToolAndValidate().
    kCreating,
    kValidating,
    kPostValidate,
    kInvokable,  // Ready for Invoke().
    kPreInvoke,
    kInvoking,
    kPostInvoke,
  };

  ToolController(ToolDelegate* tool_delegate);
  ~ToolController();
  ToolController(const ToolController&) = delete;
  ToolController& operator=(const ToolController&) = delete;

  // Creates the tool for `request` and validates it. Must be called in
  // `kReady`. `callback` is always run asynchronously, and is dropped if the
  // controller is cancelled or destroyed first.
  void CreateToolAndValidate(const ActorToolRequest& request,
                             ResultCallback callback);

  // Performs tool execution, including pre-execution hooks and observation
  // delays. `result_callback` is always run asynchronously, and is dropped if
  // the controller is cancelled or destroyed first.
  void Invoke(ResultCallback result_callback);
  // Cancels the current tool, if any, and drops any result that is posted but
  // not yet delivered.
  void Cancel();
  // Asynchronously fails the currently executing tool with `code`. Safe to call
  // from within the tool.
  void FailCurrentTool(mojom::ActionResultCode code);
  // Posts `task` on behalf of the currently executing tool. Ignored unless the
  // tool is executing. `task` is dropped if the tool completes, fails or is
  // cancelled before it runs.
  void PostTaskForActiveTool(
      base::OnceClosure task,
      const base::Location& location = base::Location::Current());

  // Pauses any in-flight tool timer while the task is waiting on the user.
  void Pause();

  // Resumes any paused tool timer after the user responds.
  void Resume();

  // Returns the current state of the controller.
  State state() const { return state_; }

 private:
  // This state is non-null whenever a tool invocation is in progress.
  struct ActiveState {
    ActiveState(
        std::unique_ptr<ActorTool> tool,
        ResultCallback completion_callback,
        std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry);
    ~ActiveState();
    ActiveState(const ActiveState&) = delete;
    ActiveState& operator=(const ActiveState&) = delete;

    // Both `tool` and `completion_callback` are initialized when active_state_
    // is set. `completion_callback` will be null after a step (validation or
    // execution) finishes and before the next step begins.
    // `completion_callback` holds two different callbacks over its lifetime:
    // a callback for when CreateToolAndValidate is finished and, next, a
    // callback for when Invoke is finished.
    std::unique_ptr<ActorTool> tool;
    ResultCallback completion_callback;
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry;
    base::TimeTicks execute_start_time;
    base::TimeTicks execute_end_time;
  };

  void SetState(State state);

  // Posts `callback` with `result`, then moves to `state`. The posted result is
  // dropped if the controller is cancelled or destroyed first.
  void ReplyAndSetState(
      ResultCallback callback,
      ToolExecutionResult result,
      State state,
      const base::Location& location = base::Location::Current());

  // Called when the tool itself finishes its execution.
  void DidFinishToolExecution(ToolExecutionResult result);

  // Returns true if the controller is in an active invocation state
  // (`kPreInvoke` or `kInvoking`).
  bool IsActiveInvocation() const;

  // Applies a failure posted by `FailCurrentTool()`.
  void DoFailCurrentTool(mojom::ActionResultCode code);

  // Runs a task posted by `PostTaskForActiveTool()`.
  void RunTaskForActiveTool(base::OnceClosure task);

  // Clears the current tool invocation and returns the result.
  void CompleteToolRequest(
      ToolExecutionResult result,
      const base::Location& location = base::Location::Current());

  // Cancels and destroys the active tool and its observation delayer.
  void ResetActiveTool();

  void PostValidate(ToolExecutionResult result);
  void PostUpdateTask(ToolExecutionResult result);
  void PostTimeOfUseValidation(ToolExecutionResult result);
  void FailTimeOfUseValidation(ToolExecutionResult result);
  void PostInvokeTool(ToolExecutionResult result);
  void WaitForObservation(ToolExecutionResult result);
  void ObservationDelayComplete(
      ToolExecutionResult action_result,
      ObservationDelayController::Result observation_result);

  ActorTaskId task_id() const;
  AggregatedJournal& journal() const;

  State state_ = State::kInit;

  // True while the active tool invocation is paused waiting on the user.
  bool is_paused_ = false;

  std::optional<ActiveState> active_state_;

  // Set while a tool invocation is in progress, delays invocation of the
  // completion_callback until the page is ready for observation.
  std::unique_ptr<ObservationDelayController> observation_delayer_;

  raw_ptr<ToolDelegate> tool_delegate_;

  base::WeakPtrFactory<ToolController> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_TOOL_CONTROLLER_H_
