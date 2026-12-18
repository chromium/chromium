// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_TOOL_CONTROLLER_H_
#define CHROME_BROWSER_TTC_CORE_TOOL_CONTROLLER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ttc/app/public/tool_types.h"
#include "extensions/buildflags/buildflags.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "base/timer/timer.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

class Profile;

namespace actor {
class ToolRequest;
}  // namespace actor

#if BUILDFLAG(ENABLE_EXTENSIONS)
namespace agent_provider {
struct TaskRecord;
}  // namespace agent_provider
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

namespace base {
class ElapsedTimer;
}  // namespace base

namespace lookalikes {
struct DomainInfo;
}  // namespace lookalikes

namespace ttc {

struct OpenUrlPolicyDecision;
enum class OpenUrlPolicyReason;
enum class PageRestrictionReason;
class SessionControllerImpl;

// Executes the session's tool calls in an actor task.
class ToolController {
 public:
  explicit ToolController(SessionControllerImpl& session_controller);
  ~ToolController();

  // Starts a new model turn so subsequent batches are no longer blocked by a
  // failure in an earlier turn.
  void OnModelTurnStarted();

  // Queues the calls in `tool_calls` to run one at a time, in order. If an
  // earlier batch is still running, the new calls are queued after it rather
  // than rejected. Once a call fails, all remaining queued calls and any
  // subsequent batches from the same model turn are answered with
  // `kActionsCancelled` instead of being run. `tool_calls` must not be empty.
  void ProcessToolCallBatch(std::vector<PendingToolCall> tool_calls);

  // Returns the definitions of the tools this controller can execute, for
  // registration with the model backend.
  std::vector<ToolDefinition> GetToolDefinitions();

 private:
  Profile* GetProfile();

  // Whether no tool call is running or queued.
  bool IsIdle() const;

  // Moves the tool call at the front of `pending_tool_calls_`, which must not
  // be empty, into `in_flight_tool_call_` and runs it. No call may be in
  // flight.
  void RunNextToolCall();

  // Ensures the session has an actor task and dispatches `tool_request` to the
  // tool implementation.
  void RunToolCall(const ToolRequest& tool_request,
                   ToolResponseCallback callback);

  // Called when the in-flight tool call finishes. Clears
  // `in_flight_tool_call_`, schedules the next queued tool call, if any, and
  // replies to the finished call with `response`.
  void OnToolCallDone(ToolResponse response);

  // Tool implementations. Please keep sorted, with a tool's completion
  // callbacks directly after it.
  void Click(const base::DictValue& arguments, ToolResponseCallback callback);
  void OnClickDestinationUrlChecked(
      actor::DomNode dom_node,
      GURL destination_url,
      std::optional<PageRestrictionReason> restriction);
  void CloseCurrentTab(ToolResponseCallback callback);
  void CloseCurrentWindow(ToolResponseCallback callback);
  void CloseGeminiPanel(ToolResponseCallback callback);
  void CloseVoiceInterface(ToolResponseCallback callback);
  void CreateNewTab(ToolResponseCallback callback);
  void CreateNewWindow(ToolResponseCallback callback);
#if BUILDFLAG(ENABLE_EXTENSIONS)
  // Unused unless `extensions_features::kApiAgentProvider` is enabled.
  void DelegateTask(const base::DictValue& arguments,
                    ToolResponseCallback callback);
  void OnDelegateTaskSettled(uint64_t seq,
                             const agent_provider::TaskRecord& record);
  void OnDelegateTaskTimeout(uint64_t seq);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)
  void FindAndHighlight(const base::DictValue& arguments,
                        ToolResponseCallback callback);
  // Only called if the get_pointer tool is enabled.
  void GetPointer(ToolResponseCallback callback);
  // Gives the get_pointer tool the snapshots made as the user spoke, once the
  // captures under way have finished.
  void TakePointerSnapshots(actor::PointerSnapshotsCallback callback);
  void OnPointerSnapshotsTaken(actor::PointerSnapshotsCallback callback,
                               std::vector<actor::PointerSnapshot> snapshots);
  // Answers a get_pointer call with `response`. `timer` was started when the
  // call was.
  void OnGetPointerDone(base::ElapsedTimer timer,
                        ToolResponseCallback callback,
                        ToolResponse response);
  // Only called if `kTtcGetScreenshot` is enabled.
  void GetScreenshot(ToolResponseCallback callback);
  void GoBack(ToolResponseCallback callback);
  void GoForward(ToolResponseCallback callback);
  void OpenKnownPage(const base::DictValue& arguments,
                     ToolResponseCallback callback);
  void OpenUrl(const base::DictValue& arguments, ToolResponseCallback callback);
  void ContinueOpenUrlAfterLookalikeCheck(
      GURL parsed_url,
      bool new_tab,
      OpenUrlPolicyDecision decision,
      ToolResponseCallback callback,
      const std::vector<lookalikes::DomainInfo>& engaged_sites);
  void RejectOpenUrl(OpenUrlPolicyReason reason,
                     actor::mojom::ActionResultCode code,
                     std::string message,
                     ToolResponseCallback callback);
  void PauseVideo(ToolResponseCallback callback);
  void PerformSearch(const base::DictValue& arguments,
                     ToolResponseCallback callback);
  void PlayVideo(ToolResponseCallback callback);
  void PromptGeminiPanel(const base::DictValue& arguments,
                         ToolResponseCallback callback);
  void ReloadPage(ToolResponseCallback callback);
  void ScrollPage(const base::DictValue& arguments,
                  ToolResponseCallback callback);
  void SeekToTimestamp(const base::DictValue& arguments,
                       ToolResponseCallback callback);
  void SelectOption(const base::DictValue& arguments,
                    ToolResponseCallback callback);
  void SetFullscreen(bool fullscreen, ToolResponseCallback callback);
  void SetText(const base::DictValue& arguments, ToolResponseCallback callback);
  void SiteBasedSearch(const base::DictValue& arguments,
                       ToolResponseCallback callback);
  void SwitchTab(const base::DictValue& arguments,
                 ToolResponseCallback callback);
  void TranslatePage(const base::DictValue& arguments,
                     ToolResponseCallback callback);
  void UndoCloseTab(ToolResponseCallback callback);

  // Runs the tool request returned by `create_action` against the contents
  // tracked by the session (see
  // SessionControllerImpl::GetVoiceFocusedWebContents()), replying to
  // `callback` with the result. Replies with an error if there's no actor
  // surface to act on, in which case `create_action` isn't invoked.
  void PerformActionOnTrackedContents(
      base::FunctionRef<std::unique_ptr<actor::ToolRequest>(
          actor::ActorSurfaceHandle)> create_action,
      ToolResponseCallback callback);

  // Runs `action` in the session's actor task and replies to `callback` with
  // the result.
  void PerformAction(std::unique_ptr<actor::ToolRequest> action,
                     ToolResponseCallback callback);

  void OnActionsFinished(ToolResponseCallback callback,
                         std::vector<actor::ToolResultWithLatencyInfo> results,
                         actor::TabObservationStrategy strategy);

  struct QueuedToolCall {
    PendingToolCall call;
    uint64_t turn = 0;
  };

  // Owns this object.
  const raw_ref<SessionControllerImpl> session_controller_;

  // The tool call that's currently running, if any.
  std::optional<QueuedToolCall> in_flight_tool_call_;

  // Tool calls waiting to run, in the order they were received. If this is
  // non-empty and no call is in flight, the front call is about to run from a
  // posted task.
  base::circular_deque<QueuedToolCall> pending_tool_calls_;

  // Incremented each time `OnModelTurnStarted()` begins a new model turn.
  uint64_t current_turn_ = 0;

  // Whether any tool call in `current_turn_` has failed. Remaining or
  // subsequent calls from a failed turn are cancelled without running.
  bool current_turn_failed_ = false;

  // Held while an async `GetPageRestrictionForNavigation()` check for
  // `Click(new_tab=true)` is in flight so the callback's `PendingAsyncEvent`
  // is destroyed with `ToolController` before `AggregatedJournal` shuts down.
  ToolResponseCallback pending_click_callback_;

#if BUILDFLAG(ENABLE_EXTENSIONS)
  // Unused unless `extensions_features::kApiAgentProvider` is enabled.
  // TODO(b/594010661): Temporarily owns the delegation timeout and sequence
  // counter until AgentProviderService supports task timeouts and cancellation.
  uint64_t delegate_task_seq_ = 0;
  ToolResponseCallback delegate_task_callback_;
  base::OneShotTimer delegate_task_timeout_;
  // Maps 1-based model-facing `agent_id` handles (`index + 1`) to extension
  // IDs for this session. Handles never shift if extensions load or unload.
  std::vector<std::string> delegate_task_agent_ids_;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

  base::WeakPtrFactory<ToolController> weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_TOOL_CONTROLLER_H_
