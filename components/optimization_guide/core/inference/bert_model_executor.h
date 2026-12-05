// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_BERT_MODEL_EXECUTOR_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_BERT_MODEL_EXECUTOR_H_

#include "components/optimization_guide/core/inference/tflite_model_executor.h"
#include "third_party/tflite_support/src/tensorflow_lite_support/cc/task/core/category.h"
#include "third_party/tflite_support/src/tensorflow_lite_support/cc/task/text/bert_nl_classifier.h"

namespace optimization_guide {

// A full implementation of a ModelExecutor that executes BERT models.
class BertModelExecutor
    : public TFLiteModelExecutor<std::vector<tflite::task::core::Category>,
                                 const std::string&,
                                 tflite::task::text::BertNLClassifier> {
 public:
  explicit BertModelExecutor(proto::OptimizationTarget optimization_target);
  ~BertModelExecutor() override;

  // ModelExecutor:
  std::optional<std::vector<tflite::task::core::Category>> Execute(
      ModelExecutionTask* execution_task,
      ExecutionStatus* out_status,
      const std::string& input) override;
  BuildModelExecutionTaskCallback GetBuildModelExecutionTaskCallback() override;

 private:
  static base::expected<std::unique_ptr<ModelExecutionTask>, ExecutionStatus>
  BuildModelExecutionTask(int num_threads, base::File& model_file);

  const proto::OptimizationTarget optimization_target_;

  // -1 tells TFLite to use its own default number of threads.
  const int num_threads_ = -1;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_BERT_MODEL_EXECUTOR_H_
