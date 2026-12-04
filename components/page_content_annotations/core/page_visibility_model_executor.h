// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_PAGE_VISIBILITY_MODEL_EXECUTOR_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_PAGE_VISIBILITY_MODEL_EXECUTOR_H_

#include <string>
#include <utility>
#include <vector>

#include "components/optimization_guide/core/inference/base_model_executor.h"

namespace page_content_annotations {

// Executes the page visibility model with its custom text-processing ops.
class PageVisibilityModelExecutor
    : public optimization_guide::BaseModelExecutor<
          std::vector<std::pair<std::string, float>>,
          const std::string&> {
 public:
  PageVisibilityModelExecutor();
  ~PageVisibilityModelExecutor() override;

 protected:
  // BaseModelExecutor:
  std::optional<std::vector<std::pair<std::string, float>>> Execute(
      ModelExecutionTask* execution_task,
      optimization_guide::ExecutionStatus* out_status,
      const std::string& input) override;
  BuildModelExecutionTaskCallback GetBuildModelExecutionTaskCallback() override;
  bool Preprocess(const std::vector<TfLiteTensor*>& input_tensors,
                  const std::string& input) override;
  std::optional<std::vector<std::pair<std::string, float>>> Postprocess(
      const std::vector<const TfLiteTensor*>& output_tensors) override;

 private:
  static base::expected<std::unique_ptr<ModelExecutionTask>,
                        optimization_guide::ExecutionStatus>
  BuildModelExecutionTask(int num_threads, base::File& model_file);
};

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_PAGE_VISIBILITY_MODEL_EXECUTOR_H_
