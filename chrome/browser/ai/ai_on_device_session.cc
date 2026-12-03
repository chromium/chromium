// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/ai_on_device_session.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"

namespace {
base::TimeDelta g_min_execution_time_for_testing;
}  // namespace

// static
base::AutoReset<base::TimeDelta>
AIOnDeviceSession::SetMinExecutionTimeForTesting(base::TimeDelta duration) {
  return base::AutoReset<base::TimeDelta>(&g_min_execution_time_for_testing,
                                          duration);
}

AIOnDeviceSession::AIOnDeviceSession(
    std::unique_ptr<optimization_guide::OnDeviceSession> session)
    : session_(std::move(session)) {}

AIOnDeviceSession::~AIOnDeviceSession() = default;

void AIOnDeviceSession::GetInputSizeInTokens(
    optimization_guide::MultimodalMessageReadView request,
    optimization_guide::OptimizationGuideModelSizeInTokenCallback callback) {
  if (!session_) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  session_->GetInputSizeInTokens(
      request,
      base::BindOnce(
          [](std::optional<optimization_guide::InputSizeInTokens> size) {
            return size.has_value() ? std::optional<uint32_t>(size->total())
                                    : std::nullopt;
          })
          .Then(std::move(callback)));
}

void AIOnDeviceSession::ExecuteModelOrQueue(
    optimization_guide::MultimodalMessage request,
    optimization_guide::OptimizationGuideModelExecutionResultStreamingCallback
        callback,
    on_device_model::mojom::ResponseConstraintPtr constraint) {
  requests_.emplace(std::move(request), std::move(callback),
                    std::move(constraint));
  MaybeRunNextExecutionRequest();
}

void AIOnDeviceSession::MaybeRunNextExecutionRequest() {
  if (is_execution_in_progress_ || !session_ || requests_.empty()) {
    return;
  }

  auto request = std::move(requests_.front());
  requests_.pop();

  is_execution_in_progress_ = true;
  session_->ExecuteModelWithResponseConstraint(
      request.message.BuildProtoMessage(), std::move(request.constraint),
      base::BindRepeating(&AIOnDeviceSession::ModelExecutionCallback,
                          weak_ptr_factory_.GetWeakPtr(),
                          std::move(request.callback)));
}

void AIOnDeviceSession::ModelExecutionCallback(
    optimization_guide::OptimizationGuideModelExecutionResultStreamingCallback
        final_callback,
    optimization_guide::OptimizationGuideModelStreamingExecutionResult result) {
  // Current execution is considered completed if there is no response value
  // (the error case), or streaming response is marked completed.
  is_execution_in_progress_ =
      result.response.has_value() && !result.response->is_complete;
  if (!is_execution_in_progress_ &&
      !g_min_execution_time_for_testing.is_zero() &&
      (result.response.has_value() ||
       result.execution_duration.is_positive())) {
    result.execution_duration =
        std::max(result.execution_duration, g_min_execution_time_for_testing);
  }

  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  std::move(final_callback).Run(std::move(result));
  if (!weak_this) {
    return;
  }

  MaybeRunNextExecutionRequest();
}

AIOnDeviceSession::ExecutionRequest::ExecutionRequest(
    optimization_guide::MultimodalMessage message,
    optimization_guide::OptimizationGuideModelExecutionResultStreamingCallback
        callback,
    on_device_model::mojom::ResponseConstraintPtr constraint)
    : message(std::move(message)),
      callback(std::move(callback)),
      constraint(std::move(constraint)) {}

AIOnDeviceSession::ExecutionRequest::ExecutionRequest(ExecutionRequest&&) =
    default;

AIOnDeviceSession::ExecutionRequest::~ExecutionRequest() = default;
