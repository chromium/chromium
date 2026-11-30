// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/composite_tool_dispatcher.h"

#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"

namespace actor {

CompositeToolDispatcher::StepGenerators::StepGenerators(
    FirstStepGenerator first,
    std::vector<FollowupStepGenerator> followups)
    : first(std::move(first)), followups(std::move(followups)) {}

CompositeToolDispatcher::StepGenerators::StepGenerators(
    StepGenerators&&) noexcept = default;

CompositeToolDispatcher::StepGenerators&
CompositeToolDispatcher::StepGenerators::operator=(StepGenerators&&) noexcept =
    default;

CompositeToolDispatcher::StepGenerators::~StepGenerators() = default;

CompositeToolDispatcher::CompositeToolDispatcher(std::string_view tool_name)
    : tool_name_(tool_name) {}

CompositeToolDispatcher::~CompositeToolDispatcher() = default;

ExecutionEngineDispatcher::NextAction CompositeToolDispatcher::GetNext(
    ToolDelegate& tool_delegate) {
  CHECK_EQ(results_.size(), dispatched_tool_count_);

  while (true) {
    const size_t index = next_step_index_++;
    StepResult step_result = [&]() -> StepResult {
      if (index == 0) {
        CHECK(!step_generators_);
        step_generators_.emplace(GetToolSequence());
        CHECK(results_.empty());
        CHECK(step_generators_->first);
        return std::move(step_generators_->first).Run(tool_delegate);
      }

      CHECK(step_generators_);
      const size_t followup_index = index - 1;
      CHECK_LT(followup_index, step_generators_->followups.size());
      CHECK(step_generators_->followups[followup_index]);
      const ToolResultWithLatencyInfo* prev_result =
          results_.empty() ? nullptr : &results_.back();
      return std::move(step_generators_->followups[followup_index])
          .Run(tool_delegate, prev_result);
    }();

    if (std::holds_alternative<std::monostate>(step_result)) {
      continue;
    }

    if (auto* request =
            std::get_if<std::unique_ptr<ToolRequest>>(&step_result)) {
      // The final step must return a ToolResultWithLatencyInfo rather than a
      // ToolRequest, so there must be a follow-up step remaining to consume
      // this tool's result.
      CHECK_LT(next_step_index_, 1 + step_generators_->followups.size());
      if (ShouldSkipObservationDelay()) {
        (*request)->SetSkipObservationDelay(true);
      }
      ++dispatched_tool_count_;
      return std::move(*request);
    }

    return std::move(std::get<ToolResultWithLatencyInfo>(step_result));
  }
}

void CompositeToolDispatcher::OnToolCompleted(
    ToolResultWithLatencyInfo result) {
  CHECK_GT(dispatched_tool_count_, 0u);
  CHECK_EQ(results_.size(), dispatched_tool_count_ - 1);
  results_.push_back(std::move(result));
}

bool CompositeToolDispatcher::ShouldSkipObservationDelay() const {
  return false;
}

ToolResultWithLatencyInfo CompositeToolDispatcher::GetMergedResult() const {
  CHECK(!results_.empty());
  ToolResultWithLatencyInfo merged = results_.front();
  for (size_t i = 1; i < results_.size(); ++i) {
    MergeFollowupResult(merged, results_[i]);
  }
  merged.tool_name = tool_name_;
  return merged;
}

ToolResultWithLatencyInfo CompositeToolDispatcher::AdoptedResult(
    const ToolResultWithLatencyInfo& result) const {
  ToolResultWithLatencyInfo adopted(result);
  adopted.tool_name = tool_name_;
  return adopted;
}

// static
CompositeToolDispatcher::StepResult CompositeToolDispatcher::SkipStep() {
  return std::monostate{};
}

}  // namespace actor
