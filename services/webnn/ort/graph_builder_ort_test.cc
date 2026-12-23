// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/ort/graph_builder_ort.h"

#include <array>
#include <cstdint>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/webnn/ort/test_base_ort.h"
#include "services/webnn/public/cpp/execution_providers_info.h"
#include "services/webnn/public/cpp/operand_descriptor.h"
#include "services/webnn/public/mojom/webnn_error.mojom.h"
#include "services/webnn/public/mojom/webnn_graph.mojom.h"
#include "services/webnn/public/mojom/webnn_graph_builder.mojom.h"
#include "services/webnn/webnn_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webnn::ort {

namespace {

// A small tensor byte length limit for testing.
constexpr uint64_t kTensorByteLengthLimit = 128;
constexpr uint32_t kMaxInt32ElementCount =
    kTensorByteLengthLimit / sizeof(int32_t);
constexpr uint32_t kMaxInt64ElementCount =
    kTensorByteLengthLimit / sizeof(int64_t);

}  // namespace

class WebNNOrtGraphBuilderTest : public TestBaseOrt {
 protected:
  WebNNOrtGraphBuilderTest() {
    // GraphInfoBuilder::BuildConstant() also sends the constant data through
    // `graph_builder_remote_`. GraphBuilderOrt doesn't read it, so the
    // receiver is dropped.
    std::ignore = graph_builder_remote_.BindNewPipeAndPassReceiver();
  }

  base::expected<std::unique_ptr<ModelEditor::ModelInfo>, mojom::ErrorPtr>
  Build(const GraphInfoBuilder& builder,
        EpWorkarounds ep_workarounds = EpWorkarounds()) {
    ContextProperties context_properties = GetContextPropertiesForTesting();
    context_properties.tensor_byte_length_limit = kTensorByteLengthLimit;
    return GraphBuilderOrt::CreateAndBuild(
        builder.GetGraphInfo(), std::move(context_properties), ep_workarounds,
        /*constant_operands=*/{});
  }

  static EpWorkarounds LogicalNotConstantInputWorkaround() {
    EpWorkarounds ep_workarounds;
    ep_workarounds.logical_not_constant_input_unsupported = true;
    return ep_workarounds;
  }

  static EpWorkarounds ConstantOnlyOpsWorkaround() {
    EpWorkarounds ep_workarounds;
    ep_workarounds.constant_only_ops_unsupported = true;
    return ep_workarounds;
  }

  // Builds a zero-filled constant.
  static OperandId BuildZeroConstant(GraphInfoBuilder& builder,
                                     const std::vector<uint32_t>& shape,
                                     OperandDataType data_type) {
    const std::vector<uint8_t> bytes(
        OperandDescriptor::CreateForDeserialization(data_type, shape, {})
            ->PackedByteLength());
    return builder.BuildConstant(shape, data_type, bytes);
  }

  // Builds a convTranspose2d with input [1, 1, 3, 3], filter [1, 1, 3, 3] and
  // strides [2, 2], so the effective filter extent of both spatial dimensions
  // is 3 - 1 = 2 and the output size is 2 * (3 - 1) + 3 + output padding -
  // beginning padding - ending padding. `padding` is in the order of beginning
  // height, ending height, beginning width and ending width.
  void BuildConvTranspose2d(GraphInfoBuilder& builder,
                            const std::vector<uint32_t>& padding,
                            const std::vector<uint32_t>& output_padding = {0,
                                                                           0}) {
    OperandId input =
        builder.BuildInput("input", {1, 1, 3, 3}, OperandDataType::kFloat32);
    OperandId filter =
        builder.BuildInput("filter", {1, 1, 3, 3}, OperandDataType::kFloat32);
    OperandId output = builder.BuildOutput(
        "output",
        {1, 1, 7 + output_padding[0] - padding[0] - padding[1],
         7 + output_padding[1] - padding[2] - padding[3]},
        OperandDataType::kFloat32);
    builder.BuildConv2d(
        mojom::Conv2d::Kind::kTransposed, input, filter, output,
        BuildConv2dAttributes{.padding = padding, .strides = {2, 2}},
        /*bias_operand_id=*/std::nullopt);
  }

  static EpWorkarounds ConvTranspose2dPaddingWorkaround() {
    EpWorkarounds ep_workarounds;
    ep_workarounds.conv_transpose2d_padding_beyond_filter_extent_unsupported =
        true;
    return ep_workarounds;
  }

  base::test::TaskEnvironment task_environment_;
  mojo::Remote<mojom::WebNNGraphBuilder> graph_builder_remote_;
};

// The int32 indices are within the byte length limit, but the int64 indices
// inserted for ONNX GatherND exceed it.
TEST_F(WebNNOrtGraphBuilderTest, GatherNDInt64IndicesOverByteLengthLimit) {
  const uint32_t n = kMaxInt32ElementCount;
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input = builder.BuildInput("input", {n}, OperandDataType::kFloat32);
  OperandId indices =
      builder.BuildInput("indices", {n, 1}, OperandDataType::kInt32);
  OperandId output =
      builder.BuildOutput("output", {n}, OperandDataType::kFloat32);
  builder.BuildGatherND(input, indices, output);

  auto result = Build(builder);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

// The int64 indices inserted for ONNX GatherND are within the byte length
// limit.
TEST_F(WebNNOrtGraphBuilderTest, GatherNDInt64IndicesWithinByteLengthLimit) {
  const uint32_t n = kMaxInt64ElementCount;
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input = builder.BuildInput("input", {n}, OperandDataType::kFloat32);
  OperandId indices =
      builder.BuildInput("indices", {n, 1}, OperandDataType::kInt32);
  OperandId output =
      builder.BuildOutput("output", {n}, OperandDataType::kFloat32);
  builder.BuildGatherND(input, indices, output);

  EXPECT_TRUE(Build(builder).has_value());
}

// The int32 indices are within the byte length limit, but the int64 indices
// inserted for ONNX ScatterND exceed it.
TEST_F(WebNNOrtGraphBuilderTest, ScatterNDInt64IndicesOverByteLengthLimit) {
  const uint32_t n = kMaxInt32ElementCount;
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input = builder.BuildInput("input", {n}, OperandDataType::kFloat32);
  OperandId indices =
      builder.BuildInput("indices", {n, 1}, OperandDataType::kInt32);
  OperandId updates =
      builder.BuildInput("updates", {n}, OperandDataType::kFloat32);
  OperandId output =
      builder.BuildOutput("output", {n}, OperandDataType::kFloat32);
  builder.BuildScatterND(input, indices, updates, output);

  auto result = Build(builder);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

// The int32 output is within the byte length limit, but the inserted int64
// output of ONNX ArgMax exceeds it.
TEST_F(WebNNOrtGraphBuilderTest, ArgMaxInt64OutputOverByteLengthLimit) {
  const uint32_t n = kMaxInt32ElementCount;
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input =
      builder.BuildInput("input", {n, 1}, OperandDataType::kFloat32);
  OperandId output =
      builder.BuildOutput("output", {n, 1}, OperandDataType::kInt32);
  builder.BuildArgMinMax(mojom::ArgMinMax::Kind::kMax, input, output,
                         /*axis=*/1, /*keep_dimensions=*/true);

  auto result = Build(builder);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

// The input of logicalNot is computed only from constants, through several
// operations.
TEST_F(WebNNOrtGraphBuilderTest, LogicalNotOfConstantChainUnsupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  const std::array<float, 4> data = {-1.0f, 0.0f, 1.0f, 2.0f};
  OperandId constant = builder.BuildConstant(
      {4}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, data));
  OperandId hard_swish =
      builder.BuildIntermediateOperand({4}, OperandDataType::kFloat32);
  builder.BuildHardSwish(constant, hard_swish);
  const std::array<float, 1> scale_data = {0.5f};
  OperandId scale = builder.BuildConstant(
      {1}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, scale_data));
  const std::array<uint8_t, 1> zero_point_data = {1};
  OperandId zero_point =
      builder.BuildConstant({1}, OperandDataType::kUint8, zero_point_data);
  OperandId quantized =
      builder.BuildIntermediateOperand({4}, OperandDataType::kUint8);
  builder.BuildQuantizeLinear(hard_swish, scale, zero_point, quantized);
  OperandId output =
      builder.BuildOutput("output", {4}, OperandDataType::kUint8);
  builder.BuildElementWiseUnary(mojom::ElementWiseUnary::Kind::kLogicalNot,
                                quantized, output);

  auto result = Build(builder, LogicalNotConstantInputWorkaround());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

// The input of logicalNot is the output of a logical operation on a graph
// input, which only exists as a bool tensor when logicalNot is built.
TEST_F(WebNNOrtGraphBuilderTest, LogicalNotOfComparisonWithInputSupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input = builder.BuildInput("input", {4}, OperandDataType::kFloat32);
  const std::array<float, 4> data = {0.0f, 1.0f, 2.0f, 3.0f};
  OperandId constant = builder.BuildConstant(
      {4}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, data));
  OperandId greater =
      builder.BuildIntermediateOperand({4}, OperandDataType::kUint8);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kGreater,
                                 input, constant, greater);
  OperandId output =
      builder.BuildOutput("output", {4}, OperandDataType::kUint8);
  builder.BuildElementWiseUnary(mojom::ElementWiseUnary::Kind::kLogicalNot,
                                greater, output);

  EXPECT_TRUE(Build(builder, LogicalNotConstantInputWorkaround()).has_value());
}

TEST_F(WebNNOrtGraphBuilderTest, NotEqualOfInputAndConstantSupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId lhs = builder.BuildInput("input", {4}, OperandDataType::kFloat32);
  const std::array<float, 4> rhs_data = {0.0f, 2.0f, 2.0f, 4.0f};
  OperandId rhs = builder.BuildConstant(
      {4}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, rhs_data));
  OperandId output =
      builder.BuildOutput("output", {4}, OperandDataType::kUint8);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kNotEqual, lhs,
                                 rhs, output);

  EXPECT_TRUE(Build(builder, LogicalNotConstantInputWorkaround()).has_value());
}

TEST_F(WebNNOrtGraphBuilderTest, Conv2dOfConstantsUnsupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId quantized =
      BuildZeroConstant(builder, {1, 1, 4, 4}, OperandDataType::kUint8);
  OperandId scale =
      BuildZeroConstant(builder, {1, 1, 1, 1}, OperandDataType::kFloat32);
  OperandId zero_point =
      BuildZeroConstant(builder, {1, 1, 1, 1}, OperandDataType::kUint8);
  OperandId dequantized =
      builder.BuildIntermediateOperand({1, 1, 4, 4}, OperandDataType::kFloat32);
  builder.BuildDequantizeLinear(quantized, scale, zero_point, dequantized);
  OperandId filter =
      BuildZeroConstant(builder, {1, 1, 1, 1}, OperandDataType::kFloat32);
  OperandId output =
      builder.BuildOutput("output", {1, 1, 4, 4}, OperandDataType::kFloat32);
  builder.BuildConv2d(mojom::Conv2d::Kind::kDirect, dequantized, filter, output,
                      BuildConv2dAttributes(),
                      /*bias_operand_id=*/std::nullopt);

  auto result = Build(builder, ConstantOnlyOpsWorkaround());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
  EXPECT_TRUE(Build(builder).has_value());
}

TEST_F(WebNNOrtGraphBuilderTest, Pool2dOfConstantUnsupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input =
      BuildZeroConstant(builder, {1, 1, 4, 4}, OperandDataType::kFloat16);
  OperandId output =
      builder.BuildOutput("output", {1, 1, 1, 1}, OperandDataType::kFloat16);
  BuildPool2dAttributes attributes;
  attributes.window_dimensions = {4, 4};
  builder.BuildPool2d(mojom::Pool2d::Kind::kAveragePool2d, input, output,
                      attributes);

  auto result = Build(builder, ConstantOnlyOpsWorkaround());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

TEST_F(WebNNOrtGraphBuilderTest, ReduceMeanOfConstantUnsupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input =
      BuildZeroConstant(builder, {2, 2}, OperandDataType::kFloat32);
  OperandId output =
      builder.BuildOutput("output", {2}, OperandDataType::kFloat32);
  builder.BuildReduce(mojom::Reduce::Kind::kMean, input, output, {1},
                      /*keep_dimensions=*/false);

  auto result = Build(builder, ConstantOnlyOpsWorkaround());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

TEST_F(WebNNOrtGraphBuilderTest, PowOfConstantsUnsupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId lhs = BuildZeroConstant(builder, {1, 1}, OperandDataType::kFloat32);
  OperandId rhs = BuildZeroConstant(builder, {2, 2}, OperandDataType::kFloat32);
  OperandId output =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kPow, lhs, rhs,
                                 output);

  auto result = Build(builder, ConstantOnlyOpsWorkaround());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

TEST_F(WebNNOrtGraphBuilderTest, PowOfConstantsWithUnbroadcastBaseSupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId lhs = BuildZeroConstant(builder, {2, 2}, OperandDataType::kFloat32);
  OperandId rhs = BuildZeroConstant(builder, {1, 1}, OperandDataType::kFloat32);
  OperandId output =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kPow, lhs, rhs,
                                 output);

  EXPECT_TRUE(Build(builder, ConstantOnlyOpsWorkaround()).has_value());
}

TEST_F(WebNNOrtGraphBuilderTest, ReduceMeanOfInputSupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input =
      builder.BuildInput("input", {2, 2}, OperandDataType::kFloat32);
  OperandId output =
      builder.BuildOutput("output", {2}, OperandDataType::kFloat32);
  builder.BuildReduce(mojom::Reduce::Kind::kMean, input, output, {1},
                      /*keep_dimensions=*/false);

  EXPECT_TRUE(Build(builder, ConstantOnlyOpsWorkaround()).has_value());
}

TEST_F(WebNNOrtGraphBuilderTest,
       Conv2dOfConstantSupportedWithOnlyLogicalNotWorkaround) {
  GraphInfoBuilder builder(graph_builder_remote_);
  OperandId input =
      BuildZeroConstant(builder, {1, 1, 4, 4}, OperandDataType::kFloat16);
  OperandId filter =
      BuildZeroConstant(builder, {1, 1, 1, 1}, OperandDataType::kFloat16);
  OperandId output =
      builder.BuildOutput("output", {1, 1, 4, 4}, OperandDataType::kFloat16);
  builder.BuildConv2d(mojom::Conv2d::Kind::kDirect, input, filter, output,
                      BuildConv2dAttributes(),
                      /*bias_operand_id=*/std::nullopt);

  EXPECT_TRUE(Build(builder, LogicalNotConstantInputWorkaround()).has_value());
}

// The beginning height padding 3 is larger than the effective filter extent 2.
TEST_F(WebNNOrtGraphBuilderTest,
       ConvTranspose2dBeginningPaddingBeyondFilterExtentUnsupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  BuildConvTranspose2d(builder, /*padding=*/{3, 0, 0, 0});

  auto result = Build(builder, ConvTranspose2dPaddingWorkaround());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

// The ending width padding 4 is larger than the effective filter extent 2 plus
// the output padding 1.
TEST_F(WebNNOrtGraphBuilderTest,
       ConvTranspose2dEndingPaddingBeyondFilterExtentUnsupported) {
  GraphInfoBuilder builder(graph_builder_remote_);
  BuildConvTranspose2d(builder, /*padding=*/{0, 0, 0, 4},
                       /*output_padding=*/{0, 1});

  auto result = Build(builder, ConvTranspose2dPaddingWorkaround());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojom::Error::Code::kNotSupportedError);
}

// The beginning padding 2 equals the effective filter extent 2, and the ending
// padding 3 equals the effective filter extent 2 plus the output padding 1.
TEST_F(WebNNOrtGraphBuilderTest, ConvTranspose2dPaddingWithinFilterExtent) {
  GraphInfoBuilder builder(graph_builder_remote_);
  BuildConvTranspose2d(builder, /*padding=*/{2, 3, 2, 3},
                       /*output_padding=*/{1, 1});

  EXPECT_TRUE(Build(builder, ConvTranspose2dPaddingWorkaround()).has_value());
}

// Without the workaround, padding larger than the filter extent is supported.
TEST_F(WebNNOrtGraphBuilderTest,
       ConvTranspose2dPaddingBeyondFilterExtentSupportedByDefault) {
  GraphInfoBuilder builder(graph_builder_remote_);
  BuildConvTranspose2d(builder, /*padding=*/{3, 0, 0, 0});

  EXPECT_TRUE(Build(builder).has_value());
}

TEST(WebNNOrtEpWorkaroundsTest,
     OpenVINOConvTranspose2dPaddingBeyondFilterExtentUnsupported) {
  EXPECT_TRUE(GetEpWorkaroundsForEp(kOpenVINOExecutionProvider)
                  .conv_transpose2d_padding_beyond_filter_extent_unsupported);
}

TEST(WebNNOrtEpWorkaroundsTest,
     MergeConvTranspose2dPaddingBeyondFilterExtentUnsupported) {
  EpWorkarounds ep_workarounds;
  ep_workarounds |= GetEpWorkaroundsForEp(kOpenVINOExecutionProvider);
  EXPECT_TRUE(
      ep_workarounds.conv_transpose2d_padding_beyond_filter_extent_unsupported);
}

}  // namespace webnn::ort
