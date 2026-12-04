// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/page_visibility_model_executor.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/path_service.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/tflite/src/tensorflow/lite/string_util.h"

namespace page_content_annotations {
namespace {

class TestPageVisibilityModelExecutor : public PageVisibilityModelExecutor {
 public:
  using PageVisibilityModelExecutor::Execute;
  using PageVisibilityModelExecutor::GetBuildModelExecutionTaskCallback;
  using PageVisibilityModelExecutor::Postprocess;
  using PageVisibilityModelExecutor::Preprocess;
};

using Output = std::vector<std::pair<std::string, float>>;
using optimization_guide::ExecutionStatus;
using testing::ElementsAre;
using testing::Optional;

class PageVisibilityModelExecutorTest : public testing::Test {
 protected:
  void SetUp() override {
    input_.type = kTfLiteString;
    input_.allocation_type = kTfLiteDynamic;
    labels_.type = kTfLiteString;
    labels_.allocation_type = kTfLiteDynamic;
    labels_.name = "batched_prediction_labels";
    const std::array<std::string, 2> labels = {"NOT-SENSITIVE", "SENSITIVE"};
    tflite::DynamicBuffer buffer;
    for (const std::string& label : labels) {
      ASSERT_EQ(buffer.AddString(label.data(), label.size()), kTfLiteOk);
    }
    buffer.WriteToTensorAsVector(&labels_);
    scores_.name = "batched_predictions";
    SetScores(kTfLiteFloat32, scores_data_);
  }

  template <typename T>
  void SetScores(TfLiteType type,
                 std::array<T, 2>& values,
                 float scale = 0.0f,
                 int32_t zero_point = 0) {
    scores_.type = type;
    scores_.data.data = values.data();
    scores_.bytes = sizeof(values);
    scores_.params.scale = scale;
    scores_.params.zero_point = zero_point;
  }

  void TearDown() override {
    TfLiteTensorFree(&input_);
    TfLiteTensorFree(&labels_);
  }

  TestPageVisibilityModelExecutor executor_;
  TfLiteTensor input_ = {};
  TfLiteTensor labels_ = {};
  TfLiteTensor scores_ = {};
  std::array<float, 2> scores_data_ = {0.9f, 0.1f};
};

TEST_F(PageVisibilityModelExecutorTest, PopulatesStringInput) {
  ASSERT_TRUE(executor_.Preprocess({&input_}, "some text"));
  EXPECT_THAT(optimization_guide::StringVectorFromTensor(&input_),
              Optional(ElementsAre("some text")));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsMissingOrWrongInputTensor) {
  EXPECT_FALSE(executor_.Preprocess({}, "some text"));
  EXPECT_FALSE(executor_.Preprocess({nullptr}, "some text"));
  EXPECT_FALSE(executor_.Preprocess({&scores_}, "some text"));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsExtraInputTensors) {
  const std::string original_input = "original text";
  ASSERT_TRUE(optimization_guide::WriteStringToTensor(original_input, &input_));
  EXPECT_FALSE(executor_.Preprocess({&input_, &labels_}, "replacement text"));
  EXPECT_THAT(optimization_guide::StringVectorFromTensor(&input_),
              Optional(ElementsAre(original_input)));
  EXPECT_THAT(optimization_guide::StringVectorFromTensor(&labels_),
              Optional(ElementsAre("NOT-SENSITIVE", "SENSITIVE")));
}

TEST_F(PageVisibilityModelExecutorTest, EmptyInputPreservesStatus) {
  ExecutionStatus status = ExecutionStatus::kUnknown;
  EXPECT_FALSE(executor_.Execute(nullptr, &status, ""));
  EXPECT_EQ(status, ExecutionStatus::kErrorEmptyOrInvalidInput);
}

TEST_F(PageVisibilityModelExecutorTest, FindsNamedOutputsInEitherOrder) {
  const Output expected = {{"NOT-SENSITIVE", 0.9f}, {"SENSITIVE", 0.1f}};
  EXPECT_EQ(executor_.Postprocess({&scores_, &labels_}), expected);
  EXPECT_EQ(executor_.Postprocess({&labels_, &scores_}), expected);
}

TEST_F(PageVisibilityModelExecutorTest, DequantizesUnsignedScores) {
  std::array<uint8_t, 2> values = {128, 132};
  SetScores(kTfLiteUInt8, values, 0.25f, 128);
  EXPECT_EQ(executor_.Postprocess({&scores_, &labels_}),
            (Output{{"NOT-SENSITIVE", 0.0f}, {"SENSITIVE", 1.0f}}));
}

TEST_F(PageVisibilityModelExecutorTest, DequantizesSignedScores) {
  std::array<int8_t, 2> values = {-8, 4};
  SetScores(kTfLiteInt8, values, 0.125f, -4);
  EXPECT_EQ(executor_.Postprocess({&scores_, &labels_}),
            (Output{{"NOT-SENSITIVE", -0.5f}, {"SENSITIVE", 1.0f}}));
}

TEST_F(PageVisibilityModelExecutorTest, DequantizesInt16Scores) {
  std::array<int16_t, 2> values = {-300, 700};
  SetScores(kTfLiteInt16, values, 0.25f, 100);
  EXPECT_EQ(executor_.Postprocess({&scores_, &labels_}),
            (Output{{"NOT-SENSITIVE", -100.0f}, {"SENSITIVE", 150.0f}}));
}

TEST_F(PageVisibilityModelExecutorTest, ConvertsDoubleScores) {
  std::array<double, 2> values = {0.25, 0.75};
  SetScores(kTfLiteFloat64, values);
  EXPECT_EQ(executor_.Postprocess({&scores_, &labels_}),
            (Output{{"NOT-SENSITIVE", 0.25f}, {"SENSITIVE", 0.75f}}));
}

TEST_F(PageVisibilityModelExecutorTest, ConvertsBooleanScores) {
  std::array<bool, 2> values = {false, true};
  SetScores(kTfLiteBool, values);
  EXPECT_EQ(executor_.Postprocess({&scores_, &labels_}),
            (Output{{"NOT-SENSITIVE", 0.0f}, {"SENSITIVE", 1.0f}}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsNullFloatScoreStorage) {
  scores_.data.raw = nullptr;
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsNullBooleanScoreStorage) {
  scores_.type = kTfLiteBool;
  scores_.data.raw = nullptr;
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsTruncatedScoreStorage) {
  std::array<int16_t, 2> values = {0, 1};
  SetScores(kTfLiteInt16, values);
  --scores_.bytes;
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsUnnamedScores) {
  scores_.name = nullptr;
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsUnrecognizedLabelName) {
  labels_.name = "unnamed_labels";
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsMissingOutputs) {
  EXPECT_FALSE(executor_.Postprocess({}));
  EXPECT_FALSE(executor_.Postprocess({&scores_}));
  EXPECT_FALSE(executor_.Postprocess({nullptr, &labels_}));
  EXPECT_FALSE(executor_.Postprocess({&scores_, nullptr}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsWrongScoreType) {
  scores_.type = kTfLiteInt32;
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsWrongLabelType) {
  labels_.type = kTfLiteInt32;
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, RejectsMismatchedLabelAndScoreCounts) {
  scores_.bytes = sizeof(float);
  EXPECT_FALSE(executor_.Postprocess({&scores_, &labels_}));
}

TEST_F(PageVisibilityModelExecutorTest, LoadsAndExecutesVisibilityModel) {
  base::FilePath source_root;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_root));
  base::File model_file(
      source_root.AppendASCII("components/test/data/optimization_guide")
          .AppendASCII("visibility_test_model.tflite"),
      base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(model_file.IsValid());
  base::expected<
      std::unique_ptr<PageVisibilityModelExecutor::ModelExecutionTask>,
      ExecutionStatus>
      model = executor_.GetBuildModelExecutionTaskCallback().Run(model_file);
  ASSERT_TRUE(model.has_value());
  ExecutionStatus status = ExecutionStatus::kUnknown;
  std::optional<Output> output =
      executor_.Execute(model->get(), &status, "some text");
  ASSERT_TRUE(output.has_value());
  EXPECT_EQ(status, ExecutionStatus::kSuccess);
  ASSERT_EQ(output->size(), 26u);
  EXPECT_EQ(output->front().first, "NOT-SENSITIVE");
  for (const auto& [label, score] : *output) {
    EXPECT_FALSE(label.empty());
    EXPECT_GE(score, 0.0f);
    EXPECT_LE(score, 1.0f);
  }
}

}  // namespace
}  // namespace page_content_annotations
