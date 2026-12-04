// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/inference/signature_model_executor.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "components/optimization_guide/core/inference/execution_status.h"
#include "components/optimization_guide/core/inference/tflite_engine_model_executor.h"
#include "components/optimization_guide/core/tflite_op_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/flatbuffers/src/include/flatbuffers/flatbuffers.h"
#include "third_party/tflite/src/tensorflow/compiler/mlir/lite/schema/schema_generated.h"
#include "third_party/tflite/src/tensorflow/lite/c/common.h"
#include "third_party/tflite/src/tensorflow/lite/interpreter.h"
#include "third_party/tflite/src/tensorflow/lite/kernels/builtin_op_kernels.h"
#include "third_party/tflite/src/tensorflow/lite/mutable_op_resolver.h"
#include "third_party/tflite/src/tensorflow/lite/signature_runner.h"
#include "third_party/tflite_support/src/tensorflow_lite_support/cc/task/core/tflite_engine.h"

namespace optimization_guide {
namespace {

template <typename InputType = const float&>
class TestSignatureModelExecutor
    : public SignatureModelExecutor<float, InputType> {
 public:
  using SignatureModelExecutor<float, InputType>::Execute;
  using TFLiteEngineModelExecutor<float, InputType>::
      GetBuildModelExecutionTaskCallback;
  using TFLiteEngineModelExecutor<float, InputType>::
      BuildModelExecutionTaskWithOpResolver;

  bool preprocess_succeeds = true;
  bool postprocess_succeeds = true;
  int preprocess_calls = 0;
  int postprocess_calls = 0;
  const char* signature = "double";

 protected:
  bool Preprocess(const std::map<std::string, TfLiteTensor*>& inputs,
                  InputType input) override {
    ++preprocess_calls;
    inputs.at("input")->data.f[0] = input;
    return preprocess_succeeds;
  }

  std::optional<float> Postprocess(
      const std::map<std::string, const TfLiteTensor*>& outputs) override {
    ++postprocess_calls;
    if (!postprocess_succeeds) {
      return std::nullopt;
    }
    return outputs.at("output")->data.f[0];
  }

  const char* GetSignature() override { return signature; }
};

class SignatureModelExecutorTest : public testing::Test {
 protected:
  void SetUp() override {
    // Build a single ADD node that doubles its input, with named signature
    // inputs and outputs. Keep the buffer alive for the lifetime of the engine.
    tflite::ModelT model;
    model.version = 3;
    model.buffers.push_back(std::make_unique<tflite::BufferT>());
    auto opcode = std::make_unique<tflite::OperatorCodeT>();
    opcode->builtin_code = tflite::BuiltinOperator_ADD;
    model.operator_codes.push_back(std::move(opcode));

    auto graph = std::make_unique<tflite::SubGraphT>();
    for (const char* name : {"input", "output"}) {
      auto tensor = std::make_unique<tflite::TensorT>();
      tensor->name = name;
      tensor->shape = {1};
      tensor->type = tflite::TensorType_FLOAT32;
      graph->tensors.push_back(std::move(tensor));
    }
    graph->inputs = {0};
    graph->outputs = {1};
    auto op = std::make_unique<tflite::OperatorT>();
    op->inputs = {0, 0};
    op->outputs = {1};
    op->builtin_options.Set(tflite::AddOptionsT());
    graph->operators.push_back(std::move(op));
    model.subgraphs.push_back(std::move(graph));

    auto signature = std::make_unique<tflite::SignatureDefT>();
    signature->signature_key = "double";
    auto input = std::make_unique<tflite::TensorMapT>();
    input->name = "input";
    input->tensor_index = 0;
    signature->inputs.push_back(std::move(input));
    auto output = std::make_unique<tflite::TensorMapT>();
    output->name = "output";
    output->tensor_index = 1;
    signature->outputs.push_back(std::move(output));
    model.signature_defs.push_back(std::move(signature));
    tflite::FinishModelBuffer(builder_, tflite::Model::Pack(builder_, &model));

    ASSERT_TRUE(engine_
                    .BuildModelFromFlatBuffer(reinterpret_cast<const char*>(
                                                  builder_.GetBufferPointer()),
                                              builder_.GetSize())
                    .ok());
    ASSERT_TRUE(engine_.InitInterpreter().ok());
  }

  base::File WriteModelFile() {
    EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
    const base::FilePath path = temp_dir_.GetPath().AppendASCII("model.tflite");
    EXPECT_TRUE(base::WriteFile(path, builder_.GetBufferSpan()));
    return base::File(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  }

  base::ScopedTempDir temp_dir_;
  flatbuffers::FlatBufferBuilder builder_;
  tflite::task::core::TfLiteEngine engine_{
      std::make_unique<TFLiteOpResolver>()};
  TestSignatureModelExecutor<> executor_;
};

TEST_F(SignatureModelExecutorTest, SuccessfulExecution) {
  ExecutionStatus status = ExecutionStatus::kErrorUnknown;
  EXPECT_EQ(executor_.Execute(&engine_, &status, 3.0f), 6.0f);
  EXPECT_EQ(status, ExecutionStatus::kSuccess);
  EXPECT_EQ(executor_.preprocess_calls, 1);
  EXPECT_EQ(executor_.postprocess_calls, 1);
}

TEST_F(SignatureModelExecutorTest, PreprocessFailureSkipsInference) {
  ExecutionStatus status = ExecutionStatus::kErrorUnknown;
  ASSERT_EQ(executor_.Execute(&engine_, &status, 3.0f), 6.0f);
  executor_.preprocess_succeeds = false;
  EXPECT_EQ(executor_.Execute(&engine_, &status, 5.0f), std::nullopt);
  EXPECT_EQ(status, ExecutionStatus::kErrorUnknown);
  EXPECT_EQ(executor_.preprocess_calls, 2);
  EXPECT_EQ(executor_.postprocess_calls, 1);
  // Preprocess wrote 5, but inference must not overwrite the previous result.
  EXPECT_EQ(engine_.interpreter()
                ->GetSignatureRunner("double")
                ->output_tensor("output")
                ->data.f[0],
            6.0f);
}

TEST_F(SignatureModelExecutorTest, PostprocessFailureReportsError) {
  executor_.postprocess_succeeds = false;
  ExecutionStatus status = ExecutionStatus::kSuccess;
  EXPECT_EQ(executor_.Execute(&engine_, &status, 3.0f), std::nullopt);
  EXPECT_EQ(status, ExecutionStatus::kErrorUnknown);
  EXPECT_EQ(executor_.postprocess_calls, 1);
}

TEST_F(SignatureModelExecutorTest, MissingSignatureReportsInvalidModel) {
  executor_.signature = "missing";
  ExecutionStatus status = ExecutionStatus::kSuccess;
  EXPECT_EQ(executor_.Execute(&engine_, &status, 3.0f), std::nullopt);
  EXPECT_EQ(status, ExecutionStatus::kErrorModelFileNotValid);
  EXPECT_EQ(executor_.preprocess_calls, 0);
  EXPECT_EQ(executor_.postprocess_calls, 0);
}

TEST_F(SignatureModelExecutorTest,
       ValueInputDoesNotRequirePositionalOverrides) {
  TestSignatureModelExecutor<float> executor;
  ExecutionStatus status = ExecutionStatus::kErrorUnknown;
  EXPECT_EQ(executor.Execute(&engine_, &status, 4.0f), 8.0f);
  EXPECT_EQ(status, ExecutionStatus::kSuccess);
}

TEST_F(SignatureModelExecutorTest, SharedLoaderBuildsExecutableModel) {
  base::File file = WriteModelFile();
  ASSERT_TRUE(file.IsValid());
  auto task = executor_.GetBuildModelExecutionTaskCallback().Run(file);
  ASSERT_TRUE(task.has_value());
  ExecutionStatus status = ExecutionStatus::kErrorUnknown;
  EXPECT_EQ(executor_.Execute(task->get(), &status, 4.0f), 8.0f);
  EXPECT_EQ(status, ExecutionStatus::kSuccess);
}

TEST_F(SignatureModelExecutorTest, SharedLoaderAcceptsCustomResolver) {
  base::File file = WriteModelFile();
  ASSERT_TRUE(file.IsValid());
  auto resolver = std::make_unique<tflite::MutableOpResolver>();
  resolver->AddBuiltin(tflite::BuiltinOperator_ADD,
                       tflite::ops::builtin::Register_ADD());
  auto task = executor_.BuildModelExecutionTaskWithOpResolver(
      1, file, std::move(resolver));
  ASSERT_TRUE(task.has_value());
  ExecutionStatus status = ExecutionStatus::kErrorUnknown;
  EXPECT_EQ(executor_.Execute(task->get(), &status, 4.0f), 8.0f);
  EXPECT_EQ(status, ExecutionStatus::kSuccess);
}

TEST_F(SignatureModelExecutorTest, SharedLoaderRejectsMissingOperator) {
  base::File file = WriteModelFile();
  ASSERT_TRUE(file.IsValid());
  auto task = executor_.BuildModelExecutionTaskWithOpResolver(
      1, file, std::make_unique<tflite::MutableOpResolver>());
  ASSERT_FALSE(task.has_value());
  EXPECT_EQ(task.error(), ExecutionStatus::kErrorUnknown);
}

TEST_F(SignatureModelExecutorTest, SharedLoaderRejectsInvalidModel) {
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  const base::FilePath path = temp_dir_.GetPath().AppendASCII("invalid.tflite");
  ASSERT_TRUE(base::WriteFile(path, "not a model"));
  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(file.IsValid());
  auto task = executor_.GetBuildModelExecutionTaskCallback().Run(file);
  ASSERT_FALSE(task.has_value());
  EXPECT_EQ(task.error(), ExecutionStatus::kErrorModelFileNotValid);
}

}  // namespace
}  // namespace optimization_guide
