// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_COMPOSITE_TOOL_DISPATCHER_H_
#define CHROME_BROWSER_ACTOR_COMPOSITE_TOOL_DISPATCHER_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/callback.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/tool_result.h"

namespace actor {

// A helper class to make common composite tools easier to define in a
// dispatcher. Subclasses override `GetToolSequence()` and use
// `DefineToolSequence()` inside it to define each "step" of the dispatcher
// using a "StepGenerator" callback. Each step of the dispatcher is a successive
// call to `GetNext()`. The StepGenerator takes the previous step's result and
// returns the next value to return from `GetNext()`.
//
// Example:
//
// StepGenerators GetToolSequence() override {
//   return DefineToolSequence(
//       // First `GetNext()` call: Create tab
//       base::BindOnce([](ToolDelegate&) -> StepResult {
//         return std::make_unique<TabManagementToolRequest>(...);
//       }),
//
//       // Second `GetNext()` call: Navigate the created tab
//       base::BindOnce(
//           [](MyTool* self, ToolDelegate&,
//              const ToolResultWithLatencyInfo* r) -> StepResult {
//             if (r && !r->tool_result.Ok()) {
//               // If the first step failed, stop now.
//               return self->AdoptedResult(*r);
//             }
//             return std::make_unique<NavigateToolRequest>(...);
//           },
//           base::Unretained(this)),
//
//       // Third `GetNext()` call: return the merged `ToolResult` from the
//       // above two tools.
//       base::BindOnce(
//           [](MyTool* self, ToolDelegate&,
//              const ToolResultWithLatencyInfo* r) -> StepResult {
//             if (r && !r->tool_result.Ok()) {
//               // If the navigation failed, stash the error and close the tab.
//               self->navigation_failure_.emplace(*r);
//               return std::make_unique<TabManagementToolRequest>(...);
//             }
//             // Return the (successful) merged result.
//             return self->GetMergedResult();
//           },
//           base::Unretained(this)),
//
//       // Fourth `GetNext()` call: return the navigation failure.
//       base::BindOnce(
//           [](MyTool* self, ToolDelegate&,
//              const ToolResultWithLatencyInfo*) -> StepResult {
//             return self->AdoptedResult(*self->navigation_failure_);
//           },
//           base::Unretained(this)));
// }
//
// Completed sub-tool results are recorded and can be merged via
// `GetMergedResult()`, which subclasses can return from a given step. The final
// step must return a `ToolResultWithLatencyInfo`. A step may return
// `SkipStep()` to skip executing a tool for that step and advance immediately
// to the next step, which will receive the most recent completed tool's result
// (or `nullptr` if no prior step has executed a tool).
class CompositeToolDispatcher : public ExecutionEngineDispatcher {
 public:
  // Either a `NextAction` value to return from `GetNext()`, or `std::monostate`
  // (returned via `SkipStep()`) to advance directly to the next step.
  using StepResult = std::variant<std::unique_ptr<ToolRequest>,
                                  ToolResultWithLatencyInfo,
                                  std::monostate>;
  using FirstStepGenerator = base::OnceCallback<StepResult(ToolDelegate&)>;
  using FollowupStepGenerator =
      base::OnceCallback<StepResult(ToolDelegate&,
                                    const ToolResultWithLatencyInfo*)>;

  struct StepGenerators {
    StepGenerators(FirstStepGenerator first,
                   std::vector<FollowupStepGenerator> followups);
    StepGenerators(StepGenerators&&) noexcept;
    StepGenerators& operator=(StepGenerators&&) noexcept;
    ~StepGenerators();

    FirstStepGenerator first;
    std::vector<FollowupStepGenerator> followups;
  };

  template <typename... Followups>
  static StepGenerators DefineToolSequence(FirstStepGenerator first,
                                           Followups&&... followups) {
    std::vector<FollowupStepGenerator> followup_vec;
    followup_vec.reserve(sizeof...(Followups));
    (followup_vec.emplace_back(std::forward<Followups>(followups)), ...);
    return StepGenerators(std::move(first), std::move(followup_vec));
  }

  explicit CompositeToolDispatcher(std::string_view tool_name);
  CompositeToolDispatcher(const CompositeToolDispatcher&) = delete;
  CompositeToolDispatcher& operator=(const CompositeToolDispatcher&) = delete;
  ~CompositeToolDispatcher() override;

  // ExecutionEngineDispatcher:
  NextAction GetNext(ToolDelegate& tool_delegate) final;
  void OnToolCompleted(ToolResultWithLatencyInfo result) final;

 protected:
  // Called lazily on the first `GetNext()` call since virtual dispatch is not
  // available in the base constructor.
  virtual StepGenerators GetToolSequence() = 0;

  // If true, `SetSkipObservationDelay(true)` is called on every `ToolRequest`
  // returned from `GetNext()`.
  virtual bool ShouldSkipObservationDelay() const;

  // Merges the `ToolResult`s from all completed sub-tools and returns the
  // result with this dispatcher's `tool_name_`. CHECKs if no sub-tool has
  // completed yet, so the first step must not call this.
  ToolResultWithLatencyInfo GetMergedResult() const;

  // Results returned from a dispatchers tools typically carry the name of the
  // subtool. This method copies the result and makes it look like it came from
  // the composite dispatcher.
  ToolResultWithLatencyInfo AdoptedResult(
      const ToolResultWithLatencyInfo& result) const;

  // Returned from a step generator to skip executing a tool for the current
  // step and immediately invoke the next step generator instead.
  static StepResult SkipStep();

 private:
  const std::string tool_name_;
  std::optional<StepGenerators> step_generators_;
  size_t next_step_index_ = 0;
  size_t dispatched_tool_count_ = 0;
  std::vector<ToolResultWithLatencyInfo> results_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_COMPOSITE_TOOL_DISPATCHER_H_
