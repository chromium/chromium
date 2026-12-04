// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_TFLITE_ENGINE_MODEL_EXECUTOR_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_TFLITE_ENGINE_MODEL_EXECUTOR_H_

#include <memory>
#include <optional>
#include <utility>

#include "base/files/file.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/optimization_guide/core/inference/execution_status.h"
#include "components/optimization_guide/core/inference/tflite_model_executor.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/tflite_op_resolver.h"
#include "components/optimization_guide/proto/models.pb.h"
#include "third_party/abseil-cpp/absl/status/status.h"
#include "third_party/tflite/src/tensorflow/lite/core/api/op_resolver.h"
#include "third_party/tflite_support/src/tensorflow_lite_support/cc/task/core/tflite_engine.h"

namespace optimization_guide {

// Shares TFLite engine loading and configuration between positional and
// signature-based model executors.
template <class OutputType, class InputType>
class TFLiteEngineModelExecutor
    : public TFLiteModelExecutor<OutputType,
                                 InputType,
                                 tflite::task::core::TfLiteEngine> {
 public:
  using ModelExecutionTask = tflite::task::core::TfLiteEngine;

  TFLiteEngineModelExecutor() = default;
  ~TFLiteEngineModelExecutor() override = default;
  TFLiteEngineModelExecutor(const TFLiteEngineModelExecutor&) = delete;
  TFLiteEngineModelExecutor& operator=(const TFLiteEngineModelExecutor&) =
      delete;

  // TFLiteModelExecutor:
  void InitializeAndMoveToExecutionThread(
      std::optional<base::TimeDelta> model_inference_timeout,
      proto::OptimizationTarget optimization_target,
      scoped_refptr<base::SequencedTaskRunner> model_loading_task_runner,
      scoped_refptr<base::SequencedTaskRunner> execution_task_runner,
      scoped_refptr<base::SequencedTaskRunner> reply_task_runner) override {
    num_threads_ = features::OverrideNumThreadsForOptTarget(optimization_target)
                       .value_or(-1);
    TFLiteModelExecutor<OutputType, InputType, ModelExecutionTask>::
        InitializeAndMoveToExecutionThread(
            model_inference_timeout, optimization_target,
            model_loading_task_runner, execution_task_runner,
            reply_task_runner);
  }

 protected:
  using BuildModelExecutionTaskCallback =
      typename TFLiteModelExecutor<OutputType, InputType, ModelExecutionTask>::
          BuildModelExecutionTaskCallback;

  BuildModelExecutionTaskCallback GetBuildModelExecutionTaskCallback()
      override {
    return base::BindRepeating(
        &TFLiteEngineModelExecutor::BuildModelExecutionTask, num_threads_);
  }

  int num_threads() const { return num_threads_; }

  static base::expected<std::unique_ptr<ModelExecutionTask>, ExecutionStatus>
  BuildModelExecutionTaskWithOpResolver(
      int num_threads,
      base::File& model_file,
      std::unique_ptr<tflite::OpResolver> op_resolver) {
    auto tflite_engine =
        std::make_unique<ModelExecutionTask>(std::move(op_resolver));
#if BUILDFLAG(IS_WIN)
    absl::Status model_load_status =
        tflite_engine->BuildModelFromFileHandle(model_file.GetPlatformFile());
#else
    absl::Status model_load_status =
        tflite_engine->BuildModelFromFileDescriptor(
            model_file.GetPlatformFile());
#endif
    if (!model_load_status.ok()) {
      DLOG(ERROR) << "Failed to load model: " << model_load_status.ToString();
      return base::unexpected(ExecutionStatus::kErrorModelFileNotValid);
    }

    auto compute_settings = tflite::proto::ComputeSettings();
    compute_settings.mutable_tflite_settings()
        ->mutable_cpu_settings()
        ->set_num_threads(num_threads);
    absl::Status interpreter_status =
        tflite_engine->InitInterpreter(compute_settings);
    if (!interpreter_status.ok()) {
      DLOG(ERROR) << "Failed to initialize model interpreter: "
                  << interpreter_status.ToString();
      return base::unexpected(ExecutionStatus::kErrorUnknown);
    }

    return std::move(tflite_engine);
  }

 private:
  static base::expected<std::unique_ptr<ModelExecutionTask>, ExecutionStatus>
  BuildModelExecutionTask(int num_threads, base::File& model_file) {
    return BuildModelExecutionTaskWithOpResolver(
        num_threads, model_file, std::make_unique<TFLiteOpResolver>());
  }

  // -1 tells TFLite to use its own default number of threads.
  int num_threads_ = -1;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_TFLITE_ENGINE_MODEL_EXECUTOR_H_
