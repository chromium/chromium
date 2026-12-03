// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/inference/signature_model_executor.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "components/optimization_guide/core/inference/execution_status.h"
#include "components/optimization_guide/core/tflite_op_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/flatbuffers/src/include/flatbuffers/flatbuffers.h"
#include "third_party/tflite/src/tensorflow/compiler/mlir/lite/schema/schema_generated.h"
#include "third_party/tflite/src/tensorflow/lite/c/common.h"
#include "third_party/tflite/src/tensorflow/lite/interpreter.h"
#include "third_party/tflite/src/tensorflow/lite/signature_runner.h"
#include "third_party/tflite_support/src/tensorflow_lite_support/cc/task/core/tflite_engine.h"

namespace optimization_guide {
namespace {

class TestSignatureModelExecutor
    : public SignatureModelExecutor<float, const float&> {
 public:
  using SignatureModelExecutor::Execute;

  bool preprocess_succeeds = true;
  bool postprocess_succeeds = true;
  int preprocess_calls = 0;
  int postprocess_calls = 0;
  const char* signature = "double";

 protected:
  bool Preprocess(const std::map<std::string, TfLiteTensor*>& inputs,
                  const float& input) override {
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

  flatbuffers::FlatBufferBuilder builder_;
  tflite::task::core::TfLiteEngine engine_{
      std::make_unique<TFLiteOpResolver>()};
  TestSignatureModelExecutor executor_;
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

}  // namespace
}  // namespace optimization_guide
