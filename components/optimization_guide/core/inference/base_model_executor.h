// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_BASE_MODEL_EXECUTOR_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_BASE_MODEL_EXECUTOR_H_

#include <optional>
#include <vector>

#include "components/optimization_guide/core/inference/execution_status.h"
#include "components/optimization_guide/core/inference/tflite_engine_model_executor.h"
#include "third_party/abseil-cpp/absl/status/status.h"
#include "third_party/tflite/src/tensorflow/lite/c/common.h"
#include "third_party/tflite_support/src/tensorflow_lite_support/cc/task/core/tflite_engine.h"

namespace optimization_guide {

// An ModelExecutor that executes models with arbitrary input and output types.
// Note that callers will need to give an implementation of this class to a
// |ModelHandler|, whereas the handle is the actual class that calling code
// would own and call into.
template <class OutputType, class InputType>
class BaseModelExecutor
    : public TFLiteEngineModelExecutor<OutputType, InputType> {
 public:
  using ModelExecutionTask = tflite::task::core::TfLiteEngine;

  BaseModelExecutor() = default;
  ~BaseModelExecutor() override = default;
  BaseModelExecutor(const BaseModelExecutor&) = delete;
  BaseModelExecutor& operator=(const BaseModelExecutor&) = delete;

 protected:
  std::optional<OutputType> Execute(ModelExecutionTask* execution_task,
                                    ExecutionStatus* out_status,
                                    InputType input) override {
    if (!Preprocess(execution_task->GetInputs(), input)) {
      *out_status = ExecutionStatus::kErrorUnknown;
      return std::nullopt;
    }
    absl::Status status =
        execution_task->interpreter_wrapper()->InvokeWithoutFallback();
    if (absl::IsCancelled(status)) {
      *out_status = ExecutionStatus::kErrorCancelled;
      return std::nullopt;
    }
    if (!status.ok()) {
      *out_status = ExecutionStatus::kErrorUnknown;
      return std::nullopt;
    }
    std::optional<OutputType> output =
        Postprocess(execution_task->GetOutputs());
    *out_status =
        output ? ExecutionStatus::kSuccess : ExecutionStatus::kErrorUnknown;
    return output;
  }

  // Preprocesses |input| into |input_tensors|. Returns true on success.
  virtual bool Preprocess(const std::vector<TfLiteTensor*>& input_tensors,
                          InputType input) = 0;

  // Postprocesses |output_tensors| into the desired |OutputType|, returning
  // std::nullopt on error.
  virtual std::optional<OutputType> Postprocess(
      const std::vector<const TfLiteTensor*>& output_tensors) = 0;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_BASE_MODEL_EXECUTOR_H_
