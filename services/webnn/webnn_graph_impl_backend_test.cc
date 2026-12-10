// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <cmath>
#include <concepts>
#include <optional>
#include <type_traits>

#include "base/compiler_specific.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/webnn/buildflags.h"
#include "services/webnn/public/cpp/webnn_types.h"
#include "services/webnn/public/mojom/features.mojom-features.h"
#include "services/webnn/public/mojom/webnn_compiler_context.mojom.h"
#include "services/webnn/public/mojom/webnn_context.mojom.h"
#include "services/webnn/public/mojom/webnn_context_provider.mojom.h"
#include "services/webnn/public/mojom/webnn_graph.mojom.h"
#include "services/webnn/public/mojom/webnn_graph_builder.mojom.h"
#include "services/webnn/public/mojom/webnn_tensor.mojom.h"
#include "services/webnn/webnn_context_impl.h"
#include "services/webnn/webnn_context_provider_impl.h"
#include "services/webnn/webnn_test_environment.h"
#include "services/webnn/webnn_test_utils.h"
#include "services/webnn/webnn_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/fp16/src/include/fp16.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(WEBNN_USE_LITERT)
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "services/webnn/public/cpp/in_process_context_provider.h"  // nogncheck
#include "services/webnn/public/cpp/webgpu_context_properties.h"
#include "third_party/dawn/include/dawn/dawn_proc_table.h"
#include "third_party/litert/buildflags.h"  // nogncheck
#endif                                      // BUILDFLAG(WEBNN_USE_LITERT)

namespace webnn::test {

namespace {

struct TensorRemoteAndHandle {
  mojo::AssociatedRemote<mojom::WebNNTensor> remote;
  blink::WebNNTensorToken handle;
};

TensorRemoteAndHandle CreateTensor(
    mojo::Remote<mojom::WebNNContext>& context_remote,
    mojom::TensorInfoPtr tensor_info) {
  mojo::AssociatedRemote<mojom::WebNNTensor> webnn_tensor_remote;

  base::test::TestFuture<mojom::CreateTensorResultPtr> create_tensor_future;
  context_remote->CreateTensor(std::move(tensor_info),
                               create_tensor_future.GetCallback());
  mojom::CreateTensorResultPtr create_tensor_result =
      create_tensor_future.Take();
  EXPECT_TRUE(create_tensor_result->is_success());
  webnn_tensor_remote.Bind(
      std::move(create_tensor_result->get_success()->tensor_remote));
  EXPECT_TRUE(webnn_tensor_remote.is_bound());

  return TensorRemoteAndHandle{
      .remote = std::move(webnn_tensor_remote),
      .handle = create_tensor_result->get_success()->tensor_handle};
}

TensorRemoteAndHandle CreateTensorWithValues(
    mojo::Remote<mojom::WebNNContext>& context_remote,
    mojom::TensorInfoPtr tensor_info,
    base::span<const uint8_t> data) {
  auto remote_and_handle = CreateTensor(context_remote, std::move(tensor_info));
  remote_and_handle.remote->WriteTensor(mojo_base::BigBuffer(data));
  return remote_and_handle;
}

template <typename T>
std::vector<T> BigBufferToVector(const mojo_base::BigBuffer& big_buffer) {
  std::vector<T> data(big_buffer.size() / sizeof(T));
  UNSAFE_TODO(memcpy(data.data(), big_buffer.data(), big_buffer.size()));
  return data;
}

enum class BuildAndComputeExpectation { kSuccess, kCreateGraphFailure };

template <typename InputDataType, typename OutputDataType = InputDataType>
[[nodiscard]] base::flat_map<std::string, std::vector<OutputDataType>>
BuildAndCompute(
    mojo::Remote<mojom::WebNNContext>& context_remote,
    mojo::Remote<mojom::WebNNGraphBuilder> graph_builder_remote,
    mojom::GraphInfoPtr graph_info,
    base::flat_map<std::string, base::span<const InputDataType>> named_inputs,
    BuildAndComputeExpectation expectation =
        BuildAndComputeExpectation::kSuccess) {
  // Create input tensors.
  std::vector<std::pair<std::string, TensorRemoteAndHandle>>
      named_input_remotes_and_handles;
  named_input_remotes_and_handles.reserve(graph_info->input_operands.size());

  for (OperandId operand_id : graph_info->input_operands) {
    const mojom::Operand& operand =
        *graph_info->operands.at(operand_id.value());
    EXPECT_TRUE(operand.name.has_value());

    auto it = named_inputs.find(*operand.name);
    EXPECT_TRUE(it != named_inputs.end());

    auto tensor_info = mojom::TensorInfo::New(
        operand.descriptor, MLTensorUsage{MLTensorUsageFlags::kWrite});
    base::span<const uint8_t> data;
    if constexpr (std::floating_point<InputDataType>) {
      // Floating point types do not have unique object representations, but
      // this code appears to be using a byte span to type-erase, which is fine.
      data = base::as_byte_span(base::allow_nonunique_obj, it->second);
    } else {
      data = base::as_byte_span(it->second);
    }
    named_input_remotes_and_handles.emplace_back(
        *operand.name,
        CreateTensorWithValues(context_remote, std::move(tensor_info), data));
  }

  // Create output tensors.
  std::vector<std::pair<std::string, TensorRemoteAndHandle>>
      named_output_remotes_and_handles;
  named_output_remotes_and_handles.reserve(graph_info->output_operands.size());

  for (OperandId operand_id : graph_info->output_operands) {
    const mojom::Operand& operand =
        *graph_info->operands.at(operand_id.value());
    EXPECT_TRUE(operand.name.has_value());

    auto tensor_info = mojom::TensorInfo::New(
        operand.descriptor, MLTensorUsage{MLTensorUsageFlags::kRead});
    named_output_remotes_and_handles.emplace_back(
        *operand.name, CreateTensor(context_remote, std::move(tensor_info)));
  }

  // The GraphImpl should be built successfully.
  base::test::TestFuture<
      base::expected<mojom::CreateGraphSuccessPtr, mojom::ErrorPtr>>
      create_graph_future;
  graph_builder_remote->CreateGraph(std::move(graph_info),
                                    create_graph_future.GetCallback());
  auto create_graph_result = create_graph_future.Take();

  switch (expectation) {
    case BuildAndComputeExpectation::kSuccess:
      EXPECT_TRUE(create_graph_result.has_value())
          << create_graph_result.error()->message;
      break;
    case BuildAndComputeExpectation::kCreateGraphFailure:
      EXPECT_FALSE(create_graph_result.has_value());
      return {};
  }

  blink::WebNNGraphToken graph_token = create_graph_result.value()->graph_token;

  std::vector<std::pair<std::string, blink::WebNNTensorToken>>
      named_input_handles;
  named_input_handles.reserve(named_input_remotes_and_handles.size());
  std::ranges::transform(
      named_input_remotes_and_handles, std::back_inserter(named_input_handles),
      [](const auto& input) {
        return std::make_pair(input.first, input.second.handle);
      });

  std::vector<std::pair<std::string, blink::WebNNTensorToken>>
      named_output_handles;
  named_output_handles.reserve(named_output_remotes_and_handles.size());
  std::ranges::transform(
      named_output_remotes_and_handles,
      std::back_inserter(named_output_handles), [](const auto& output) {
        return std::make_pair(output.first, output.second.handle);
      });

  // The GraphImpl should compute successfully.
  context_remote->Dispatch(graph_token, named_input_handles,
                           named_output_handles);

  // Read back the results from the output buffers.
  std::vector<std::pair<std::string, std::vector<OutputDataType>>>
      named_output_results;
  named_output_results.reserve(named_output_remotes_and_handles.size());
  for (auto& output : named_output_remotes_and_handles) {
    base::test::TestFuture<mojom::ReadTensorResultPtr> read_tensor_future;
    output.second.remote->ReadTensor(read_tensor_future.GetCallback());
    mojom::ReadTensorResultPtr result = read_tensor_future.Take();
    EXPECT_FALSE(result->is_error());
    named_output_results.emplace_back(
        output.first, BigBufferToVector<OutputDataType>(result->get_buffer()));
  }

  EXPECT_EQ(expectation, BuildAndComputeExpectation::kSuccess);

  return base::flat_map<std::string, std::vector<OutputDataType>>(
      std::move(named_output_results));
}

void VerifyFloatDataIsEqual(base::span<const float> data,
                            base::span<const float> expected_data) {
  float epsilon = 1e-5;
  EXPECT_THAT(data,
              testing::Pointwise(testing::FloatNear(epsilon), expected_data));
}

// Convert a vector of 32-bit floating-point data to a vector of 16-bit
// floating-point data, both in IEEE precision format.
std::vector<Float16> Float16FromFloat32(const std::vector<float>& fp32_data) {
  std::vector<Float16> fp16_data;
  fp16_data.reserve(fp32_data.size());

  for (size_t i = 0; i < fp32_data.size(); i++) {
    fp16_data.push_back(
        Float16{.data = fp16_ieee_from_fp32_value(fp32_data[i])});
  }

  return fp16_data;
}

// Convert a vector of 16-bit floating-point data to a vector of 32-bit
// floating-point data, both in IEEE precision format.
std::vector<float> Float16ToFloat32(const std::vector<Float16>& fp16_data) {
  std::vector<float> fp32_data;
  fp32_data.reserve(fp16_data.size());

  for (size_t i = 0; i < fp16_data.size(); i++) {
    fp32_data.push_back(fp16_ieee_to_fp32_value(fp16_data[i].data));
  }

  return fp32_data;
}

template <typename T>
struct OperandInfo {
  OperandDataType type;
  std::vector<uint32_t> dimensions;
  std::vector<T> values;
#if BUILDFLAG(IS_MAC)
  OperandInfo<int32_t> ToInt32() {
    return OperandInfo<int32_t>{
        .type = OperandDataType::kInt32,
        .dimensions = dimensions,
        .values = std::vector<int32_t>(values.begin(), values.end())};
  }
#endif  // BUILDFLAG(IS_MAC)
};

void VerifyIsEqual(base::span<const float> actual,
                   const OperandInfo<float>& expected) {
  VerifyFloatDataIsEqual(actual, expected.values);
}

template <typename T>
void VerifyIsEqual(base::span<const T> actual, const OperandInfo<T>& expected) {
  EXPECT_EQ(actual, expected.values);
}

std::string_view GetBaseTestName(std::string_view test_name) {
  const size_t slash_pos = test_name.find('/');
  if (slash_pos != std::string_view::npos) {
    return test_name.substr(0, slash_pos);
  }
  return test_name;
}

}  // namespace

#if BUILDFLAG(IS_MAC)
class WebNNGraphImplBackendTest : public testing::Test,
                                  public testing::WithParamInterface<bool> {
 public:
  WebNNGraphImplBackendTest()
      : scoped_feature_list_(
            webnn::mojom::features::kWebMachineLearningNeuralNetwork) {}

  bool IsIncognito() const { return GetParam(); }
  void SetUp() override;
  void SetUpBase();
  void TearDown() override;

  mojo::Remote<mojom::WebNNGraphBuilder> BindNewGraphBuilderRemote();

  mojo::Remote<mojom::WebNNContext>& context() { return webnn_context_; }
  mojo::Remote<mojom::WebNNCompilerContext>& compiler_context() {
    return compiler_context_;
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;

  WebNNTestEnvironment webnn_test_environment_;
  mojo::Remote<mojom::WebNNContextProvider> provider_remote_;
  mojo::Remote<mojom::WebNNContext> webnn_context_;
  mojo::Remote<mojom::WebNNCompilerContext> compiler_context_;
};

void WebNNGraphImplBackendTest::SetUp() {
  if (base::mac::MacOSVersion() < 14'00'00) {
    GTEST_SKIP() << "Skipping test because WebNN is not supported on Mac OS "
                 << base::mac::MacOSVersion();
  }
  const std::string_view current_test_name =
      ::testing::UnitTest::GetInstance()->current_test_info()->name();
  // Keep this list sorted by the operator being tested.
  static auto kSupportedTests = base::MakeFixedFlatSet<std::string_view>({
      "BuildAndComputeSingleOperatorClamp",
      "BuildAndComputeConcatWithConstants",
      "RejectPool2dWithPaddingGreaterOrEqualToWindow",
      "BuildAndComputeSingleOperatorRelu",
      "BuildAndComputeSingleOperatorTanh",
      "BuildAndComputeGraphWithTwoTranspose",
      "DestroyContextDuringBuild",
  });
  if (!kSupportedTests.contains(GetBaseTestName(current_test_name))) {
    GTEST_SKIP() << "Skipping test because the operator is not yet supported.";
  }

  SetUpBase();
}
#endif  // BUILDFLAG(IS_MAC)

// TODO(crbug.com/325612086): Parameterize these tests for different backends.
#if (BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)) && \
    !BUILDFLAG(IS_MAC)
class WebNNGraphImplBackendTest : public testing::Test,
                                  public testing::WithParamInterface<bool> {
 public:
  WebNNGraphImplBackendTest()
      : scoped_feature_list_(
            webnn::mojom::features::kWebMachineLearningNeuralNetwork) {}

  bool IsIncognito() const { return GetParam(); }
  void SetUp() override;
  void SetUpBase();
  void TearDown() override;

  mojo::Remote<mojom::WebNNGraphBuilder> BindNewGraphBuilderRemote();

  mojo::Remote<mojom::WebNNContext>& context() { return webnn_context_; }
  mojo::Remote<mojom::WebNNCompilerContext>& compiler_context() {
    return compiler_context_;
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;

  WebNNTestEnvironment webnn_test_environment_;
  mojo::Remote<mojom::WebNNContextProvider> provider_remote_;
  mojo::Remote<mojom::WebNNContext> webnn_context_;
  mojo::Remote<mojom::WebNNCompilerContext> compiler_context_;
};

void WebNNGraphImplBackendTest::SetUp() {
  const std::string_view current_test_name =
      ::testing::UnitTest::GetInstance()->current_test_info()->name();
  // TODO: https://crbug.com/394119734 - Enable the commented-out tests after
  // fixing the bugs in the GPU delegate causing them to fail.
  static auto kSupportedTests = base::MakeFixedFlatSet<std::string_view>({
      "BuildAddWithReshapedConstantOperand",
      // "BuildAndComputeAddAndMulWithOnlyConstantInputs",
      // "BuildAndComputeAddWithOnlyConstantInputs",
      "BuildAndComputeConcatWithConstants",
      "BuildAndComputeGraphWithReshapeAsLastNode",
#if !BUILDFLAG(IS_WIN)
      "BuildAndComputeGraphWithReshapeAsIntermediateNode",
      "BuildAndComputeGraphWithSplitAndReshape",
      "BuildAndComputeGraphWithTransposeAndRelu",
      "BuildAndComputeGraphWithTransposeAndTwoOutputs",
      "BuildAndComputeGraphWithTransposeAndTwoReshape",
#endif  // !BUILDFLAG(IS_WIN)
      "BuildAndComputeGraphWithTwoOutputs",
      "BuildAndComputeGraphWithTwoRelu",
      "BuildAndComputeGraphWithTwoReshape",
      "BuildAndComputeGraphWithTwoTranspose",
      "BuildAndComputeMultipleOperatorGemm",
  // "BuildAndComputeReluWithOnlyConstantInput",
#if !BUILDFLAG(IS_WIN)
      "BuildAndComputeReshapeConcatAndClamp",
#endif  // !BUILDFLAG(IS_WIN)
      "BuildAndComputeSingleOperatorClamp",
#if !BUILDFLAG(IS_WIN)
      "BuildAndComputeSingleOperatorGruCell",
      "BuildAndComputeSingleOperatorGru",
#endif  // !BUILDFLAG(IS_WIN)
      "BuildAndComputeSingleOperatorHardSigmoid",
      "BuildAndComputeSingleOperatorHardSwish",
      // "BuildAndComputeSingleOperatorLstmCell",
      // "BuildAndComputeSingleOperatorLstm",
      // "BuildAndComputeSingleOperatorResample2d",
      "BuildAndComputeSingleOperatorTanh",
      "BuildGemmWithReshapedConstantOperand",
#if !BUILDFLAG(IS_WIN)
      "BuildMaxPoolingAsFirstOperator",
      "BuildMaxPoolingAsSecondOperator",
      "BuildMaxPoolingAsThirdOperator",
#endif  // !BUILDFLAG(IS_WIN)
      "BuildMultipleConstantsAppendingInputs",
      "BuildMultipleInputsAppendingConstants",
      "BuildSingleOperatorLayerNormalization",
      "BuildOneInputAndOneConstantOperand",
#if !BUILDFLAG(IS_WIN)
      "Conv2dIgemmPackedWeightsOverflow",
#endif  // !BUILDFLAG(IS_WIN)
      "DequantizeLinearAliasedConstantInput",
      "DestroyContextDuringBuild",
      // "FuseStandaloneActivationIntoBatchNormalization",
      // "FuseStandaloneActivationIntoConv2d",
      "FuseStandaloneActivationIntoElementWiseBinaryAdd",
      "FuseStandaloneActivationIntoGemm",
      // "FuseStandaloneActivationIntoInstanceNormalization",
      "FuseStandaloneActivationIntoLayerNormalization",
      "FuseStandaloneOperationsIntoMatmul",
      // "MultipleOutputsCanNotFuseStandaloneActivation",
      "NewGraphInputTensorIsZeroInitialized",
      "ReusedGraphInputTensorIsZeroInitialized",
  });

  if (!kSupportedTests.contains(GetBaseTestName(current_test_name))) {
    GTEST_SKIP() << "Skipping test because the operator is not yet supported.";
  }

  SetUpBase();
}
#endif  // (BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)) &&
        // !BUILDFLAG(IS_MAC)

void WebNNGraphImplBackendTest::SetUpBase() {
  webnn_test_environment_.BindWebNNContextProvider(
      provider_remote_.BindNewPipeAndPassReceiver(), IsIncognito());

  // Create the ContextImpl through context provider.
  base::test::TestFuture<mojom::CreateContextResultPtr> create_context_future;
  provider_remote_->CreateWebNNContext(
      mojom::CreateContextOptions::New(
          mojom::Device::kGpu,
          mojom::CreateContextOptions::PowerPreference::kDefault),
      create_context_future.GetCallback());
  mojom::CreateContextResultPtr create_context_result =
      create_context_future.Take();
  if (create_context_result->is_success()) {
    webnn_context_.Bind(
        std::move(create_context_result->get_success()->context_remote));
    if (create_context_result->get_success()
            ->compiler_context_remote.is_valid()) {
      compiler_context_.Bind(std::move(
          create_context_result->get_success()->compiler_context_remote));
    }
  }
  EXPECT_FALSE(create_context_result->is_error())
      << create_context_result->get_error()->message;
  EXPECT_TRUE(webnn_context_.is_bound());
#if BUILDFLAG(IS_MAC)
  if (!IsIncognito() && base::mac::MacOSVersion() >= 14'04'00 &&
      base::mac::GetCPUType() == base::mac::CPUType::kArm &&
      base::FeatureList::IsEnabled(mojom::features::kWebNNCoreML)) {
    EXPECT_THAT(webnn_test_environment_.GetContextBackendNames(),
                testing::ElementsAre("CoreML"));
    EXPECT_EQ(
        compiler_context_.is_bound(),
        base::FeatureList::IsEnabled(mojom::features::kWebNNCompilerProcess));
  }
#endif
}

void WebNNGraphImplBackendTest::TearDown() {
  // Give WebNNContext a chance to run disconnect and complete teardown.
  compiler_context_.reset();
  webnn_context_.reset();
  webnn_test_environment_.WaitForAllContextsToBeDestroyed();
}

mojo::Remote<mojom::WebNNGraphBuilder>
WebNNGraphImplBackendTest::BindNewGraphBuilderRemote() {
  mojo::Remote<mojom::WebNNGraphBuilder> remote;
  if (compiler_context_.is_bound()) {
    compiler_context_->CreateGraphBuilder(remote.BindNewPipeAndPassReceiver());
  } else {
    webnn_context_->CreateGraphBuilder(remote.BindNewPipeAndPassReceiver());
  }
  return remote;
}

struct FusibleOperationDescriptor {
  mojom::Operation::Tag kind;
  std::optional<float> alpha;
  std::optional<float> beta;
};

void BuildFusibleOperation(GraphInfoBuilder& builder,
                           const FusibleOperationDescriptor& operation,
                           OperandId input_operand_id,
                           OperandId output_operand_id) {
  switch (operation.kind) {
    case mojom::Operation::Tag::kElu: {
      CHECK(operation.alpha.has_value());
      builder.BuildElu(input_operand_id, output_operand_id, *operation.alpha);
      return;
    }
    case mojom::Operation::Tag::kHardSigmoid: {
      CHECK(operation.alpha.has_value());
      CHECK(operation.beta.has_value());
      builder.BuildHardSigmoid(input_operand_id, output_operand_id,
                               *operation.alpha, *operation.beta);
      return;
    }
    case mojom::Operation::Tag::kLeakyRelu: {
      CHECK(operation.alpha.has_value());
      builder.BuildLeakyRelu(input_operand_id, output_operand_id,
                             *operation.alpha);
      return;
    }
    case mojom::Operation::Tag::kLinear: {
      CHECK(operation.alpha.has_value());
      CHECK(operation.beta.has_value());
      builder.BuildLinear(input_operand_id, output_operand_id, *operation.alpha,
                          *operation.beta);
      return;
    }
    case mojom::Operation::Tag::kRelu:
      builder.BuildRelu(input_operand_id, output_operand_id);
      return;
    case mojom::Operation::Tag::kSigmoid:
      builder.BuildSigmoid(input_operand_id, output_operand_id);
      return;
    case mojom::Operation::Tag::kSoftplus:
      builder.BuildSoftplus(input_operand_id, output_operand_id);
      return;
    case mojom::Operation::Tag::kSoftsign:
      builder.BuildSoftsign(input_operand_id, output_operand_id);
      return;
    case mojom::Operation::Tag::kTanh:
      builder.BuildTanh(input_operand_id, output_operand_id);
      return;
    default:
      // TODO(crbug.com/345640552): Support fusing gelu.
      NOTREACHED();
  }
}

template <typename T>
struct BatchNormalizationTester {
  OperandInfo<T> input;
  OperandInfo<T> mean;
  OperandInfo<T> variance;
  std::optional<OperandInfo<T>> scale;
  std::optional<OperandInfo<T>> bias;
  BuildBatchNormalizationAttributes attributes;
  OperandInfo<T> output;

  void TestFusingOperation(
      WebNNGraphImplBackendTest& test,
      const FusibleOperationDescriptor& fusible_operation) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId mean_operand_id =
        builder.BuildInput("mean", mean.dimensions, mean.type);
    OperandId variance_operand_id =
        builder.BuildInput("variance", variance.dimensions, variance.type);
    OperandId intermediate_operand_id =
        builder.BuildIntermediateOperand(output.dimensions, output.type);
    if (scale.has_value()) {
      attributes.scale_operand_id =
          builder.BuildInput("scale", scale->dimensions, scale->type);
    }
    if (bias.has_value()) {
      attributes.bias_operand_id =
          builder.BuildInput("bias", bias->dimensions, bias->type);
    }

    builder.BuildBatchNormalization(
        input_operand_id, mean_operand_id, variance_operand_id,
        intermediate_operand_id, std::move(attributes));

    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    BuildFusibleOperation(builder, fusible_operation, intermediate_operand_id,
                          output_operand_id);

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    named_inputs.insert({"mean", mean.values});
    named_inputs.insert({"variance", variance.values});
    if (scale.has_value()) {
      named_inputs.insert({"scale", scale->values});
    }
    if (bias.has_value()) {
      named_inputs.insert({"bias", bias->values});
    }

    base::flat_map<std::string, std::vector<T>> named_outputs =
        BuildAndCompute(test.context(), std::move(remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyIsEqual(named_outputs["output"], output);
  }
};

INSTANTIATE_TEST_SUITE_P(All, WebNNGraphImplBackendTest, testing::Bool());

// Test building and computing a graph of fusing a standalone activation into
// batchNormalization automatically.
TEST_P(WebNNGraphImplBackendTest,
       FuseStandaloneActivationIntoBatchNormalization) {
  {  // Test batchNormalization with 4-D input, default axis and activation =
    // linear.
    BatchNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 2, 1, 3},
                  .values = {-1, 0, 1, 2, 3, 4}},
        .mean = {.type = OperandDataType::kFloat32,
                 .dimensions = {2},
                 .values = {0, 3}},
        .variance = {.type = OperandDataType::kFloat32,
                     .dimensions = {2},
                     .values = {1.0, 1.5}},
        .scale = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                    .dimensions = {2},
                                    .values = {1.0, 1.5}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {2},
                                   .values = {0, 1}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 2, 1, 3},
                   .values = {-8.999950000374997, 1, 10.999950000374997,
                              -1.2474078892909666, 11, 23.24740788929097}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kLinear,
                                        .alpha = 10,
                                        .beta = 1});
  }
  {
    // Test batchNormalization with 4-D input with activation = hardsigmoid.
    BatchNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 2, 1, 3},
                  .values = {-1, 0, 1, 2, 3, 4}},
        .mean = {.type = OperandDataType::kFloat32,
                 .dimensions = {2},
                 .values = {0, 3}},
        .variance = {.type = OperandDataType::kFloat32,
                     .dimensions = {2},
                     .values = {1.0, 1.5}},
        .scale = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                    .dimensions = {2},
                                    .values = {1.0, 1.5}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {2},
                                   .values = {0, 1}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 2, 1, 3},
                   .values = {1, 1, 1, 1, 1, 1}}}
        .TestFusingOperation(*this,
                             FusibleOperationDescriptor{
                                 .kind = mojom::Operation::Tag::kHardSigmoid,
                                 .alpha = 1,
                                 .beta = 3});
  }
  {
    // Test batchNormalization with 4-D input with activation = relu.
    BatchNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 2, 1, 3},
                  .values = {-1, 0, 1, 2, 3, 4}},
        .mean = {.type = OperandDataType::kFloat32,
                 .dimensions = {2},
                 .values = {0, 3}},
        .variance = {.type = OperandDataType::kFloat32,
                     .dimensions = {2},
                     .values = {1.0, 1.5}},
        .scale = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                    .dimensions = {2},
                                    .values = {1.0, 1.5}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {2},
                                   .values = {0, 1}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 2, 1, 3},
                   .values = {0, 0, 0.9999950000374997, 0, 1,
                              2.224740788929097}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kRelu});
  }
  {
    // Test batchNormalization with 4-D input with activation = softplus.
    BatchNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 2, 1, 3},
                  .values = {-100, -50, 100, 101, 102, 103}},
        .mean = {.type = OperandDataType::kFloat32,
                 .dimensions = {2},
                 .values = {0, 3}},
        .variance = {.type = OperandDataType::kFloat32,
                     .dimensions = {2},
                     .values = {1, 4}},
        .scale = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                    .dimensions = {2},
                                    .values = {1, 2}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {2},
                                   .values = {0, 1}},
        .attributes = {.epsilon = 0},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 2, 1, 3},
                   .values = {0, 0, 100, 99, 100, 101}}}
        .TestFusingOperation(*this,
                             FusibleOperationDescriptor{
                                 .kind = mojom::Operation::Tag::kSoftplus});
  }
  {
    // Test batchNormalization with 1-D input with activation = softsign.
    BatchNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {2},
                  .values = {-1, 1}},
        .mean = {.type = OperandDataType::kFloat32,
                 .dimensions = {2},
                 .values = {-1, 1}},
        .variance = {.type = OperandDataType::kFloat32,
                     .dimensions = {2},
                     .values = {1.0, 1.5}},
        .scale = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                    .dimensions = {2},
                                    .values = {1.0, 1.5}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {2},
                                   .values = {0, 1}},
        .attributes = {.axis = 0},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {2},
                   .values = {0, 0.5}}}
        .TestFusingOperation(*this,
                             FusibleOperationDescriptor{
                                 .kind = mojom::Operation::Tag::kSoftsign});
  }
}

template <typename T>
struct Conv2dTester {
  mojom::Conv2d::Kind type;
  OperandInfo<T> input;
  OperandInfo<T> filter;
  BuildConv2dAttributes attributes;
  std::optional<OperandInfo<T>> bias;
  OperandInfo<float> output;

  void TestFusingOperation(
      WebNNGraphImplBackendTest& test,
      const FusibleOperationDescriptor& fusible_operation) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId filter_operand_id = builder.BuildConstant(
        filter.dimensions, filter.type,
        base::as_byte_span(base::allow_nonunique_obj, filter.values));
    OperandId conv2d_output_operand_id =
        builder.BuildIntermediateOperand(output.dimensions, output.type);

    std::optional<OperandId> bias_operand_id;
    if (bias.has_value()) {
      bias_operand_id = builder.BuildConstant(
          bias->dimensions, bias->type,
          base::as_byte_span(base::allow_nonunique_obj, bias->values));
    }

    builder.BuildConv2d(type, input_operand_id, filter_operand_id,
                        conv2d_output_operand_id, attributes, bias_operand_id);

    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    BuildFusibleOperation(builder, fusible_operation, conv2d_output_operand_id,
                          output_operand_id);

    base::flat_map<std::string, base::span<const T>> named_inputs;

    named_inputs.insert({"input", input.values});
    base::flat_map<std::string, std::vector<T>> named_outputs =
        BuildAndCompute(test.context(), std::move(remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyIsEqual(named_outputs["output"], output);
  }
};

// Test building and computing a graph of fusing a standalone activation
// into conv2d automatically.
TEST_P(WebNNGraphImplBackendTest, FuseStandaloneActivationIntoConv2d) {
  // Test conv2d with NCHW layout, float 32 data type, bias and fusing with elu
  // activation.
  {
    Conv2dTester<float>{
        .type = mojom::Conv2d::Kind::kDirect,
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 1, 3, 3},
                  .values = {0, 1, 2, 3, 4, 5, 6, 7, 8}},
        .filter = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 1, 1},
                   .values = {1}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {1},
                                   .values = {-5}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 3, 3},
                   .values = {-0.7946096424007316, -0.7853474888890126,
                              -0.7601703453057089, -0.6917317734107099,
                              -0.5056964470628461, 0, 1, 2, 3}}}
        .TestFusingOperation(
            *this, FusibleOperationDescriptor{
                       .kind = mojom::Operation::Tag::kElu, .alpha = 0.8});
  }
  // Test conv2d with NCHW layout, float 32 data type, bias and fusing with
  // leakyRelu activation.
  {
    Conv2dTester<float>{
        .type = mojom::Conv2d::Kind::kDirect,
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 1, 4, 4},
                  .values = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
                             15}},
        .filter = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 3, 3},
                   .values = {1, 1, 1, 1, 1, 1, 1, 1, 1}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {1},
                                   .values = {-60}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 2, 2},
                   .values = {-0.3, -0.12, 21, 30}}}
        .TestFusingOperation(
            *this,
            FusibleOperationDescriptor{
                .kind = mojom::Operation::Tag::kLeakyRelu, .alpha = 0.02});
  }
  // Test conv2d with NCHW layout, float 32 data type, fusing with bias and
  // linear activation.
  {
    Conv2dTester<float>{
        .type = mojom::Conv2d::Kind::kDirect,
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 1, 5, 5},
                  .values = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,
                             13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}},
        .filter = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 3, 3},
                   .values = {1, 1, 1, 1, 1, 1, 1, 1, 1}},
        .attributes = {.padding = {1, 1, 1, 1}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {1},
                                   .values = {1}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 5, 5},
                   .values = {1.13, 1.22, 1.28, 1.34, 1.25, 1.34, 1.55,
                              1.64, 1.73, 1.52, 1.64, 2,    2.09, 2.18,
                              1.82, 1.94, 2.45, 2.54, 2.63, 2.12, 1.73,
                              2.12, 2.18, 2.24, 1.85}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kLinear,
                                        .alpha = 0.01,
                                        .beta = 1});
  }
  // Test conv2d with NCHW layout, fusing with hardSigmoid activation.
  {
    Conv2dTester<float>{
        .type = mojom::Conv2d::Kind::kDirect,
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 1, 5, 5},
                  .values = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,
                             13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}},
        .filter = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 3, 3},
                   .values = {1, 1, 1, 1, 1, 1, 1, 1, 1}},
        .attributes = {.padding = {1, 1, 1, 1}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {1},
                                   .values = {1}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 5, 5},
                   .values = {0,    0,    0, 0,    0,    0,    0, 0,    0,
                              0,    0,    0, 0.09, 0.18, 0,    0, 0.45, 0.54,
                              0.63, 0.12, 0, 0.12, 0.18, 0.24, 0}}}
        .TestFusingOperation(*this,
                             FusibleOperationDescriptor{
                                 .kind = mojom::Operation::Tag::kHardSigmoid,
                                 .alpha = 0.01,
                                 .beta = -1});
  }
  // Test conv2d with NCHW layout, fusing with sigmoid activation.
  {
    Conv2dTester<float>{
        .type = mojom::Conv2d::Kind::kDirect,
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {2, 1, 3, 3},
                  .values = {0.7529087201709872, 0.7520291960017611,
                             0.594952773514815, 0.21631854011984264,
                             0.07589348976741683, 0.15106785419828572,
                             0.12124850358598671, 0.5364335407319905,
                             0.5937089927693522, 0.9910031422560608,
                             0.36309423611370084, 0.9289673923363004,
                             0.22727376737331384, 0.5414123970044269,
                             0.0844534212564596, 0.6765284772046276,
                             0.619325655574763, 0.39292160755260475}},
        .filter = {.type = OperandDataType::kFloat32,
                   .dimensions = {3, 1, 2, 2},
                   .values = {0.14543837927656278, 0.9671129790291346,
                              0.10836050336762582, 0.320230810822804,
                              0.6952692250382182, 0.5070913293589028,
                              0.0813970738017622, 0.5303338853508432,
                              0.30721364807734, 0.4324123448833208,
                              0.9849002194630809, 0.4281076188358701}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {2, 3, 2, 2},
                   .values = {0.7077627182006836, 0.6772933602333069,
                              0.5719422101974487, 0.5999819040298462,
                              0.7236577272415161, 0.7131744623184204,
                              0.618513286113739,  0.6196115612983704,
                              0.690409243106842,  0.6519721746444702,
                              0.6102449893951416, 0.704983651638031,
                              0.6666978597640991, 0.7382584810256958,
                              0.6959947943687439, 0.5874307155609131,
                              0.7647256255149841, 0.6926159262657166,
                              0.6934033632278442, 0.6633020043373108,
                              0.7144469618797302, 0.7469926476478577,
                              0.7747598886489868, 0.7273134589195251}}}
        .TestFusingOperation(*this,
                             FusibleOperationDescriptor{
                                 .kind = mojom::Operation::Tag::kSigmoid});
  }
  // Test conv2d with NCHW layout, float 32 data type, bias and fusing with
  // softplus activation.
  {
    Conv2dTester<float>{.type = mojom::Conv2d::Kind::kDirect,
                        .input = {.type = OperandDataType::kFloat32,
                                  .dimensions = {1, 1, 2, 2},
                                  .values = {40, 48, 56, 64}},
                        .filter = {.type = OperandDataType::kFloat32,
                                   .dimensions = {1, 1, 1, 1},
                                   .values = {1}},
                        .output = {.type = OperandDataType::kFloat32,
                                   .dimensions = {1, 1, 2, 2},
                                   .values = {40, 48, 56, 64}}}
        .TestFusingOperation(*this,
                             FusibleOperationDescriptor{
                                 .kind = mojom::Operation::Tag::kSoftplus});
  }
  // Test conv2d with NCHW layout, float 32 data type, fusing with softsign
  // activation.
  {
    Conv2dTester<float>{.type = mojom::Conv2d::Kind::kDirect,
                        .input = {.type = OperandDataType::kFloat32,
                                  .dimensions = {1, 1, 3, 3},
                                  .values = {-3, -2, -1, -4, 0, 2, 1, 3, 4}},
                        .filter = {.type = OperandDataType::kFloat32,
                                   .dimensions = {1, 1, 2, 2},
                                   .values = {1, 1, 1, 1}},
                        .output = {.type = OperandDataType::kFloat32,
                                   .dimensions = {1, 1, 2, 2},
                                   .values = {-0.9, -0.5, 0, 0.9}}}
        .TestFusingOperation(*this,
                             FusibleOperationDescriptor{
                                 .kind = mojom::Operation::Tag::kSoftsign});
  }
  // Test conv2d with NCHW layout, fusing with tanh activation.
  {
    Conv2dTester<float>{
        .type = mojom::Conv2d::Kind::kDirect,
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 1, 5, 5},
                  .values = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,
                             13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}},
        .filter = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 3, 3},
                   .values = {0.05, 0.05, 0.05, 0.05, 0.05, 0.05, 0.05, 0.05,
                              0.05}},
        .attributes = {.padding = {1, 1, 1, 1}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 5, 5},
                   .values = {0.5370495669980353, 0.7818063576087741,
                              0.874053287886007,  0.9288576214547277,
                              0.8336546070121552, 0.9288576214547277,
                              0.9910074536781176, 0.9963341221150144,
                              0.9985079423323266, 0.9878803970168317,
                              0.9963341221150144, 0.9998996556706324,
                              0.9999592018254402, 0.9999834124992523,
                              0.9993931059399421, 0.9998171682522957,
                              0.9999988852198828, 0.9999995467640772,
                              0.9999998157280003, 0.999969775809118,
                              0.9985079423323266, 0.999969775809118,
                              0.9999834124992523, 0.9999908965525104,
                              0.9995503664595334}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kTanh});
  }
}

// I is the type of the inputs, both of which must be the same.
// O is the type of the output, which by default is the same as the input.
// Logical operators, however, have uint8_t (bool) as outputs.
template <typename I, typename O = I>
struct ElementWiseBinaryTester {
  OperandInfo<I> lhs;
  OperandInfo<I> rhs;
  mojom::ElementWiseBinary::Kind kind;
  OperandInfo<O> output;
  void Test(WebNNGraphImplBackendTest& helper) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        helper.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId lhs_operand_id =
        builder.BuildInput("lhs", lhs.dimensions, lhs.type);
    OperandId rhs_operand_id =
        builder.BuildInput("rhs", rhs.dimensions, rhs.type);
    auto graph_output_type = output.type;
#if BUILDFLAG(IS_MAC)
    if (output.type == OperandDataType::kUint8) {
      // macOS only supports FP16,FP32,DOUBLE,INT32 as outputs of graph.
      // For testing, we cast the output of the element-wise logical
      // operators to Int32 and set the graph output to Int32.
      graph_output_type = OperandDataType::kInt32;
    }
#endif  // BUILDFLAG(IS_MAC)
    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, graph_output_type);
    OperandId element_wise_binary_output_operand_id = output_operand_id;
#if BUILDFLAG(IS_MAC)
    if (output.type == OperandDataType::kUint8) {
      element_wise_binary_output_operand_id = builder.BuildIntermediateOperand(
          output.dimensions, OperandDataType::kUint8);
    }
#endif  // BUILDFLAG(IS_MAC)
    builder.BuildElementWiseBinary(kind, lhs_operand_id, rhs_operand_id,
                                   element_wise_binary_output_operand_id);
#if BUILDFLAG(IS_MAC)
    if (output.type == OperandDataType::kUint8) {
      builder.BuildElementWiseUnary(mojom::ElementWiseUnary::Kind::kCast,
                                    element_wise_binary_output_operand_id,
                                    output_operand_id);
    }
#endif  // BUILDFLAG(IS_MAC)

    base::flat_map<std::string, base::span<const I>> named_inputs;
    named_inputs.insert({"lhs", lhs.values});
    named_inputs.insert({"rhs", rhs.values});
    base::flat_map<std::string, std::vector<O>> named_outputs =
        BuildAndCompute<O>(std::move(remote), builder.TakeGraphInfo(),
                           std::move(named_inputs));

#if BUILDFLAG(IS_MAC)
    if (output.type == OperandDataType::kUint8) {
      VerifyIsEqual(named_outputs["output"], output.ToInt32());
      return;
    }
#endif  // BUILDFLAG(IS_MAC)

    VerifyIsEqual(named_outputs["output"], output);
  }

  void TestFusingOperation(
      WebNNGraphImplBackendTest& test,
      const FusibleOperationDescriptor& fusible_operation) {
    // Now only binary add supports fusing standalone activation.
    CHECK_EQ(kind, mojom::ElementWiseBinary::Kind::kAdd);
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId lhs_operand_id =
        builder.BuildInput("lhs", lhs.dimensions, lhs.type);
    OperandId rhs_operand_id =
        builder.BuildInput("rhs", rhs.dimensions, rhs.type);
    OperandId intermediate_operand_id =
        builder.BuildIntermediateOperand(output.dimensions, output.type);
    builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd,
                                   lhs_operand_id, rhs_operand_id,
                                   intermediate_operand_id);

    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    BuildFusibleOperation(builder, fusible_operation, intermediate_operand_id,
                          output_operand_id);

    base::flat_map<std::string, base::span<const I>> named_inputs;
    named_inputs.insert({"lhs", lhs.values});
    named_inputs.insert({"rhs", rhs.values});
    base::flat_map<std::string, std::vector<O>> named_outputs =
        BuildAndCompute<O>(test.context(), std::move(remote),
                           builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyIsEqual(named_outputs["output"], output);
  }
};

// Test building and computing a graph of fusing a standalone activation
// into elementwise binary add automatically.
TEST_P(WebNNGraphImplBackendTest,
       FuseStandaloneActivationIntoElementWiseBinaryAdd) {
  // Test add with linear activation.
  {
    ElementWiseBinaryTester<float>{
        .lhs = {.type = OperandDataType::kFloat32,
                .dimensions = {1, 2, 3, 1},
                .values = {1, 2, 3, 4, 5, 6}},
        .rhs = {.type = OperandDataType::kFloat32,
                .dimensions = {1, 2, 3, 1},
                .values = {0, 5.1, 4, 3, 2, 0}},
        .kind = mojom::ElementWiseBinary::Kind::kAdd,
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 2, 3, 1},
                   .values = {11, 72, 71, 71, 71, 61}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kLinear,
                                        .alpha = 10,
                                        .beta = 1});
  }
  // Test add with relu activation.
  {
    ElementWiseBinaryTester<float>{.lhs = {.type = OperandDataType::kFloat32,
                                           .dimensions = {1, 2, 3, 1},
                                           .values = {1, 2, 3, 4, 5, 6}},
                                   .rhs = {.type = OperandDataType::kFloat32,
                                           .dimensions = {1, 2, 3, 1},
                                           .values = {-6, 5, 4, 3, 2, -7}},
                                   .kind = mojom::ElementWiseBinary::Kind::kAdd,
                                   .output = {.type = OperandDataType::kFloat32,
                                              .dimensions = {1, 2, 3, 1},
                                              .values = {0, 7, 7, 7, 7, 0}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kRelu});
  }
}

// Test building and computing a graph in the following topology.
//         [input]
//            |
//          split
//        /       \
//   [output1]  reshape
//                 |
//             [output2]
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeGraphWithSplitAndReshape) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {2, 5}, OperandDataType::kFloat32);
  OperandId output1_operand_id =
      builder.BuildOutput("output1", {2, 2}, OperandDataType::kFloat32);
  OperandId split_operand_id =
      builder.BuildIntermediateOperand({2, 3}, OperandDataType::kFloat32);
  builder.BuildSplit(input_operand_id, {output1_operand_id, split_operand_id},
                     1);

  OperandId output_operand_id =
      builder.BuildOutput("output2", {3, 2}, OperandDataType::kFloat32);
  builder.BuildReshape(split_operand_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  // [[ 1  2  3  4  5]
  //  [ 6  7  8  9 10]] with shape (2, 5)
  std::vector<float> input_data = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  // [[1  2]
  //  [6  7]] with shape (2, 2)
  VerifyFloatDataIsEqual(named_outputs["output1"], {1, 2, 6, 7});
  // [[3  4]
  //  [5  8]
  //  [9  10]] with shape (3, 2)
  VerifyFloatDataIsEqual(named_outputs["output2"], {3, 4, 5, 8, 9, 10});
}

template <typename T>
struct UnaryOperatorTester {
  mojom::Operation::Tag tag;
  OperandInfo<T> input;
  std::optional<float> clamp_min_value;
  std::optional<float> clamp_max_value;
  std::optional<float> hard_sigmoid_alpha;
  std::optional<float> hard_sigmoid_beta;
  std::optional<float> elu_alpha;
  std::optional<float> leaky_relu_alpha;
  std::optional<float> linear_alpha;
  std::optional<float> linear_beta;
  OperandInfo<T> output;
  void Test(WebNNGraphImplBackendTest& test,
            BuildAndComputeExpectation expectation =
                BuildAndComputeExpectation::kSuccess) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    switch (tag) {
      case mojom::Operation::Tag::kClamp:
        CHECK(clamp_min_value);
        CHECK(clamp_max_value);
        builder.BuildClamp(input_operand_id, output_operand_id,
                           clamp_min_value.value(), clamp_max_value.value());
        break;
      case mojom::Operation::Tag::kElu:
        CHECK(elu_alpha);
        builder.BuildElu(input_operand_id, output_operand_id,
                         elu_alpha.value());
        break;
      case mojom::Operation::Tag::kHardSigmoid:
        builder.BuildHardSigmoid(input_operand_id, output_operand_id,
                                 hard_sigmoid_alpha, hard_sigmoid_beta);
        break;
      case mojom::Operation::Tag::kHardSwish:
        builder.BuildHardSwish(input_operand_id, output_operand_id);
        break;
      case mojom::Operation::Tag::kLeakyRelu:
        CHECK(leaky_relu_alpha);
        builder.BuildLeakyRelu(input_operand_id, output_operand_id,
                               leaky_relu_alpha.value());
        break;
      case mojom::Operation::Tag::kLinear:
        CHECK(linear_alpha);
        CHECK(linear_beta);
        builder.BuildLinear(input_operand_id, output_operand_id,
                            linear_alpha.value(), linear_beta.value());
        break;
      case mojom::Operation::Tag::kRelu:
        builder.BuildRelu(input_operand_id, output_operand_id);
        break;
      case mojom::Operation::Tag::kSigmoid:
        builder.BuildSigmoid(input_operand_id, output_operand_id);
        break;
      case mojom::Operation::Tag::kSoftplus:
        builder.BuildSoftplus(input_operand_id, output_operand_id);
        break;
      case mojom::Operation::Tag::kSoftsign:
        builder.BuildSoftsign(input_operand_id, output_operand_id);
        break;
      case mojom::Operation::Tag::kTanh:
        builder.BuildTanh(input_operand_id, output_operand_id);
        break;
      default:
        NOTREACHED();
    }

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    base::flat_map<std::string, std::vector<T>> named_outputs = BuildAndCompute(
        test.context(), std::move(remote), builder.TakeGraphInfo(),
        std::move(named_inputs), expectation);

    if (expectation == BuildAndComputeExpectation::kSuccess) {
      VerifyIsEqual(named_outputs["output"], output);
    }
  }
};

// Test building and computing a graph with single operator clamp.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorClamp) {
  {
    // Test clamp for 0-D scalar input.
    UnaryOperatorTester<float>{.tag = mojom::Operation::Tag::kClamp,
                               .input = {.type = OperandDataType::kFloat32,
                                         .dimensions = {},
                                         .values = {24}},
                               .clamp_min_value = 0,
                               .clamp_max_value = 3,
                               .output = {.type = OperandDataType::kFloat32,
                                          .dimensions = {},
                                          .values = {3}}}
        .Test(*this);
  }
}

// Test building and computing a graph with single operator hardSigmoid.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorHardSigmoid) {
  {
    // Test sigmoid for 0-D scalar input.
    UnaryOperatorTester<float>{.tag = mojom::Operation::Tag::kHardSigmoid,
                               .input = {.type = OperandDataType::kFloat32,
                                         .dimensions = {},
                                         .values = {24}},
                               .hard_sigmoid_alpha = 0.1,
                               .hard_sigmoid_beta = 3,
                               .output = {.type = OperandDataType::kFloat32,
                                          .dimensions = {},
                                          .values = {1}}}
        .Test(*this);
  }
}

// Test building and computing a graph with single operator hardSwish.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorHardSwish) {
  // Test hardSwish with a 0-D scalar input.
  {
    UnaryOperatorTester<float>{.tag = mojom::Operation::Tag::kHardSwish,
                               .input = {.type = OperandDataType::kFloat32,
                                         .dimensions = {},
                                         .values = {7.0}},
                               .output = {.type = OperandDataType::kFloat32,
                                          .dimensions = {},
                                          .values = {7.0}}}
        .Test(*this);
  }
}

// Test building and computing a graph with single operator tanh.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorTanh) {
  // Test tanh with a 0-D scalar input.
  {
    UnaryOperatorTester<float>{.tag = mojom::Operation::Tag::kTanh,
                               .input = {.type = OperandDataType::kFloat32,
                                         .dimensions = {},
                                         .values = {-1}},
                               .output = {.type = OperandDataType::kFloat32,
                                          .dimensions = {},
                                          .values = {-0.76159418}}}
        .Test(*this);
  }
}

// Test building and computing a graph with two relu operators.
//    [input]
//       |
//      relu1
//       |
//      relu2
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeGraphWithTwoRelu) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);
  OperandId relu1_output_id =
      builder.BuildIntermediateOperand({1, 2, 3, 4}, OperandDataType::kFloat32);
  builder.BuildRelu(input_operand_id, relu1_output_id);
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 2, 3, 4}, OperandDataType::kFloat32);
  builder.BuildRelu(relu1_output_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {-1, -2,  -3,  -4,  -5, -6, -7, -8,
                                   -9, -10, -11, -12, 13, 14, 15, 16,
                                   17, 18,  19,  20,  21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"],
                         {0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
                          13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24});
}

// Test building and computing a graph with two operators (reshape as the
// last node).
//    [input]
//       |
//      relu
//       |
//     reshape
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeGraphWithReshapeAsLastNode) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);
  OperandId relu_output_id =
      builder.BuildIntermediateOperand({1, 2, 3, 4}, OperandDataType::kFloat32);
  builder.BuildRelu(input_operand_id, relu_output_id);
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 1, 6, 4}, OperandDataType::kFloat32);
  builder.BuildReshape(relu_output_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1,  2,  3,  4,  5,  6,  7,  8,
                                   9,  10, 11, 12, 13, 14, 15, 16,
                                   17, 18, 19, 20, 21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], input_data);
}

// Test building and computing a graph with two operators (reshape as an
// intermediate node).
//    [input]
//       |
//    reshape
//       |
//      relu
TEST_P(WebNNGraphImplBackendTest,
       BuildAndComputeGraphWithReshapeAsIntermediateNode) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);
  OperandId reshape_output_id =
      builder.BuildIntermediateOperand({1, 1, 6, 4}, OperandDataType::kFloat32);
  builder.BuildReshape(input_operand_id, reshape_output_id);
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 1, 6, 4}, OperandDataType::kFloat32);
  builder.BuildRelu(reshape_output_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1,  2,  3,  4,  5,  6,  7,  8,
                                   9,  10, 11, 12, 13, 14, 15, 16,
                                   17, 18, 19, 20, 21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], input_data);
}

// Test building and computing a graph with two reshape operators
//    [input]
//       |
//    reshape1
//       |
//    reshape2
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeGraphWithTwoReshape) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);
  OperandId reshape_output_id =
      builder.BuildIntermediateOperand({1, 1, 6, 4}, OperandDataType::kFloat32);
  builder.BuildReshape(input_operand_id, reshape_output_id);
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 2, 3, 4}, OperandDataType::kFloat32);
  builder.BuildReshape(reshape_output_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1,  2,  3,  4,  5,  6,  7,  8,
                                   9,  10, 11, 12, 13, 14, 15, 16,
                                   17, 18, 19, 20, 21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], input_data);
}

// Test building and computing a graph with two operators and two outputs
//      [input]
//       /   \
//  reshape   relu
//     |        |
// [output1] [output2]
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeGraphWithTwoOutputs) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);
  OperandId output1_operand_id =
      builder.BuildOutput("output1", {1, 1, 6, 4}, OperandDataType::kFloat32);
  builder.BuildReshape(input_operand_id, output1_operand_id);
  OperandId output2_operand_id =
      builder.BuildOutput("output2", {1, 2, 3, 4}, OperandDataType::kFloat32);
  builder.BuildRelu(input_operand_id, output2_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {-1, -2,  -3,  -4,  -5, -6, -7, -8,
                                   -9, -10, -11, -12, 13, 14, 15, 16,
                                   17, 18,  19,  20,  21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output1"],
                         {-1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11, -12,
                          13, 14, 15, 16, 17, 18, 19, 20, 21, 22,  23,  24});
  VerifyFloatDataIsEqual(named_outputs["output2"],
                         {0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
                          13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24});
}

template <typename T>
struct GemmTester {
  OperandInfo<T> input_a;
  OperandInfo<T> input_b;
  std::optional<OperandInfo<T>> input_c;
  BuildGemmAttributes attributes;
  OperandInfo<float> output;

  void TestFusingOperation(
      WebNNGraphImplBackendTest& test,
      const FusibleOperationDescriptor& fusible_operation) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_a_operand_id =
        builder.BuildInput("input_a", input_a.dimensions, input_a.type);
    OperandId input_b_operand_id =
        builder.BuildInput("input_b", input_b.dimensions, input_b.type);
    OperandId intermediate_operand_id =
        builder.BuildIntermediateOperand(output.dimensions, output.type);
    if (input_c.has_value()) {
      attributes.c_operand_id =
          builder.BuildInput("input_c", input_c->dimensions, input_c->type);
    }

    builder.BuildGemm(input_a_operand_id, input_b_operand_id,
                      intermediate_operand_id, std::move(attributes));

    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    BuildFusibleOperation(builder, fusible_operation, intermediate_operand_id,
                          output_operand_id);

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input_a", input_a.values});
    named_inputs.insert({"input_b", input_b.values});
    if (input_c.has_value()) {
      named_inputs.insert({"input_c", input_c->values});
    }
    base::flat_map<std::string, std::vector<float>> named_outputs =
        BuildAndCompute(test.context(), std::move(remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyIsEqual(named_outputs["output"], output);
  }
};

// Test building and computing a graph of fusing a standalone activation
// into gemm automatically.
TEST_P(WebNNGraphImplBackendTest, FuseStandaloneActivationIntoGemm) {
  // Test gemm without a third input, activation = linear.
  {
    GemmTester<float>{.input_a = {.type = OperandDataType::kFloat32,
                                  .dimensions = {2, 2},
                                  .values = {1, 2, 3, 4}},
                      .input_b = {.type = OperandDataType::kFloat32,
                                  .dimensions = {2, 2},
                                  .values = {1, 2, 3, 4}},
                      .output = {.type = OperandDataType::kFloat32,
                                 .dimensions = {2, 2},
                                 .values = {71, 101, 151, 221}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kLinear,
                                        .alpha = 10,
                                        .beta = 1});
  }

  // Test gemm with a third input, activation = relu.
  {
    GemmTester<float>{
        .input_a = {.type = OperandDataType::kFloat32,
                    .dimensions = {2, 2},
                    .values = {1, 2, 3, -4}},
        .input_b = {.type = OperandDataType::kFloat32,
                    .dimensions = {2, 2},
                    .values = {1, 2, 3, 4}},
        .input_c = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                      .dimensions = {2, 2},
                                      .values = {1, 1, 1, 1}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {2, 2},
                   .values = {8, 11, 0, 0}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kRelu});
  }
}

template <typename T>
struct GruTester {
  OperandInfo<T> input;
  OperandInfo<T> weight;
  OperandInfo<T> recurrent_weight;
  uint32_t steps;
  uint32_t hidden_size;
  std::optional<OperandInfo<T>> bias;
  std::optional<OperandInfo<T>> recurrent_bias;
  std::optional<OperandInfo<T>> initial_hidden_state;
  BuildGruAttributes attributes;
  std::vector<OperandInfo<T>> outputs;

  void Test(WebNNGraphImplBackendTest& helper,
            BuildAndComputeExpectation expectation =
                BuildAndComputeExpectation::kSuccess) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        helper.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId weight_operand_id =
        builder.BuildInput("weight", weight.dimensions, weight.type);
    OperandId recurrent_weight_operand_id = builder.BuildInput(
        "recurrentWeight", recurrent_weight.dimensions, recurrent_weight.type);

    if (bias.has_value()) {
      attributes.bias_operand_id =
          builder.BuildInput("bias", bias->dimensions, bias->type);
    }
    if (recurrent_bias.has_value()) {
      attributes.recurrent_bias_operand_id = builder.BuildInput(
          "recurrentBias", recurrent_bias->dimensions, recurrent_bias->type);
    }
    if (initial_hidden_state.has_value()) {
      attributes.initial_hidden_state_operand_id = builder.BuildConstant(
          initial_hidden_state->dimensions, initial_hidden_state->type,
          base::as_byte_span(base::allow_nonunique_obj,
                             initial_hidden_state->values));
    }

    std::vector<OperandId> output_operand_ids;
    output_operand_ids.reserve(outputs.size());
    for (size_t i = 0; i < outputs.size(); ++i) {
      const auto& output = outputs[i];
      output_operand_ids.push_back(builder.BuildOutput(
          "output" + base::NumberToString(i), output.dimensions, output.type));
    }

    builder.BuildGru(input_operand_id, weight_operand_id,
                     recurrent_weight_operand_id, std::move(output_operand_ids),
                     steps, hidden_size, std::move(attributes));

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    named_inputs.insert({"weight", weight.values});
    named_inputs.insert({"recurrentWeight", recurrent_weight.values});
    if (bias.has_value()) {
      named_inputs.insert({"bias", bias->values});
    }
    if (recurrent_bias.has_value()) {
      named_inputs.insert({"recurrentBias", recurrent_bias->values});
    }

    base::flat_map<std::string, std::vector<T>> named_outputs = BuildAndCompute(
        helper.context(), std::move(remote), builder.TakeGraphInfo(),
        std::move(named_inputs), expectation);

    if (expectation == BuildAndComputeExpectation::kSuccess) {
      for (size_t i = 0; i < outputs.size(); ++i) {
        VerifyIsEqual(named_outputs["output" + base::NumberToString(i)],
                      outputs[i]);
      }
    }
  }
};

// Test building and computing a graph with single operator gru.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorGru) {
  // Test gru without bias and initial hidden state.
  {
    const uint32_t steps = 1;
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    const uint32_t num_directions = 1;
    GruTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {num_directions, 3 * hidden_size, input_size},
                   .values = std::vector<float>(
                       num_directions * 3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {num_directions, 3 * hidden_size,
                                            hidden_size},
                             .values = std::vector<float>(
                                 num_directions * 3 * hidden_size * hidden_size,
                                 1)},
        .steps = steps,
        .hidden_size = hidden_size,
        .attributes =
            {.activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs = {{.type = OperandDataType::kFloat32,
                     .dimensions = {num_directions, batch_size, hidden_size},
                     .values = {-30., -30., -30., -30., -30., -210., -210.,
                                -210., -210., -210., -552., -552., -552., -552.,
                                -552.}}}}
        .Test(*this);
  }
  // Test gru with number directions = 2.
  {
    const uint32_t steps = 1;
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    const uint32_t num_directions = 2;
    GruTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {num_directions, 3 * hidden_size, input_size},
                   .values = std::vector<float>(
                       num_directions * 3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {num_directions, 3 * hidden_size,
                                            hidden_size},
                             .values = std::vector<float>(
                                 num_directions * 3 * hidden_size * hidden_size,
                                 1)},
        .steps = steps,
        .hidden_size = hidden_size,
        .attributes =
            {.direction = mojom::RecurrentNetworkDirection::kBoth,
             .activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs = {{.type = OperandDataType::kFloat32,
                     .dimensions = {num_directions, batch_size, hidden_size},
                     .values = {-30.,  -30.,  -30.,  -30.,  -30.,  -210.,
                                -210., -210., -210., -210., -552., -552.,
                                -552., -552., -552., -30.,  -30.,  -30.,
                                -30.,  -30.,  -210., -210., -210., -210.,
                                -210., -552., -552., -552., -552., -552.}}}}
        .Test(*this);
  }
  // Test gru with steps = 2.
  {
    const uint32_t steps = 2;
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    const uint32_t num_directions = 2;
    GruTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9, 1, 2, 3, 4, 5, 6, 7, 8,
                             9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {num_directions, 3 * hidden_size, input_size},
                   .values = std::vector<float>(
                       num_directions * 3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {num_directions, 3 * hidden_size,
                                            hidden_size},
                             .values = std::vector<float>(
                                 num_directions * 3 * hidden_size * hidden_size,
                                 1)},
        .steps = steps,
        .hidden_size = hidden_size,
        .attributes =
            {.direction = mojom::RecurrentNetworkDirection::kBoth,
             .activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs = {{.type = OperandDataType::kFloat32,
                     .dimensions = {num_directions, batch_size, hidden_size},
                     .values = {6.,  6.,  6.,  6.,  6.,  15., 15., 15.,
                                15., 15., 24., 24., 24., 24., 24., 6.,
                                6.,  6.,  6.,  6.,  15., 15., 15., 15.,
                                15., 24., 24., 24., 24., 24.}}}}
        .Test(*this);
  }
  // Test gru with bias and recurrentbias.
  {
    const uint32_t steps = 1;
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    const uint32_t num_directions = 1;
    GruTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {num_directions, 3 * hidden_size, input_size},
                   .values = std::vector<float>(
                       num_directions * 3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {num_directions, 3 * hidden_size,
                                            hidden_size},
                             .values = std::vector<float>(
                                 num_directions * 3 * hidden_size * hidden_size,
                                 1)},
        .steps = steps,
        .hidden_size = hidden_size,
        .bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {num_directions, 3 * hidden_size},
                               .values = std::vector<float>(
                                   num_directions * 3 * hidden_size, 1)},
        .recurrent_bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {num_directions, 3 * hidden_size},
                               .values = std::vector<float>(
                                   num_directions * 3 * hidden_size, 0)},
        .attributes =
            {.activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs = {{.type = OperandDataType::kFloat32,
                     .dimensions = {num_directions, batch_size, hidden_size},
                     .values = {-42., -42., -42., -42., -42., -240., -240.,
                                -240., -240., -240., -600., -600., -600., -600.,
                                -600.}}}}
        .Test(*this);
  }
  // Test gru with bias and initial hidden state.
  {
    const uint32_t steps = 1;
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    const uint32_t num_directions = 1;
    GruTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {num_directions, 3 * hidden_size, input_size},
                   .values = std::vector<float>(
                       num_directions * 3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {num_directions, 3 * hidden_size,
                                            hidden_size},
                             .values = std::vector<float>(
                                 num_directions * 3 * hidden_size * hidden_size,
                                 1)},
        .steps = steps,
        .hidden_size = hidden_size,
        .bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {num_directions, 3 * hidden_size},
                               .values = std::vector<float>(
                                   num_directions * 3 * hidden_size, 1)},
        .initial_hidden_state =
            OperandInfo<float>{
                .type = OperandDataType::kFloat32,
                .dimensions = {num_directions, batch_size, hidden_size},
                .values = std::vector<float>(
                    num_directions * batch_size * hidden_size, 1)},
        .attributes =
            {.activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs = {{.type = OperandDataType::kFloat32,
                     .dimensions = {num_directions, batch_size, hidden_size},
                     .values = {-725., -725., -725., -725., -725., -2399.,
                                -2399., -2399., -2399., -2399., -5045., -5045.,
                                -5045., -5045., -5045.}}}}
        .Test(*this);
  }
  // Test gru with return_sequence = true;
  {
    const uint32_t steps = 1;
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    const uint32_t num_directions = 1;
    GruTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {num_directions, 3 * hidden_size, input_size},
                   .values = std::vector<float>(
                       num_directions * 3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {num_directions, 3 * hidden_size,
                                            hidden_size},
                             .values = std::vector<float>(
                                 num_directions * 3 * hidden_size * hidden_size,
                                 1)},
        .steps = steps,
        .hidden_size = hidden_size,
        .bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {num_directions, 3 * hidden_size},
                               .values = std::vector<float>(
                                   num_directions * 3 * hidden_size, 1)},
        .recurrent_bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {num_directions, 3 * hidden_size},
                               .values = std::vector<float>(
                                   num_directions * 3 * hidden_size, 0)},
        .initial_hidden_state =
            OperandInfo<float>{
                .type = OperandDataType::kFloat32,
                .dimensions = {num_directions, batch_size, hidden_size},
                .values = std::vector<float>(
                    num_directions * batch_size * hidden_size, 1)},
        .attributes =
            {.return_sequence = true,
             .activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs =
            {{.type = OperandDataType::kFloat32,
              .dimensions = {num_directions, batch_size, hidden_size},
              .values = {-725., -725., -725., -725., -725., -2399., -2399.,
                         -2399., -2399., -2399., -5045., -5045., -5045., -5045.,
                         -5045.}},
             {.type = OperandDataType::kFloat32,
              .dimensions = {steps, num_directions, batch_size, hidden_size},
              .values = {-725., -725., -725., -725., -725., -2399., -2399.,
                         -2399., -2399., -2399., -5045., -5045., -5045., -5045.,
                         -5045.}}}}
        .Test(*this);
  }
}

// TODO(https://issues.chromium.org/issues/331250158): Delete the test cases
// after the WPT conformance tests are completed.
template <typename T>
struct GruCellTester {
  OperandInfo<T> input;
  OperandInfo<T> weight;
  OperandInfo<T> recurrent_weight;
  OperandInfo<T> hidden_state;
  uint32_t hidden_size;
  std::optional<OperandInfo<T>> bias;
  std::optional<OperandInfo<T>> recurrent_bias;
  BuildGruCellAttributes attributes;
  OperandInfo<T> output;

  void Test(WebNNGraphImplBackendTest& helper,
            BuildAndComputeExpectation expectation =
                BuildAndComputeExpectation::kSuccess) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        helper.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId weight_operand_id =
        builder.BuildInput("weight", weight.dimensions, weight.type);
    OperandId recurrent_weight_operand_id = builder.BuildInput(
        "recurrentWeight", recurrent_weight.dimensions, recurrent_weight.type);
    OperandId hidden_state_operand_id = builder.BuildInput(
        "hiddenState", hidden_state.dimensions, hidden_state.type);

    if (bias.has_value()) {
      attributes.bias_operand_id =
          builder.BuildInput("bias", bias->dimensions, bias->type);
    }
    if (recurrent_bias.has_value()) {
      attributes.recurrent_bias_operand_id = builder.BuildInput(
          "recurrentBias", recurrent_bias->dimensions, recurrent_bias->type);
    }

    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);

    builder.BuildGruCell(input_operand_id, weight_operand_id,
                         recurrent_weight_operand_id, hidden_state_operand_id,
                         output_operand_id, hidden_size, std::move(attributes));

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    named_inputs.insert({"weight", weight.values});
    named_inputs.insert({"recurrentWeight", recurrent_weight.values});
    named_inputs.insert({"hiddenState", hidden_state.values});
    if (bias.has_value()) {
      named_inputs.insert({"bias", bias->values});
    }
    if (recurrent_bias.has_value()) {
      named_inputs.insert({"recurrentBias", recurrent_bias->values});
    }

    base::flat_map<std::string, std::vector<T>> named_outputs = BuildAndCompute(
        helper.context(), std::move(remote), builder.TakeGraphInfo(),
        std::move(named_inputs), expectation);

    if (expectation == BuildAndComputeExpectation::kSuccess) {
      VerifyIsEqual(named_outputs["output"], output);
    }
  }
};

// Test building and computing a graph with single operator gruCell.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorGruCell) {
  // Test gruCell without bias and initial hidden state.
  {
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    GruCellTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {3 * hidden_size, input_size},
                   .values =
                       std::vector<float>(3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {3 * hidden_size, hidden_size},
                             .values = std::vector<float>(
                                 3 * hidden_size * hidden_size, 1)},
        .hidden_state = {.type = OperandDataType::kFloat32,
                         .dimensions = {batch_size, hidden_size},
                         .values =
                             std::vector<float>(batch_size * hidden_size, 0)},
        .hidden_size = hidden_size,
        .attributes =
            {.activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {batch_size, hidden_size},
                   .values = {-30., -30., -30., -30., -30., -210., -210., -210.,
                              -210., -210., -552., -552., -552., -552., -552.}}}
        .Test(*this);
  }
  // Test gruCell with bias and recurrentbias.
  {
    const uint32_t batch_size = 3;
    const uint32_t input_size = 3;
    const uint32_t hidden_size = 5;
    GruCellTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {batch_size, input_size},
                  .values = {1, 2, 3, 4, 5, 6, 7, 8, 9}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {3 * hidden_size, input_size},
                   .values =
                       std::vector<float>(3 * hidden_size * input_size, 1)},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {3 * hidden_size, hidden_size},
                             .values = std::vector<float>(
                                 3 * hidden_size * hidden_size, 1)},
        .hidden_state = {.type = OperandDataType::kFloat32,
                         .dimensions = {batch_size, hidden_size},
                         .values =
                             std::vector<float>(batch_size * hidden_size, 0)},
        .hidden_size = hidden_size,
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {3 * hidden_size},
                                   .values =
                                       std::vector<float>(3 * hidden_size, 1)},
        .recurrent_bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                             .dimensions = {3 * hidden_size},
                                             .values = std::vector<float>(
                                                 3 * hidden_size, 0)},
        .attributes =
            {.activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {batch_size, hidden_size},
                   .values = {-42., -42., -42., -42., -42., -240., -240., -240.,
                              -240., -240., -600., -600., -600., -600., -600.}}}
        .Test(*this);
  }
}

// Test building and computing a graph with three gemm operations.
//    [input_a] [input_b] [input_a] [input_b]
//           \    /                \    /
//            gemm                  gemm
//                \                /
//                       gemm
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeMultipleOperatorGemm) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {2, 2}, OperandDataType::kFloat32);
  OperandId input_b_operand_id =
      builder.BuildInput("input_b", {2, 2}, OperandDataType::kFloat32);
  OperandId intermediate_1_operand_id =
      builder.BuildIntermediateOperand({2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(input_a_operand_id, input_b_operand_id,
                    intermediate_1_operand_id, BuildGemmAttributes());
  OperandId intermediate_2_operand_id =
      builder.BuildIntermediateOperand({2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(input_a_operand_id, input_b_operand_id,
                    intermediate_2_operand_id, BuildGemmAttributes());
  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(intermediate_1_operand_id, intermediate_2_operand_id,
                    output_operand_id, BuildGemmAttributes());

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_a_data = {1, 2, 3, 4};
  named_inputs.insert({"input_a", input_a_data});
  std::vector<float> input_b_data = {1, 1, 1, 1};
  named_inputs.insert({"input_b", input_b_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], {30, 30, 70, 70});
}

// Test building and computing a graph with one input and one constant.
TEST_P(WebNNGraphImplBackendTest, BuildOneInputAndOneConstantOperand) {
  // Build the mojom graph info.
  std::vector<float> constant_data = {5, 6, 7, 8};
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {2, 2}, OperandDataType::kFloat32);
  OperandId input_b_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));
  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(input_a_operand_id, input_b_operand_id, output_operand_id,
                    BuildGemmAttributes());

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_a_data = {1, 1, 1, 1};
  named_inputs.insert({"input_a", input_a_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], {12, 14, 12, 14});
}

template <typename T>
struct InstanceNormalizationTester {
  OperandInfo<T> input;
  std::optional<OperandInfo<T>> scale;
  std::optional<OperandInfo<T>> bias;
  BuildInstanceNormalizationAttributes attributes;
  OperandInfo<T> output;

  void TestFusingOperation(
      WebNNGraphImplBackendTest& test,
      const FusibleOperationDescriptor& fusible_operation) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId intermediate_operand_id =
        builder.BuildIntermediateOperand(output.dimensions, output.type);
    if (scale.has_value()) {
      attributes.scale_operand_id =
          builder.BuildInput("scale", scale->dimensions, scale->type);
    }
    if (bias.has_value()) {
      attributes.bias_operand_id =
          builder.BuildInput("bias", bias->dimensions, bias->type);
    }

    builder.BuildInstanceNormalization(
        input_operand_id, intermediate_operand_id, std::move(attributes));

    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    BuildFusibleOperation(builder, fusible_operation, intermediate_operand_id,
                          output_operand_id);

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    if (scale.has_value()) {
      named_inputs.insert({"scale", scale->values});
    }
    if (bias.has_value()) {
      named_inputs.insert({"bias", bias->values});
    }
    base::flat_map<std::string, std::vector<T>> named_outputs =
        BuildAndCompute(test.context(), std::move(remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyIsEqual(named_outputs["output"], output);
  }
};

// Test building and computing a graph of fusing a standalone activation into
// instanceNormalization automatically.
TEST_P(WebNNGraphImplBackendTest,
       FuseStandaloneActivationIntoInstanceNormalization) {
  {
    // Test instanceNormalization with 4-D input with default scale and bias and
    // activation = relu.
    InstanceNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 2, 1, 3},
                  .values = {1, 2, 3, 4, 5, 6}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 2, 1, 3},
                   .values = {0, 0, 1.2247356859083902, 0, 0,
                              1.2247356859083902}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kRelu});
  }
}

template <typename T>
struct LayerNormalizationTester {
  OperandInfo<T> input;
  std::optional<OperandInfo<T>> scale;
  std::optional<OperandInfo<T>> bias;
  BuildLayerNormalizationAttributes attributes;
  OperandInfo<T> output;

  void Test(WebNNGraphImplBackendTest& test,
            BuildAndComputeExpectation expectation =
                BuildAndComputeExpectation::kSuccess) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    if (scale.has_value()) {
      attributes.scale_operand_id =
          builder.BuildInput("scale", scale->dimensions, scale->type);
    }
    if (bias.has_value()) {
      attributes.bias_operand_id =
          builder.BuildInput("bias", bias->dimensions, bias->type);
    }

    builder.BuildLayerNormalization(input_operand_id, output_operand_id,
                                    std::move(attributes));

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    if (scale.has_value()) {
      named_inputs.insert({"scale", scale->values});
    }
    if (bias.has_value()) {
      named_inputs.insert({"bias", bias->values});
    }
    base::flat_map<std::string, std::vector<T>> named_outputs = BuildAndCompute(
        test.context(), std::move(remote), builder.TakeGraphInfo(),
        std::move(named_inputs), expectation);

    if (expectation == BuildAndComputeExpectation::kSuccess) {
      VerifyIsEqual(named_outputs["output"], output);
    }
  }

  void TestFusingOperation(
      WebNNGraphImplBackendTest& test,
      const FusibleOperationDescriptor& fusible_operation) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId intermediate_operand_id =
        builder.BuildIntermediateOperand(output.dimensions, output.type);
    if (scale.has_value()) {
      attributes.scale_operand_id =
          builder.BuildInput("scale", scale->dimensions, scale->type);
    }
    if (bias.has_value()) {
      attributes.bias_operand_id =
          builder.BuildInput("bias", bias->dimensions, bias->type);
    }

    builder.BuildLayerNormalization(input_operand_id, intermediate_operand_id,
                                    std::move(attributes));

    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    BuildFusibleOperation(builder, fusible_operation, intermediate_operand_id,
                          output_operand_id);

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    if (scale.has_value()) {
      named_inputs.insert({"scale", scale->values});
    }
    if (bias.has_value()) {
      named_inputs.insert({"bias", bias->values});
    }
    base::flat_map<std::string, std::vector<T>> named_outputs =
        BuildAndCompute(test.context(), std::move(remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyIsEqual(named_outputs["output"], output);
  }
};

// Test building and computing a graph of fusing a standalone activation into
// layerNormalization automatically.
TEST_P(WebNNGraphImplBackendTest,
       FuseStandaloneActivationIntoLayerNormalization) {
  {
    // Test layerNormalization with 1-D input with axes = [0] and default scale
    // and bias and activation = relu.
    LayerNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {5},
                  .values = {0, 1, 2, 3, 4}},
        .attributes = {.axes = {0}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {5},
                   .values = {0, 0, 0, 0.7071050134262237, 1.4142100268524473}}}
        .TestFusingOperation(*this, FusibleOperationDescriptor{
                                        .kind = mojom::Operation::Tag::kRelu});
  }
}

// Test building and computing a graph with single operator
// layerNormalization.
TEST_P(WebNNGraphImplBackendTest, BuildSingleOperatorLayerNormalization) {
  {
    // Test layerNormalization with a scalar input with default scale and bias.
    LayerNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {},
                  .values = {5}},
        .attributes = {.axes = {}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {},
                   .values = {0}}}
        .Test(*this);
  }
  {
    // Test layerNormalization with 6-D input with permuted axes = [4, 1, 2].
    LayerNormalizationTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 2, 1, 3, 2, 1},
                  .values = {-4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 7}},
        .scale = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                    .dimensions = {2, 2, 1},
                                    .values = {0.5, 0, 1, -0.5}},
        .bias = OperandInfo<float>{.type = OperandDataType::kFloat32,
                                   .dimensions = {2, 2, 1},
                                   .values = {0.1, 0.2, 0.3, 0.4}},
        .attributes = {.axes = {4, 1, 2}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 2, 1, 3, 2, 1},
                   .values = {-0.47539614454389156, -0.5219944922055593,
                              -0.47539614454389156, -0.5219944922055593,
                              -0.47539614454389156, -0.5219944922055593, 0.2,
                              -0.17539614454389152, 0.2, -0.17539614454389152,
                              0.2, -0.17539614454389152}}}
        .Test(*this);
  }
}

template <typename T>
struct LstmTester {
  OperandInfo<T> input;
  OperandInfo<T> weight;
  OperandInfo<T> recurrent_weight;
  uint32_t steps;
  uint32_t hidden_size;
  std::optional<OperandInfo<T>> bias;
  std::optional<OperandInfo<T>> recurrent_bias;
  std::optional<OperandInfo<T>> peephole_weight;
  std::optional<OperandInfo<T>> initial_hidden_state;
  std::optional<OperandInfo<T>> initial_cell_state;
  BuildLstmAttributes attributes;
  std::vector<OperandInfo<T>> outputs;

  void Test(WebNNGraphImplBackendTest& helper,
            BuildAndComputeExpectation expectation =
                BuildAndComputeExpectation::kSuccess) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        helper.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId weight_operand_id =
        builder.BuildInput("weight", weight.dimensions, weight.type);
    OperandId recurrent_weight_operand_id = builder.BuildInput(
        "recurrentWeight", recurrent_weight.dimensions, recurrent_weight.type);

    if (bias.has_value()) {
      attributes.bias_operand_id =
          builder.BuildInput("bias", bias->dimensions, bias->type);
    }
    if (recurrent_bias.has_value()) {
      attributes.recurrent_bias_operand_id = builder.BuildInput(
          "recurrentBias", recurrent_bias->dimensions, recurrent_bias->type);
    }
    if (peephole_weight.has_value()) {
      attributes.peephole_weight_operand_id = builder.BuildInput(
          "peepholeWeight", peephole_weight->dimensions, peephole_weight->type);
    }
    if (initial_hidden_state.has_value()) {
      attributes.initial_hidden_state_operand_id = builder.BuildInput(
          "initialHiddenState", initial_hidden_state->dimensions,
          initial_hidden_state->type);
    }
    if (initial_cell_state.has_value()) {
      attributes.initial_cell_state_operand_id =
          builder.BuildInput("initialCellState", initial_cell_state->dimensions,
                             initial_cell_state->type);
    }

    std::vector<OperandId> output_operand_ids;
    output_operand_ids.reserve(outputs.size());
    for (size_t i = 0; i < outputs.size(); ++i) {
      const auto& output = outputs[i];
      output_operand_ids.push_back(builder.BuildOutput(
          "output" + base::NumberToString(i), output.dimensions, output.type));
    }

    builder.BuildLstm(input_operand_id, weight_operand_id,
                      recurrent_weight_operand_id,
                      std::move(output_operand_ids), steps, hidden_size,
                      std::move(attributes));

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    named_inputs.insert({"weight", weight.values});
    named_inputs.insert({"recurrentWeight", recurrent_weight.values});
    if (bias.has_value()) {
      named_inputs.insert({"bias", bias->values});
    }
    if (recurrent_bias.has_value()) {
      named_inputs.insert({"recurrentBias", recurrent_bias->values});
    }
    if (peephole_weight.has_value()) {
      named_inputs.insert({"peepholeWeight", peephole_weight->values});
    }
    if (initial_hidden_state.has_value()) {
      named_inputs.insert({"initialHiddenState", initial_hidden_state->values});
    }
    if (initial_cell_state.has_value()) {
      named_inputs.insert({"initialCellState", initial_cell_state->values});
    }

    base::flat_map<std::string, std::vector<T>> named_outputs = BuildAndCompute(
        helper.context(), std::move(remote), builder.TakeGraphInfo(),
        std::move(named_inputs), expectation);

    if (expectation == BuildAndComputeExpectation::kSuccess) {
      for (size_t i = 0; i < outputs.size(); ++i) {
        VerifyIsEqual(named_outputs["output" + base::NumberToString(i)],
                      outputs[i]);
      }
    }
  }
};

// Test building and computing a graph with single operator lstm.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorLstm) {
  {
    // Test lstm with given bias and recurrent bias, activations = {relu, relu,
    // relu}.
    uint32_t steps = 2;
    uint32_t batch_size = 2;
    uint32_t input_size = 2;
    uint32_t direction_count = 1;
    uint32_t hidden_size = 1;
    LstmTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {-4, -3, -2, -1, 0, 1, 2, 3}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {direction_count, 4 * hidden_size, input_size},
                   .values = {1, 1, 1, 1, 1, 1, 1, 1}},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {direction_count, 4 * hidden_size,
                                            hidden_size},
                             .values = {1, 1, 1, 1}},
        .steps = steps,
        .hidden_size = hidden_size,
        .bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {direction_count, 4 * hidden_size},
                               .values = {0.5, 0.5, 0.5, 0.5}},
        .recurrent_bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {direction_count, 4 * hidden_size},
                               .values = {0.5, 0.5, 0.5, 0.5}},
        .attributes =
            {.activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs = {{.type = OperandDataType::kFloat32,
                     .dimensions = {direction_count, batch_size, hidden_size},
                     .values = {8, 216}},
                    {.type = OperandDataType::kFloat32,
                     .dimensions = {direction_count, batch_size, hidden_size},
                     .values = {4, 36}}}}
        .Test(*this);
  }
  {
    // Test lstm with given bias and peephole weight, activations = {relu, relu,
    // relu}.
    uint32_t steps = 2;
    uint32_t batch_size = 1;
    uint32_t input_size = 2;
    uint32_t direction_count = 1;
    uint32_t hidden_size = 2;
    LstmTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {steps, batch_size, input_size},
                  .values = {1, 2, 3, 4}},
        .weight = {.type = OperandDataType::kFloat32,
                   .dimensions = {direction_count, 4 * hidden_size, input_size},
                   .values = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}},
        .recurrent_weight = {.type = OperandDataType::kFloat32,
                             .dimensions = {direction_count, 4 * hidden_size,
                                            hidden_size},
                             .values = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                                        1, 1, 1}},
        .steps = steps,
        .hidden_size = hidden_size,
        .bias =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {direction_count, 4 * hidden_size},
                               .values = {1, 1, 1, 1, 1, 1, 1, 1}},
        .peephole_weight =
            OperandInfo<float>{.type = OperandDataType::kFloat32,
                               .dimensions = {direction_count, 3 * hidden_size},
                               .values = {0, 0, 0, 0, 0, 0}},
        .attributes =
            {.activations = {mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu,
                             mojom::RecurrentNetworkActivation::kRelu}},
        .outputs = {{.type = OperandDataType::kFloat32,
                     .dimensions = {direction_count, batch_size, hidden_size},
                     .values = {2811392, 2811392}},
                    {.type = OperandDataType::kFloat32,
                     .dimensions = {direction_count, batch_size, hidden_size},
                     .values = {20672, 20672}}}}
        .Test(*this);
  }
  {
    // Test lstm with constant operands.
    uint32_t steps = 1;
    uint32_t batch_size = 2;
    uint32_t input_size = 1;
    uint32_t direction_count = 1;
    uint32_t hidden_size = 2;
    std::array<float, 2> input_data = {0, 1};
    std::array<float, 8> weight_data = {1, 1, 1, 1, 1, 1, 1, 1};
    std::array<float, 16> recurrent_weight_data = {1, 1, 1, 1, 1, 1, 1, 1,
                                                   1, 1, 1, 1, 1, 1, 1, 1};
    std::array<float, 6> peephole_weight_data = {0, 0, 0, 0, 0, 0};
    std::array<float, 4> initial_hidden_state_data = {0, 0, 0, 0};
    std::array<float, 4> initial_cell_state_data = {1, 1, 1, 1};
    std::vector<float> expected_data = {0, 0, 2, 2};

    mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id = builder.BuildConstant(
        {steps, batch_size, input_size}, OperandDataType::kFloat32,
        base::as_byte_span(base::allow_nonunique_obj, input_data));
    OperandId weight_operand_id = builder.BuildConstant(
        {direction_count, 4 * hidden_size, input_size},
        OperandDataType::kFloat32,
        base::as_byte_span(base::allow_nonunique_obj, weight_data));
    OperandId recurrent_weight_operand_id = builder.BuildConstant(
        {direction_count, 4 * hidden_size, hidden_size},
        OperandDataType::kFloat32,
        base::as_byte_span(base::allow_nonunique_obj, recurrent_weight_data));

    BuildLstmAttributes attributes;
    attributes.peephole_weight_operand_id = builder.BuildConstant(
        {direction_count, 3 * hidden_size}, OperandDataType::kFloat32,
        base::as_byte_span(base::allow_nonunique_obj, peephole_weight_data));
    attributes.initial_hidden_state_operand_id = builder.BuildConstant(
        {direction_count, batch_size, hidden_size}, OperandDataType::kFloat32,
        base::as_byte_span(base::allow_nonunique_obj,
                           initial_hidden_state_data));
    attributes.initial_cell_state_operand_id = builder.BuildConstant(
        {direction_count, batch_size, hidden_size}, OperandDataType::kFloat32,
        base::as_byte_span(base::allow_nonunique_obj, initial_cell_state_data));
    attributes.activations = {mojom::RecurrentNetworkActivation::kRelu,
                              mojom::RecurrentNetworkActivation::kRelu,
                              mojom::RecurrentNetworkActivation::kRelu};

    OperandId output_a_operand_id = builder.BuildOutput(
        "output0", {direction_count, batch_size, hidden_size},
        OperandDataType::kFloat32);
    OperandId output_b_operand_id = builder.BuildOutput(
        "output1", {direction_count, batch_size, hidden_size},
        OperandDataType::kFloat32);
    std::vector<OperandId> output_operand_ids{output_a_operand_id,
                                              output_b_operand_id};
    builder.BuildLstm(input_operand_id, weight_operand_id,
                      recurrent_weight_operand_id,
                      std::move(output_operand_ids), steps, hidden_size,
                      std::move(attributes));

    base::flat_map<std::string, std::vector<float>> named_outputs =
        BuildAndCompute<float>(context(), std::move(remote),
                               builder.TakeGraphInfo(),
                               /*named_inputs=*/{});

    ASSERT_EQ(named_outputs.size(), 2u);
    VerifyFloatDataIsEqual(named_outputs["output0"], expected_data);
    VerifyFloatDataIsEqual(named_outputs["output1"], expected_data);
  }
}

// TODO(crbug.com/331250158): Remove this test after the WPT conformance tests
// are completed.
// Test building and computing a graph with single operator lstmCell.
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorLstmCell) {
  std::vector<float> expected_output0 = {150, 150, 810, 810};
  std::vector<float> expected_output1 = {30, 30, 90, 90};
  uint32_t batch_size = 2;
  uint32_t input_size = 2;
  uint32_t hidden_size = 2;
  std::vector<float> input_data = {1, 2, 3, 4};
  std::vector<float> weight_data(16, 1);
  std::vector<float> recurrent_weight_data(16, 1);
  std::vector<float> initial_hidden_state_data(4, 1);
  std::vector<float> initial_cell_state_data(4, 1);

  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id = builder.BuildInput(
      "input", {batch_size, input_size}, OperandDataType::kFloat32);
  OperandId weight_operand_id = builder.BuildInput(
      "weight", {4 * hidden_size, input_size}, OperandDataType::kFloat32);
  OperandId recurrent_weight_operand_id =
      builder.BuildInput("recurrentWeight", {4 * hidden_size, hidden_size},
                         OperandDataType::kFloat32);
  OperandId hidden_state_operand_id = builder.BuildInput(
      "hiddenState", {batch_size, hidden_size}, OperandDataType::kFloat32);
  OperandId cell_state_operand_id = builder.BuildInput(
      "cellState", {batch_size, hidden_size}, OperandDataType::kFloat32);

  BuildLstmCellAttributes attributes;
  attributes.activations = {mojom::RecurrentNetworkActivation::kRelu,
                            mojom::RecurrentNetworkActivation::kRelu,
                            mojom::RecurrentNetworkActivation::kRelu};

  OperandId output_a_operand_id = builder.BuildOutput(
      "output0", {batch_size, hidden_size}, OperandDataType::kFloat32);
  OperandId output_b_operand_id = builder.BuildOutput(
      "output1", {batch_size, hidden_size}, OperandDataType::kFloat32);
  std::vector<OperandId> output_operand_ids{output_a_operand_id,
                                            output_b_operand_id};
  builder.BuildLstmCell(input_operand_id, weight_operand_id,
                        recurrent_weight_operand_id, hidden_state_operand_id,
                        cell_state_operand_id, std::move(output_operand_ids),
                        hidden_size, std::move(attributes));

  base::flat_map<std::string, base::span<const float>> named_inputs;
  named_inputs.insert({"input", input_data});
  named_inputs.insert({"weight", weight_data});
  named_inputs.insert({"recurrentWeight", recurrent_weight_data});
  named_inputs.insert({"hiddenState", initial_hidden_state_data});
  named_inputs.insert({"cellState", initial_cell_state_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  ASSERT_EQ(named_outputs.size(), 2u);
  VerifyFloatDataIsEqual(named_outputs["output0"], expected_output0);
  VerifyFloatDataIsEqual(named_outputs["output1"], expected_output1);
}

template <typename T>
struct MatmulTester {
  OperandInfo<T> input_a;
  OperandInfo<T> input_b;
  OperandInfo<T> output;

  void TestFusion(
      WebNNGraphImplBackendTest& test,
      std::optional<std::vector<uint32_t>> permutation_a,
      std::optional<std::vector<uint32_t>> permutation_b,
      std::optional<const FusibleOperationDescriptor> fusible_operation) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_a_operand_id =
        builder.BuildInput("input_a", input_a.dimensions, input_a.type);
    if (permutation_a) {
      std::vector<uint32_t> transposed_input_a_shape =
          PermuteArray(input_a.dimensions, permutation_a.value());
      OperandId transposed_input_a_id = builder.BuildIntermediateOperand(
          transposed_input_a_shape, input_a.type);
      builder.BuildTranspose(input_a_operand_id, transposed_input_a_id,
                             permutation_a.value());
      input_a_operand_id = transposed_input_a_id;
    }
    OperandId input_b_operand_id =
        builder.BuildInput("input_b", input_b.dimensions, input_b.type);
    if (permutation_b) {
      std::vector<uint32_t> transposed_input_b_shape =
          PermuteArray(input_b.dimensions, permutation_b.value());
      OperandId transposed_input_b_id = builder.BuildIntermediateOperand(
          transposed_input_b_shape, input_b.type);
      builder.BuildTranspose(input_b_operand_id, transposed_input_b_id,
                             permutation_b.value());
      input_b_operand_id = transposed_input_b_id;
    }

    OperandId output_operand_id;
    if (fusible_operation) {
      output_operand_id =
          builder.BuildIntermediateOperand(output.dimensions, output.type);
    } else {
      output_operand_id =
          builder.BuildOutput("output", output.dimensions, output.type);
    }

    builder.BuildMatmul(input_a_operand_id, input_b_operand_id,
                        output_operand_id);

    if (fusible_operation) {
      OperandId intermediate_operand_id = output_operand_id;
      output_operand_id =
          builder.BuildOutput("output", output.dimensions, output.type);
      BuildFusibleOperation(builder, fusible_operation.value(),
                            intermediate_operand_id, output_operand_id);
    }

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input_a", input_a.values});
    named_inputs.insert({"input_b", input_b.values});
    base::flat_map<std::string, std::vector<T>> named_outputs =
        BuildAndCompute(test.context(), std::move(remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyIsEqual(named_outputs["output"], output);
  }
};

// Test building and computing a graph of fusing standalone operations
// into matmul when possible.
TEST_P(WebNNGraphImplBackendTest, FuseStandaloneOperationsIntoMatmul) {
  // Test matmul with fusible transpose for input a.
  {
    MatmulTester<float>{
        .input_a = {.type = OperandDataType::kFloat32,
                    .dimensions = {1, 2, 3},
                    .values = {1, 2, 3, 4, 5, 6}},
        .input_b = {.type = OperandDataType::kFloat32,
                    .dimensions = {1, 2, 3},
                    .values = {1, 2, 3, 4, 5, 6}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 3, 3},
                   .values = {17, 22, 27, 22, 29, 36, 27, 36, 45}}}
        .TestFusion(*this,
                    /*transpose_a*/ std::vector<uint32_t>({0, 2, 1}),
                    /*transpose_b*/ std::nullopt,
                    /*activation*/ std::nullopt);
  }

  // Test matmul with fusible transpose for input b.
  {
    MatmulTester<float>{.input_a = {.type = OperandDataType::kFloat32,
                                    .dimensions = {1, 2, 3},
                                    .values = {1, 2, 3, 4, 5, 6}},
                        .input_b = {.type = OperandDataType::kFloat32,
                                    .dimensions = {1, 2, 3},
                                    .values = {1, 2, 3, 4, 5, 6}},
                        .output = {.type = OperandDataType::kFloat32,
                                   .dimensions = {1, 2, 2},
                                   .values = {14, 32, 32, 77}}}
        .TestFusion(*this,
                    /*transpose_a*/ std::nullopt,
                    /*transpose_b*/ std::vector<uint32_t>({0, 2, 1}),
                    /*activation*/ std::nullopt);
  }

  // Test matmul with fusible transpose for both input a and b.
  {
    MatmulTester<float>{.input_a = {.type = OperandDataType::kFloat32,
                                    .dimensions = {1, 3, 2},
                                    .values = {1, 2, 3, 4, 5, 6}},
                        .input_b = {.type = OperandDataType::kFloat32,
                                    .dimensions = {1, 2, 3},
                                    .values = {1, 2, 3, 4, 5, 6}},
                        .output = {.type = OperandDataType::kFloat32,
                                   .dimensions = {1, 2, 2},
                                   .values = {22, 49, 28, 64}}}
        .TestFusion(*this,
                    /*transpose_a*/ std::vector<uint32_t>({0, 2, 1}),
                    /*transpose_b*/ std::vector<uint32_t>({0, 2, 1}),
                    /*activation*/ std::nullopt);
  }

  // Test matmul with unfusible transpose for input a.
  {
    MatmulTester<float>{
        .input_a = {.type = OperandDataType::kFloat32,
                    .dimensions = {2, 3, 1},
                    .values = {1, 2, 3, 4, 5, 6}},
        .input_b = {.type = OperandDataType::kFloat32,
                    .dimensions = {1, 2, 3},
                    .values = {1, 2, 3, 4, 5, 6}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 3, 3},
                   .values = {17, 22, 27, 22, 29, 36, 27, 36, 45}}}
        .TestFusion(*this,
                    /*transpose_a*/ std::vector<uint32_t>({2, 1, 0}),
                    /*transpose_b*/ std::nullopt, /*activation*/ std::nullopt);
  }

  // Test matmul with 2-D * 2-D inputs, activation = linear.
  {
    MatmulTester<float>{.input_a = {.type = OperandDataType::kFloat32,
                                    .dimensions = {2, 2},
                                    .values = {1, 2, 3, 4}},
                        .input_b = {.type = OperandDataType::kFloat32,
                                    .dimensions = {2, 2},
                                    .values = {1, 2, 3, 4}},
                        .output = {.type = OperandDataType::kFloat32,
                                   .dimensions = {2, 2},
                                   .values = {71, 101, 151, 221}}}
        .TestFusion(
            *this,
            /*transpose_a*/ std::nullopt, /*transpose_b*/ std::nullopt,
            /*activation*/
            FusibleOperationDescriptor{.kind = mojom::Operation::Tag::kLinear,
                                       .alpha = 10,
                                       .beta = 1});
  }

  // Test matmul that can fuse transpose a, b and linear.
  {
    MatmulTester<float>{.input_a = {.type = OperandDataType::kFloat32,
                                    .dimensions = {1, 3, 2},
                                    .values = {1, 2, 3, 4, 5, 6}},
                        .input_b = {.type = OperandDataType::kFloat32,
                                    .dimensions = {1, 2, 3},
                                    .values = {1, 2, 3, 4, 5, 6}},
                        .output = {.type = OperandDataType::kFloat32,
                                   .dimensions = {1, 2, 2},
                                   .values = {221, 491, 281, 641}}}
        .TestFusion(
            *this,
            /*transpose_a*/ std::vector<uint32_t>({0, 2, 1}),
            /*transpose_b*/ std::vector<uint32_t>({0, 2, 1}),
            /*activation*/
            FusibleOperationDescriptor{.kind = mojom::Operation::Tag::kLinear,
                                       .alpha = 10,
                                       .beta = 1});
  }
}

// Test building and computing a graph with two inputs and two constant in
// the following topology.
//    [input_a] [constant_a] [input_b] [constant_b]
//           \    /                \    /
//            gemm                  gemm
//                \                /
//                       gemm
TEST_P(WebNNGraphImplBackendTest, BuildMultipleInputsAppendingConstants) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {2, 2}, OperandDataType::kFloat32);
  OperandId input_b_operand_id =
      builder.BuildInput("input_b", {2, 2}, OperandDataType::kFloat32);
  std::vector<float> constant_data = {1, 1, 1, 1};
  OperandId constant_a_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));
  OperandId constant_b_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));

  // The order of inputs are [input_a, constant_a, input_b, constant_b].
  OperandId intermediate_1_operand_id =
      builder.BuildIntermediateOperand({2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(input_a_operand_id, constant_a_operand_id,
                    intermediate_1_operand_id, BuildGemmAttributes());
  OperandId intermediate_2_operand_id =
      builder.BuildIntermediateOperand({2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(input_b_operand_id, constant_b_operand_id,
                    intermediate_2_operand_id, BuildGemmAttributes());
  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(intermediate_1_operand_id, intermediate_2_operand_id,
                    output_operand_id, BuildGemmAttributes());

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1, 2, 3, 4};
  named_inputs.insert({"input_a", input_data});
  named_inputs.insert({"input_b", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], {30, 30, 70, 70});
}

// Test building and computing a graph with two inputs and two constant in
// the following topology.
//    [constant_a] [input_a] [constant_b] [input_b]
//           \    /                \    /
//            gemm                  gemm
//                \                /
//                       gemm
TEST_P(WebNNGraphImplBackendTest, BuildMultipleConstantsAppendingInputs) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {2, 2}, OperandDataType::kFloat32);
  OperandId input_b_operand_id =
      builder.BuildInput("input_b", {2, 2}, OperandDataType::kFloat32);
  std::vector<float> constant_data = {1, 2, 3, 4};
  OperandId constant_a_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));
  OperandId constant_b_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));

  // The order of inputs are [constant_a, input_a, constant_b, input_b].
  OperandId intermediate_1_operand_id =
      builder.BuildIntermediateOperand({2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(constant_a_operand_id, input_a_operand_id,
                    intermediate_1_operand_id, BuildGemmAttributes());
  OperandId intermediate_2_operand_id =
      builder.BuildIntermediateOperand({2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(constant_b_operand_id, input_b_operand_id,
                    intermediate_2_operand_id, BuildGemmAttributes());
  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(intermediate_1_operand_id, intermediate_2_operand_id,
                    output_operand_id, BuildGemmAttributes());

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1, 1, 1, 1};
  named_inputs.insert({"input_a", input_data});
  named_inputs.insert({"input_b", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], {30, 30, 70, 70});
}

// Test building and computing a graph whose gemm operator takes a reshaped
// constant operand c in the following topology:
//                        [constant_c]
//                         |
//     [input_a] [input_b] reshape
//             \    |     /
//                 gemm
// This test case could reproduce the issue of ResNetV2 50 model of WebNN image
// classification sample:
// https://bugs.chromium.org/p/chromium/issues/detail?id=1509747
TEST_P(WebNNGraphImplBackendTest, BuildGemmWithReshapedConstantOperand) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {2, 2}, OperandDataType::kFloat32);
  OperandId input_b_operand_id =
      builder.BuildInput("input_b", {2, 2}, OperandDataType::kFloat32);
  std::vector<float> constant_data = {1, 1};
  OperandId constant_c_operand_id = builder.BuildConstant(
      {2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));
  // Reshape constant_c from [2] to [1, 2] and use it as operand c for gemm.
  OperandId reshape_operand_id =
      builder.BuildIntermediateOperand({1, 2}, OperandDataType::kFloat32);
  builder.BuildReshape(constant_c_operand_id, reshape_operand_id);
  BuildGemmAttributes gemm_attributes;
  gemm_attributes.c_operand_id = reshape_operand_id;
  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildGemm(input_a_operand_id, input_b_operand_id, output_operand_id,
                    gemm_attributes);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1, 2, 3, 4};
  named_inputs.insert({"input_a", input_data});
  named_inputs.insert({"input_b", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  VerifyFloatDataIsEqual(named_outputs["output"], {8, 11, 16, 23});
}

// Test building a graph whose add operator takes a reshaped
// constant operand b in the following topology:
//              [constant_b]
//                 |
//    [input_a]  reshape
//           \    /
//            add
TEST_P(WebNNGraphImplBackendTest, BuildAddWithReshapedConstantOperand) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {1, 1, 2, 2}, OperandDataType::kFloat32);
  std::vector<float> constant_data = {1, 1};
  OperandId constant_b_operand_id = builder.BuildConstant(
      {2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));
  // Reshape constant_b from [2] to [1, 2] and use it as operand b for add.
  OperandId reshape_operand_id =
      builder.BuildIntermediateOperand({1, 2}, OperandDataType::kFloat32);
  builder.BuildReshape(constant_b_operand_id, reshape_operand_id);
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd,
                                 input_a_operand_id, reshape_operand_id,
                                 output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1, 1, 1, 1};
  named_inputs.insert({"input_a", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));
  VerifyFloatDataIsEqual(named_outputs["output"], {2, 2, 2, 2});
}

// Test building and computing a graph whose relu operator only has a
// constant operand input, as the following topology:
//    [constant]
//         |
//       relu
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeReluWithOnlyConstantInput) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  std::vector<float> constant_data = {-1, 0, 1};
  OperandId constant_operand_id = builder.BuildConstant(
      {3}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));
  OperandId output_operand_id =
      builder.BuildOutput("output", {3}, OperandDataType::kFloat32);
  builder.BuildRelu(constant_operand_id, output_operand_id);

  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute<float>(context(), std::move(remote),
                             builder.TakeGraphInfo(),
                             /*named_inputs=*/{});
  VerifyFloatDataIsEqual(named_outputs["output"], {0, 0, 1});
}

// Test building and computing a graph whose add operator only has constant
// operand inputs, as the following topology:
//    [constant_a]  [constant_b]
//               \  /
//               add
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeAddWithOnlyConstantInputs) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  std::vector<float> constant_a_data = {1, 1, 1, 1};
  OperandId constant_a_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_a_data));
  std::vector<float> constant_b_data = {2, 2, 2, 2};
  OperandId constant_b_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_b_data));
  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd,
                                 constant_a_operand_id, constant_b_operand_id,
                                 output_operand_id);

  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute<float>(context(), std::move(remote),
                             builder.TakeGraphInfo(),
                             /*named_inputs=*/{});
  VerifyFloatDataIsEqual(named_outputs["output"], {3, 3, 3, 3});
}

// Test building and computing a graph whose add and mul operators only have
// constant and intermediate operand inputs, as the following topology:
//    [constant_a]  [constant_b]
//               \  /
//               add    [constant_c]
//                  \  /
//                   mul
TEST_P(WebNNGraphImplBackendTest,
       BuildAndComputeAddAndMulWithOnlyConstantInputs) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  std::vector<float> constant_a_data = {1, 1, 1, 1};
  OperandId constant_a_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_a_data));
  std::vector<float> constant_b_data = {2, 2, 2, 2};
  OperandId constant_b_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_b_data));
  OperandId intermediate_operand_id =
      builder.BuildIntermediateOperand({2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd,
                                 constant_a_operand_id, constant_b_operand_id,
                                 intermediate_operand_id);
  std::vector<float> constant_c_data = {3, 3, 3, 3};
  OperandId constant_c_operand_id = builder.BuildConstant(
      {2, 2}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_c_data));
  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kMul,
                                 intermediate_operand_id, constant_c_operand_id,
                                 output_operand_id);

  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute<float>(context(), std::move(remote),
                             builder.TakeGraphInfo(),
                             /*named_inputs=*/{});
  VerifyFloatDataIsEqual(named_outputs["output"], {9, 9, 9, 9});
}

// Test building a graph in the following topology.
//    [input_a] [input_b]
//           \    /
//            add
//             |
//            relu
//             |
//          max pooling
TEST_P(WebNNGraphImplBackendTest, BuildMaxPoolingAsThirdOperator) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {1, 1, 2, 2}, OperandDataType::kFloat32);
  OperandId input_b_operand_id =
      builder.BuildInput("input_b", {1, 1, 2, 2}, OperandDataType::kFloat32);
  OperandId intermediate_1_operand_id =
      builder.BuildIntermediateOperand({1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd,
                                 input_a_operand_id, input_b_operand_id,
                                 intermediate_1_operand_id);

  // Relu.
  OperandId intermediate_2_operand_id =
      builder.BuildIntermediateOperand({1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildRelu(intermediate_1_operand_id, intermediate_2_operand_id);

  // Max pooling.
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildPool2d(mojom::Pool2d::Kind::kMaxPool2d,
                      intermediate_2_operand_id, output_operand_id,
                      BuildPool2dAttributes{.window_dimensions = {1, 1},
                                            .padding = {0, 0, 0, 0},
                                            .strides = {1, 1},
                                            .dilations = {1, 1}});

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1, 1, 1, 1};
  named_inputs.insert({"input_a", input_data});
  named_inputs.insert({"input_b", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));
  VerifyFloatDataIsEqual(named_outputs["output"], {2, 2, 2, 2});
}

// Test building a graph in the following topology.
//    [input_a] [input_b]
//           \    /
//            add
//             |
//          max pooling
//             |
//            relu
TEST_P(WebNNGraphImplBackendTest, BuildMaxPoolingAsSecondOperator) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {1, 1, 2, 2}, OperandDataType::kFloat32);
  OperandId input_b_operand_id =
      builder.BuildInput("input_b", {1, 1, 2, 2}, OperandDataType::kFloat32);
  OperandId intermediate_1_operand_id =
      builder.BuildIntermediateOperand({1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd,
                                 input_a_operand_id, input_b_operand_id,
                                 intermediate_1_operand_id);

  // Max pooling.
  OperandId intermediate_2_operand_id =
      builder.BuildIntermediateOperand({1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildPool2d(mojom::Pool2d::Kind::kMaxPool2d,
                      intermediate_1_operand_id, intermediate_2_operand_id,
                      BuildPool2dAttributes{.window_dimensions = {1, 1},
                                            .padding = {0, 0, 0, 0},
                                            .strides = {1, 1},
                                            .dilations = {1, 1}});

  // Relu.
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildRelu(intermediate_2_operand_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1, 1, 1, 1};
  named_inputs.insert({"input_a", input_data});
  named_inputs.insert({"input_b", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));
  VerifyFloatDataIsEqual(named_outputs["output"], {2, 2, 2, 2});
}

// Test building a graph in the following topology.
//      [input_a]
//          |
//      max pooling
//                  [input_b]
//           \        /
//               add
//                |
//               relu
TEST_P(WebNNGraphImplBackendTest, BuildMaxPoolingAsFirstOperator) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_a_operand_id =
      builder.BuildInput("input_a", {1, 1, 2, 2}, OperandDataType::kFloat32);
  OperandId intermediate_1_operand_id =
      builder.BuildIntermediateOperand({1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildPool2d(mojom::Pool2d::Kind::kMaxPool2d, input_a_operand_id,
                      intermediate_1_operand_id,
                      BuildPool2dAttributes{.window_dimensions = {1, 1},
                                            .padding = {0, 0, 0, 0},
                                            .strides = {1, 1},
                                            .dilations = {1, 1}});

  // Add operation.
  OperandId input_b_operand_id =
      builder.BuildInput("input_b", {1, 1, 2, 2}, OperandDataType::kFloat32);
  OperandId intermediate_2_operand_id =
      builder.BuildIntermediateOperand({1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd,
                                 intermediate_1_operand_id, input_b_operand_id,
                                 intermediate_2_operand_id);

  // Relu.
  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 1, 2, 2}, OperandDataType::kFloat32);
  builder.BuildRelu(intermediate_2_operand_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  std::vector<float> input_data = {1, 1, 1, 1};
  named_inputs.insert({"input_a", input_data});
  named_inputs.insert({"input_b", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));
  VerifyFloatDataIsEqual(named_outputs["output"], {2, 2, 2, 2});
}

// Test building and computing a graph with float 16 data type in the
// following topology.
//     [input_a]
//         |
//      reshape    [input_b]
//          \         /
//             concat
//               |
//             clamp
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeReshapeConcatAndClamp) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id1 =
      builder.BuildInput("input_a", {4, 3}, OperandDataType::kFloat16);
  OperandId input_operand_id2 =
      builder.BuildInput("input_b", {1, 1, 2, 3}, OperandDataType::kFloat16);

  OperandId reshape_operand_id =
      builder.BuildIntermediateOperand({1, 2, 2, 3}, OperandDataType::kFloat16);
  builder.BuildReshape(input_operand_id1, reshape_operand_id);

  OperandId concat_operand_id =
      builder.BuildIntermediateOperand({1, 3, 2, 3}, OperandDataType::kFloat16);
  builder.BuildConcat({reshape_operand_id, input_operand_id2},
                      concat_operand_id, 1);

  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 3, 2, 3}, OperandDataType::kFloat16);
  builder.BuildClamp(concat_operand_id, output_operand_id, 1.25, 8.75);

  base::flat_map<std::string, base::span<const Float16>> named_inputs;
  // [[ 1  2  3]
  //  [ 4  5  6]
  //  [ 7  8  9]
  //  [10 11 12]] with shape (4, 3)
  std::vector<Float16> input_data1 =
      Float16FromFloat32({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
  // [[[[-6 -5 -4]
  //    [-3 -2 -1]]]] with shape (1, 1, 2, 3)
  std::vector<Float16> input_data2 =
      Float16FromFloat32({-6, -5, -4, -3, -2, -1});

  named_inputs.insert({"input_a", input_data1});
  named_inputs.insert({"input_b", input_data2});
  base::flat_map<std::string, std::vector<Float16>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  // [[[[1.25 2.   3.  ]
  //    [4.   5.   6.  ]]
  //   [[7.   8.   8.75]
  //    [8.75 8.75 8.75]]
  //   [[1.25 1.25 1.25]
  //    [1.25 1.25 1.25]]]] with shape (1, 3, 2, 3)
  EXPECT_EQ(Float16ToFloat32(named_outputs["output"]),
            std::vector<float>({1.25, 2, 3, 4, 5, 6, 7, 8, 8.75, 8.75, 8.75,
                                8.75, 1.25, 1.25, 1.25, 1.25, 1.25, 1.25}));
}

// Test building and computing a graph in the following topology.
//      [input]   [constant_a]
//          \          /
//             concat   [constant_b]
//               \           /
//                   concat
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeConcatWithConstants) {
  std::vector<float> expected_output = {0,  0,  0,  1,  2,  3,
                                        -1, -2, -3, -4, -5, -6};

  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 1, 1, 3}, OperandDataType::kFloat32);

  // [[[[1 2 3]]]] with shape (1, 1, 1, 3)
  std::vector<float> constant_data_a = {1, 2, 3};
  OperandId constant_a_operand_id = builder.BuildConstant(
      {1, 1, 1, 3}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data_a));

  // [[[[-1 -2 -3]
  //    [-4 -5 -6]]]] with shape (1, 1, 2, 3)
  std::vector<float> constant_data_b = {-1, -2, -3, -4, -5, -6};
  OperandId constant_b_operand_id = builder.BuildConstant(
      {1, 1, 2, 3}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data_b));

  OperandId concat_operand_id =
      builder.BuildIntermediateOperand({1, 1, 2, 3}, OperandDataType::kFloat32);
  builder.BuildConcat({input_operand_id, constant_a_operand_id},
                      concat_operand_id, 2);

  OperandId output_operand_id =
      builder.BuildOutput("output", {1, 2, 2, 3}, OperandDataType::kFloat32);
  builder.BuildConcat({concat_operand_id, constant_b_operand_id},
                      output_operand_id, 1);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  // [[[[0 0 0]]]] with shape (1, 1, 1, 3)
  std::vector<float> input_data = {0, 0, 0};

  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  // [[[[ 0  0  0]
  //    [ 1  2  3]]
  //   [[-1 -2 -3]
  //    [-4 -5 -6]]]] with shape (1, 2, 2, 3)
  VerifyFloatDataIsEqual(named_outputs["output"], expected_output);
}

template <typename T>
struct Resample2dTester {
  OperandInfo<T> input;
  BuildResample2dAttributes attributes;
  OperandInfo<float> output;

  void Test(WebNNGraphImplBackendTest& test) {
    // Build the graph with mojo type.
    mojo::Remote<mojom::WebNNGraphBuilder> remote =
        test.BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", input.dimensions, input.type);
    OperandId output_operand_id =
        builder.BuildOutput("output", output.dimensions, output.type);
    builder.BuildResample2d(input_operand_id, output_operand_id, attributes);

    base::flat_map<std::string, base::span<const T>> named_inputs;
    named_inputs.insert({"input", input.values});
    base::flat_map<std::string, std::vector<float>> named_outputs =
        BuildAndCompute(test.context(), std::move(remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));

    VerifyFloatDataIsEqual(named_outputs["output"], output.values);
  }
};

TEST_P(WebNNGraphImplBackendTest, BuildAndComputeSingleOperatorResample2d) {
  // Test resample2d with "NearestNeighbor" mode, explicit scales = [2, 3] and
  // axes = [2, 3].
  {
    Resample2dTester<float>{
        .input = {.type = OperandDataType::kFloat32,
                  .dimensions = {1, 1, 2, 2},
                  // [[[[1 2]
                  //    [3 4]]]] with shape (1, 1, 2, 2)
                  .values = {1, 2, 3, 4}},
        .attributes = {.scales = std::vector<float>{2, 3}},
        .output = {.type = OperandDataType::kFloat32,
                   .dimensions = {1, 1, 4, 6},
                   // [[[[1 1 1 2 2 2]
                   //    [1 1 1 2 2 2]
                   //    [3 3 3 4 4 4]
                   //    [3 3 3 4 4 4]]]] with shape (1, 1, 4, 6)
                   .values = {1, 1, 1, 2, 2, 2, 1, 1, 1, 2, 2, 2,
                              3, 3, 3, 4, 4, 4, 3, 3, 3, 4, 4, 4}}}
        .Test(*this);
  }
}

// Test building and computing a graph in the following topology.
//      [input]
//         |
//     transpose
//         |
//     transpose
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeGraphWithTwoTranspose) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);

  OperandId transpose_operand_id =
      builder.BuildIntermediateOperand({2, 1, 3, 4}, OperandDataType::kFloat32);
  builder.BuildTranspose(input_operand_id, transpose_operand_id, {1, 0, 2, 3});

  OperandId output_operand_id =
      builder.BuildOutput("output", {4, 3, 1, 2}, OperandDataType::kFloat32);
  builder.BuildTranspose(transpose_operand_id, output_operand_id, {3, 2, 1, 0});

  base::flat_map<std::string, base::span<const float>> named_inputs;
  // [[[[ -1  -2  -3  -4]
  //    [ -5  -6  -7  -8]
  //    [ -9 -10 -11 -12]]
  //   [[ 13  14  15  16]
  //    [ 17  18  19  20]
  //    [ 21  22  23  24]]]] with shape (1, 2, 3, 4)
  std::vector<float> input_data = {-1, -2,  -3,  -4,  -5, -6, -7, -8,
                                   -9, -10, -11, -12, 13, 14, 15, 16,
                                   17, 18,  19,  20,  21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  // [[[[ -1  13]]
  //   [[ -5  17]]
  //   [[ -9  21]]]
  //  [[[ -2  14]]
  //   [[ -6  18]]
  //   [[-10  22]]]
  //  [[[ -3  15]]
  //   [[ -7  19]]
  //   [[-11  23]]]
  //  [[[ -4  16]]
  //   [[ -8  20]]
  //   [[-12  24]]]] with shape (4, 3, 1, 2)
  VerifyFloatDataIsEqual(named_outputs["output"],
                         {-1, 13, -5, 17, -9,  21, -2, 14, -6, 18, -10, 22,
                          -3, 15, -7, 19, -11, 23, -4, 16, -8, 20, -12, 24});
}

// Test building and computing a graph in the following topology.
//      [input]
//         |
//     transpose
//         |
//       relu
TEST_P(WebNNGraphImplBackendTest, BuildAndComputeGraphWithTransposeAndRelu) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);

  OperandId transpose_operand_id =
      builder.BuildIntermediateOperand({4, 3, 1, 2}, OperandDataType::kFloat32);
  builder.BuildTranspose(input_operand_id, transpose_operand_id, {3, 2, 0, 1});

  OperandId output_operand_id =
      builder.BuildOutput("output", {4, 3, 1, 2}, OperandDataType::kFloat32);
  builder.BuildRelu(transpose_operand_id, output_operand_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  // [[[[ -1  -2  -3  -4]
  //    [ -5  -6  -7  -8]
  //    [ -9 -10 -11 -12]]
  //   [[ 13  14  15  16]
  //    [ 17  18  19  20]
  //    [ 21  22  23  24]]]] with shape (1, 2, 3, 4)
  std::vector<float> input_data = {-1, -2,  -3,  -4,  -5, -6, -7, -8,
                                   -9, -10, -11, -12, 13, 14, 15, 16,
                                   17, 18,  19,  20,  21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));
  // [[[[ 0  13]]
  //   [[ 0  17]]
  //   [[ 0  21]]]
  //  [[[ 0  14]]
  //   [[ 0  18]]
  //   [[ 0  22]]]
  //  [[[ 0  15]]
  //   [[ 0  19]]
  //   [[ 0  23]]]
  //  [[[ 0  16]]
  //   [[ 0  20]]
  //   [[ 0  24]]]] wit shape (4, 3, 1, 2)
  VerifyFloatDataIsEqual(named_outputs["output"],
                         {0, 13, 0, 17, 0, 21, 0, 14, 0, 18, 0, 22,
                          0, 15, 0, 19, 0, 23, 0, 16, 0, 20, 0, 24});
}

// Test building and computing a graph in the following topology.
//      [input]
//         |
//     transpose
//         |
//      reshape
//         |
//      reshape
//         |
//     transpose
TEST_P(WebNNGraphImplBackendTest,
       BuildAndComputeGraphWithTransposeAndTwoReshape) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);

  OperandId transpose_operand_id =
      builder.BuildIntermediateOperand({4, 3, 1, 2}, OperandDataType::kFloat32);
  builder.BuildTranspose(input_operand_id, transpose_operand_id, {3, 2, 0, 1});

  OperandId reshape_operand_id1 =
      builder.BuildIntermediateOperand({2, 2, 6}, OperandDataType::kFloat32);
  builder.BuildReshape(transpose_operand_id, reshape_operand_id1);

  OperandId reshape_operand_id2 =
      builder.BuildIntermediateOperand({12, 2}, OperandDataType::kFloat32);
  builder.BuildReshape(reshape_operand_id1, reshape_operand_id2);

  OperandId output_operand_id =
      builder.BuildOutput("output", {2, 12}, OperandDataType::kFloat32);
  builder.BuildTranspose(reshape_operand_id2, output_operand_id, {1, 0});

  base::flat_map<std::string, base::span<const float>> named_inputs;
  // [[[[ -1  -2  -3  -4]
  //    [ -5  -6  -7  -8]
  //    [ -9 -10 -11 -12]]
  //   [[ 13  14  15  16]
  //    [ 17  18  19  20]
  //    [ 21  22  23  24]]]] with shape (1, 2, 3, 4)
  std::vector<float> input_data = {-1, -2,  -3,  -4,  -5, -6, -7, -8,
                                   -9, -10, -11, -12, 13, 14, 15, 16,
                                   17, 18,  19,  20,  21, 22, 23, 24};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));

  // [[ -1  -5  -9  -2  -6 -10  -3  -7 -11  -4  -8 -12]
  //  [ 13  17  21  14  18  22  15  19  23  16  20  24]] wit shape (2, 12)
  VerifyFloatDataIsEqual(named_outputs["output"],
                         {-1, -5, -9, -2, -6, -10, -3, -7, -11, -4, -8, -12,
                          13, 17, 21, 14, 18, 22,  15, 19, 23,  16, 20, 24});
}

// Test building and computing a graph in the following topology.
//         [input]
//            |
//           relu
//          /    \
//     reshape    transpose
//        |           |
//    [output1]   [output2]
TEST_P(WebNNGraphImplBackendTest,
       BuildAndComputeGraphWithTransposeAndTwoOutputs) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 2}, OperandDataType::kFloat32);
  OperandId relu_operand_id =
      builder.BuildIntermediateOperand({1, 2, 3, 2}, OperandDataType::kFloat32);
  builder.BuildRelu(input_operand_id, relu_operand_id);

  OperandId output1_operand_id =
      builder.BuildOutput("output1", {3, 4}, OperandDataType::kFloat32);
  OperandId output2_operand_id =
      builder.BuildOutput("output2", {1, 2, 2, 3}, OperandDataType::kFloat32);
  builder.BuildReshape(relu_operand_id, output1_operand_id);
  builder.BuildTranspose(relu_operand_id, output2_operand_id, {0, 3, 1, 2});

  base::flat_map<std::string, base::span<const float>> named_inputs;
  // [[[[ -1  -2]
  //    [ -5 -10]
  //    [ -7   0]]
  //   [[  1   2]
  //    [  3   6]
  //    [ 10  20]]]] with shape (1, 2, 3, 2)
  std::vector<float> input_data = {-1, -2, -5, -10, -7, 0, 1, 2, 3, 6, 10, 20};
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                      std::move(named_inputs));
  // [[ 0  0  0  0]
  //  [ 0  0  1  2]
  //  [ 3  6 10 20]] with shape (3, 4)
  VerifyFloatDataIsEqual(named_outputs["output1"],
                         {0, 0, 0, 0, 0, 0, 1, 2, 3, 6, 10, 20});
  // [[[[ 0  0  0]
  //    [ 1  3 10]]
  //   [[ 0  0  0]
  //    [ 2  6 20]]]] with shape (1, 2, 2, 3)
  VerifyFloatDataIsEqual(named_outputs["output2"],
                         {0, 0, 0, 1, 3, 10, 0, 0, 0, 2, 6, 20});
}

// Test building and computing a graph which can't be automatically fused
// because the output of conv2d is used by two operations or as graph's output.
TEST_P(WebNNGraphImplBackendTest,
       MultipleOutputsCanNotFuseStandaloneActivation) {
  //     [input]
  //        |
  //       conv
  //      /    \
  //     /      \
  //   relu1    relu2
  //     |        |
  // [output1][output2]
  {
    // Build the mojom graph info.
    mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", {1, 1, 5, 5}, OperandDataType::kFloat32);
    OperandId filter_operand_id = builder.BuildConstant(
        {1, 1, 3, 3}, OperandDataType::kFloat32,
        base::as_byte_span(
            base::allow_nonunique_obj,
            {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    OperandId conv2d_output_operand_id = builder.BuildIntermediateOperand(
        {1, 1, 5, 5}, OperandDataType::kFloat32);

    BuildConv2dAttributes attributes{
        .padding = {1, 1, 1, 1},
    };
    OperandInfo<float> conv2d_bias = {
        .type = OperandDataType::kFloat32, .dimensions = {1}, .values = {-100}};

    OperandId bias_operand_id = builder.BuildConstant(
        conv2d_bias.dimensions, conv2d_bias.type,
        base::as_byte_span(base::allow_nonunique_obj, conv2d_bias.values));

    builder.BuildConv2d(mojom::Conv2d::Kind::kDirect, input_operand_id,
                        filter_operand_id, conv2d_output_operand_id,
                        std::move(attributes), bias_operand_id);

    OperandId relu1_output_operand_id =
        builder.BuildOutput("output1", {1, 1, 5, 5}, OperandDataType::kFloat32);
    builder.BuildRelu(conv2d_output_operand_id, relu1_output_operand_id);

    OperandId relu2_output_operand_id =
        builder.BuildOutput("output2", {1, 1, 5, 5}, OperandDataType::kFloat32);
    builder.BuildRelu(conv2d_output_operand_id, relu2_output_operand_id);

    base::flat_map<std::string, base::span<const float>> named_inputs;

    named_inputs.insert(
        {"input", {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,
                   13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}});
    base::flat_map<std::string, std::vector<float>> named_outputs =
        BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                        std::move(named_inputs));

    std::vector<float> expected_output_data{0,  0,  0, 0,  0,  0,  0, 0,  0,
                                            0,  0,  0, 8,  17, 0,  0, 44, 53,
                                            62, 11, 0, 11, 17, 23, 0};
    VerifyFloatDataIsEqual(named_outputs["output1"], expected_output_data);
    VerifyFloatDataIsEqual(named_outputs["output2"], expected_output_data);
  }
  //     [input]
  //        |
  //       conv
  //      /    \
  //     /      \
  //  reshape   relu
  //     |        |
  // [output1][output2]
  {
    // Build the mojom graph info.
    mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", {1, 1, 5, 5}, OperandDataType::kFloat32);
    OperandId filter_operand_id = builder.BuildConstant(
        {1, 1, 3, 3}, OperandDataType::kFloat32,
        base::as_byte_span(
            base::allow_nonunique_obj,
            {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    OperandId conv2d_output_operand_id = builder.BuildIntermediateOperand(
        {1, 1, 5, 5}, OperandDataType::kFloat32);

    BuildConv2dAttributes attributes{
        .padding = {1, 1, 1, 1},
    };
    OperandInfo<float> conv2d_bias = {
        .type = OperandDataType::kFloat32, .dimensions = {1}, .values = {-100}};

    OperandId bias_operand_id = builder.BuildConstant(
        conv2d_bias.dimensions, conv2d_bias.type,
        base::as_byte_span(base::allow_nonunique_obj, conv2d_bias.values));

    builder.BuildConv2d(mojom::Conv2d::Kind::kDirect, input_operand_id,
                        filter_operand_id, conv2d_output_operand_id,
                        std::move(attributes), bias_operand_id);

    OperandId reshape_output_operand_id =
        builder.BuildOutput("output1", {1, 5, 1, 5}, OperandDataType::kFloat32);
    builder.BuildReshape(conv2d_output_operand_id, reshape_output_operand_id);

    OperandId relu_output_operand_id =
        builder.BuildOutput("output2", {1, 1, 5, 5}, OperandDataType::kFloat32);
    builder.BuildRelu(conv2d_output_operand_id, relu_output_operand_id);

    base::flat_map<std::string, base::span<const float>> named_inputs;

    named_inputs.insert(
        {"input", {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,
                   13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}});
    base::flat_map<std::string, std::vector<float>> named_outputs =
        BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                        std::move(named_inputs));

    VerifyFloatDataIsEqual(
        named_outputs["output1"],
        {-88, -79, -73, -67, -76, -67, -46, -37, -28, -49, -37, -1, 8,
         17,  -19, -7,  44,  53,  62,  11,  -28, 11,  17,  23,  -16});
    VerifyFloatDataIsEqual(named_outputs["output2"],
                           {0,  0, 0, 0,  0,  0,  0,  0, 0,  0,  0,  0, 8,
                            17, 0, 0, 44, 53, 62, 11, 0, 11, 17, 23, 0});
  }
  //     [input]
  //        |
  //      conv2d
  //      /    \
  //     /      \
  //   relu      \
  //     |        \
  // [output1] [output2]
  {
    // Build the mojom graph info.
    mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    OperandId input_operand_id =
        builder.BuildInput("input", {1, 1, 5, 5}, OperandDataType::kFloat32);
    OperandId filter_operand_id = builder.BuildConstant(
        {1, 1, 3, 3}, OperandDataType::kFloat32,
        base::as_byte_span(
            base::allow_nonunique_obj,
            {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    OperandId conv2d_output_operand_id = builder.BuildIntermediateOperand(
        {1, 1, 5, 5}, OperandDataType::kFloat32);

    BuildConv2dAttributes attributes{
        .padding = {1, 1, 1, 1},
    };
    OperandInfo<float> conv2d_bias = {
        .type = OperandDataType::kFloat32, .dimensions = {1}, .values = {-100}};

    OperandId bias_operand_id = builder.BuildConstant(
        conv2d_bias.dimensions, conv2d_bias.type,
        base::as_byte_span(base::allow_nonunique_obj, conv2d_bias.values));

    builder.BuildConv2d(mojom::Conv2d::Kind::kDirect, input_operand_id,
                        filter_operand_id, conv2d_output_operand_id,
                        std::move(attributes), bias_operand_id);
    builder.AddOutput("output2", conv2d_output_operand_id);

    OperandId relu_output_operand_id =
        builder.BuildOutput("output1", {1, 1, 5, 5}, OperandDataType::kFloat32);
    builder.BuildRelu(conv2d_output_operand_id, relu_output_operand_id);

    base::flat_map<std::string, base::span<const float>> named_inputs;

    named_inputs.insert(
        {"input", {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,
                   13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}});
    base::flat_map<std::string, std::vector<float>> named_outputs =
        BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                        std::move(named_inputs));

    VerifyFloatDataIsEqual(named_outputs["output1"],
                           {0,  0, 0, 0,  0,  0,  0,  0, 0,  0,  0,  0, 8,
                            17, 0, 0, 44, 53, 62, 11, 0, 11, 17, 23, 0});
    VerifyFloatDataIsEqual(
        named_outputs["output2"],
        {-88, -79, -73, -67, -76, -67, -46, -37, -28, -49, -37, -1, 8,
         17,  -19, -7,  44,  53,  62,  11,  -28, 11,  17,  23,  -16});
  }
}

// Regression test: depthwise conv2d with kernel_size > kMaxPrimaryTile (25)
// causes XNNPACK to use the igemm path instead of dwconv. With large groups
// the igemm packed-weights size overflows int32_t.
TEST_P(WebNNGraphImplBackendTest, Conv2dIgemmPackedWeightsOverflow) {
  // groups chosen so that igemm packed weights =
  //   ((26 * RoundUp(1,8) * 4) + 12) * RoundUp(1,128) * groups
  //   = 108032 * 19879 > INT32_MAX.
  constexpr uint32_t kGroups = 19879;
  constexpr uint32_t kFilterHeight = 26;
  constexpr uint32_t kFilterWidth = 1;

  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);

  OperandId input_operand_id =
      builder.BuildInput("input", {1, kFilterHeight, kFilterWidth, kGroups},
                         OperandDataType::kFloat32);

  std::vector<float> filter_data(kFilterHeight * kFilterWidth * kGroups, 0.0f);
  OperandId filter_operand_id = builder.BuildConstant(
      {1, kFilterHeight, kFilterWidth, kGroups}, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, filter_data));

  OperandId output_operand_id = builder.BuildOutput(
      "output", {1, 1, 1, kGroups}, OperandDataType::kFloat32);

  builder.BuildConv2d(mojom::Conv2d::Kind::kDirect, input_operand_id,
                      filter_operand_id, output_operand_id,
                      BuildConv2dAttributes{.groups = kGroups},
                      /*bias_operand_id=*/std::nullopt);

  std::vector<float> input_data(kFilterHeight * kFilterWidth * kGroups, 0.0f);
  base::flat_map<std::string, base::span<const float>> named_inputs;
  named_inputs.insert({"input", input_data});

  std::ignore = BuildAndCompute(
      context(), std::move(remote), builder.TakeGraphInfo(),
      std::move(named_inputs), BuildAndComputeExpectation::kCreateGraphFailure);
}

TEST_P(WebNNGraphImplBackendTest, DestroyContextDuringBuild) {
  // Build the mojom graph info.
  mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
  GraphInfoBuilder builder(remote);
  OperandId input_operand_id =
      builder.BuildInput("input", {1, 2, 3, 4}, OperandDataType::kFloat32);
  OperandId output_operand_id =
      builder.BuildOutput("output1", {1, 1, 6, 4}, OperandDataType::kFloat32);
  builder.BuildReshape(input_operand_id, output_operand_id);

  // The CreateGraph callback should never be called.
  remote->CreateGraph(
      builder.TakeGraphInfo(),
      base::BindOnce(
          [](base::expected<mojom::CreateGraphSuccessPtr, mojom::ErrorPtr>
                 result) { NOTREACHED(); }));

  // Destroy the context and wait for any pending tasks to complete.
  compiler_context().reset();
  context().reset();
  webnn_test_environment_.RunUntilIdle();
}

// A tensor the renderer never writes must read as zeros, so a renderer cannot
// observe whatever the allocation previously held. A tensor without read or
// write usage is the one that may live in device-only memory, and that same
// lack of read usage means it cannot be read back directly, so a graph copies
// it into a tensor that can be.
TEST_P(WebNNGraphImplBackendTest, NewGraphInputTensorIsZeroInitialized) {
  // The staging chunk is 4 MiB, so these cover a partial chunk, exactly one
  // chunk, and several chunks followed by a partial one.
  for (uint32_t elements :
       {uint32_t{1}, uint32_t{1024 * 1024}, uint32_t{2 * 1024 * 1024 + 2}}) {
    SCOPED_TRACE(elements);

    mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);
    const OperandId input_operand_id =
        builder.BuildInput("input", {elements}, OperandDataType::kFloat32);
    const OperandId output_operand_id =
        builder.BuildOutput("output", {elements, 1}, OperandDataType::kFloat32);
    builder.BuildReshape(input_operand_id, output_operand_id);

    base::test::TestFuture<
        base::expected<mojom::CreateGraphSuccessPtr, mojom::ErrorPtr>>
        create_graph_future;
    remote->CreateGraph(builder.TakeGraphInfo(),
                        create_graph_future.GetCallback());
    auto create_graph_result = create_graph_future.Take();
    ASSERT_TRUE(create_graph_result.has_value())
        << create_graph_result.error()->message;

    // Never written, and without read or write usage so that a backend with
    // device-only memory places it there.
    TensorRemoteAndHandle input = CreateTensor(
        context(),
        mojom::TensorInfo::New(
            OperandDescriptor::UnsafeCreateForTesting(
                OperandDataType::kFloat32, std::array<uint32_t, 1>{elements}),
            MLTensorUsage()));

    // Filled with a non-zero pattern first, so a dispatch that never wrote the
    // output could not be mistaken for a zeroed input.
    const std::vector<uint8_t> non_zero(elements * sizeof(float), 0xff);
    TensorRemoteAndHandle output = CreateTensorWithValues(
        context(),
        mojom::TensorInfo::New(OperandDescriptor::UnsafeCreateForTesting(
                                   OperandDataType::kFloat32,
                                   std::array<uint32_t, 2>{elements, 1}),
                               MLTensorUsage{MLTensorUsageFlags::kRead,
                                             MLTensorUsageFlags::kWrite}),
        non_zero);

    context()->Dispatch(create_graph_result.value()->graph_token,
                        {{"input", input.handle}}, {{"output", output.handle}});

    base::test::TestFuture<mojom::ReadTensorResultPtr> read_tensor_future;
    output.remote->ReadTensor(read_tensor_future.GetCallback());
    mojom::ReadTensorResultPtr read_tensor_result = read_tensor_future.Take();
    ASSERT_FALSE(read_tensor_result->is_error());

    // Checked as bytes rather than floats because -0.0f compares equal to 0.
    const mojo_base::BigBuffer buffer =
        std::move(read_tensor_result->get_buffer());
    ASSERT_EQ(buffer.size(), non_zero.size());
    EXPECT_TRUE(std::ranges::all_of(base::span(buffer),
                                    [](uint8_t byte) { return byte == 0; }));
  }
}

// A backend or EP that pools device allocations must clear them before reuse,
// so the renderer cannot observe a previous tensor's contents.
TEST_P(WebNNGraphImplBackendTest, ReusedGraphInputTensorIsZeroInitialized) {
  for (uint32_t elements :
       {uint32_t{1}, uint32_t{1024 * 1024}, uint32_t{2 * 1024 * 1024 + 2}}) {
    SCOPED_TRACE(elements);

    // Builds a graph that copies `input_shape` into `output_shape`.
    auto build_reshape_graph = [&](std::vector<uint32_t> input_shape,
                                   std::vector<uint32_t> output_shape) {
      mojo::Remote<mojom::WebNNGraphBuilder> remote =
          BindNewGraphBuilderRemote();
      GraphInfoBuilder builder(remote);
      const OperandId input_operand_id =
          builder.BuildInput("input", input_shape, OperandDataType::kFloat32);
      const OperandId output_operand_id = builder.BuildOutput(
          "output", output_shape, OperandDataType::kFloat32);
      builder.BuildReshape(input_operand_id, output_operand_id);

      base::test::TestFuture<
          base::expected<mojom::CreateGraphSuccessPtr, mojom::ErrorPtr>>
          create_graph_future;
      remote->CreateGraph(builder.TakeGraphInfo(),
                          create_graph_future.GetCallback());
      return create_graph_future.Take();
    };

    auto create_device_tensor = [&] {
      return CreateTensor(
          context(),
          mojom::TensorInfo::New(OperandDescriptor::UnsafeCreateForTesting(
                                     OperandDataType::kFloat32,
                                     std::array<uint32_t, 2>{elements, 1}),
                                 MLTensorUsage()));
    };

    auto write_graph = build_reshape_graph({elements}, {elements, 1});
    ASSERT_TRUE(write_graph.has_value()) << write_graph.error()->message;
    auto read_graph = build_reshape_graph({elements, 1}, {elements});
    ASSERT_TRUE(read_graph.has_value()) << read_graph.error()->message;

    const std::vector<uint8_t> non_zero(elements * sizeof(float), 0xff);

    // Fill a device tensor with a non-zero pattern through a graph, since it
    // cannot be written directly, then free it.
    {
      TensorRemoteAndHandle source = CreateTensorWithValues(
          context(),
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kFloat32, std::array<uint32_t, 1>{elements}),
              MLTensorUsage{MLTensorUsageFlags::kRead,
                            MLTensorUsageFlags::kWrite}),
          non_zero);
      TensorRemoteAndHandle written = create_device_tensor();
      context()->Dispatch(write_graph.value()->graph_token,
                          {{"input", source.handle}},
                          {{"output", written.handle}});

      base::test::TestFuture<mojom::ReadTensorResultPtr> read_source_future;
      source.remote->ReadTensor(read_source_future.GetCallback());
      mojom::ReadTensorResultPtr read_source_result = read_source_future.Take();
      ASSERT_FALSE(read_source_result->is_error());
      ASSERT_EQ(read_source_result->get_buffer().size(), non_zero.size());
      ASSERT_TRUE(
          std::ranges::all_of(base::span(read_source_result->get_buffer()),
                              [](uint8_t byte) { return byte == 0xff; }));
    }

    // A new device tensor of the same size, which the backend may serve from
    // the allocation just freed.
    TensorRemoteAndHandle reused = create_device_tensor();

    // Filled with a non-zero pattern first, so a dispatch that never wrote the
    // output could not be mistaken for a zeroed input.
    TensorRemoteAndHandle output = CreateTensorWithValues(
        context(),
        mojom::TensorInfo::New(
            OperandDescriptor::UnsafeCreateForTesting(
                OperandDataType::kFloat32, std::array<uint32_t, 1>{elements}),
            MLTensorUsage{MLTensorUsageFlags::kRead,
                          MLTensorUsageFlags::kWrite}),
        non_zero);

    context()->Dispatch(read_graph.value()->graph_token,
                        {{"input", reused.handle}},
                        {{"output", output.handle}});

    base::test::TestFuture<mojom::ReadTensorResultPtr> read_tensor_future;
    output.remote->ReadTensor(read_tensor_future.GetCallback());
    mojom::ReadTensorResultPtr read_tensor_result = read_tensor_future.Take();
    ASSERT_FALSE(read_tensor_result->is_error());

    // Checked as bytes rather than floats because -0.0f compares equal to 0.
    const mojo_base::BigBuffer buffer =
        std::move(read_tensor_result->get_buffer());
    ASSERT_EQ(buffer.size(), non_zero.size());
    EXPECT_TRUE(std::ranges::all_of(base::span(buffer),
                                    [](uint8_t byte) { return byte == 0; }));
  }
}

#if BUILDFLAG(IS_MAC)
TEST_P(WebNNGraphImplBackendTest,
       RejectPool2dWithPaddingGreaterOrEqualToWindow) {
  if (IsIncognito() || base::mac::MacOSVersion() < 14'04'00 ||
      base::mac::GetCPUType() != base::mac::CPUType::kArm ||
      !base::FeatureList::IsEnabled(mojom::features::kWebNNCoreML)) {
    GTEST_SKIP() << "Skipping test because CoreML backend is not active.";
  }

  // Build a transpose-wrapped NHWC pool2d graph matching Blink's layout
  // lowering: Transpose([0, 3, 1, 2]) -> Pool2d -> Transpose([0, 2, 3, 1]).
  auto test_pool2d = [&](mojom::Pool2d::Kind kind,
                         const std::vector<uint32_t>& window_dimensions,
                         const std::vector<uint32_t>& padding,
                         const std::vector<uint32_t>& output_nhwc_shape,
                         BuildAndComputeExpectation expectation) {
    mojo::Remote<mojom::WebNNGraphBuilder> remote = BindNewGraphBuilderRemote();
    GraphInfoBuilder builder(remote);

    OperandId input_nhwc =
        builder.BuildInput("input", {1, 4, 4, 1}, OperandDataType::kFloat32);
    OperandId input_nchw = builder.BuildIntermediateOperand(
        {1, 1, 4, 4}, OperandDataType::kFloat32);
    builder.BuildTranspose(input_nhwc, input_nchw, {0, 3, 1, 2});

    const std::vector<uint32_t> pool_output_nchw_shape = {
        output_nhwc_shape[0], output_nhwc_shape[3], output_nhwc_shape[1],
        output_nhwc_shape[2]};
    OperandId pool_output_nchw = builder.BuildIntermediateOperand(
        pool_output_nchw_shape, OperandDataType::kFloat32);
    builder.BuildPool2d(
        kind, input_nchw, pool_output_nchw,
        BuildPool2dAttributes{.window_dimensions = window_dimensions,
                              .padding = padding,
                              .strides = {1, 1},
                              .dilations = {1, 1}});

    OperandId output_nhwc = builder.BuildOutput("output", output_nhwc_shape,
                                                OperandDataType::kFloat32);
    builder.BuildTranspose(pool_output_nchw, output_nhwc, {0, 2, 3, 1});

    std::vector<float> input_data(16, 1.0f);
    base::flat_map<std::string, base::span<const float>> named_inputs;
    named_inputs.insert({"input", input_data});

    std::ignore =
        BuildAndCompute(context(), std::move(remote), builder.TakeGraphInfo(),
                        std::move(named_inputs), expectation);
  };

  for (mojom::Pool2d::Kind kind :
       {mojom::Pool2d::Kind::kMaxPool2d, mojom::Pool2d::Kind::kAveragePool2d,
        mojom::Pool2d::Kind::kL2Pool2d}) {
    // Top padding > window height (crbug.com/591863283).
    test_pool2d(kind, /*window_dimensions=*/{1, 1}, /*padding=*/{2, 0, 0, 0},
                /*output_nhwc_shape=*/{1, 6, 4, 1},
                BuildAndComputeExpectation::kCreateGraphFailure);
    // Bottom padding > window height.
    test_pool2d(kind, /*window_dimensions=*/{1, 1}, /*padding=*/{0, 2, 0, 0},
                /*output_nhwc_shape=*/{1, 6, 4, 1},
                BuildAndComputeExpectation::kCreateGraphFailure);
    // Left padding > window width.
    test_pool2d(kind, /*window_dimensions=*/{1, 1}, /*padding=*/{0, 0, 2, 0},
                /*output_nhwc_shape=*/{1, 4, 6, 1},
                BuildAndComputeExpectation::kCreateGraphFailure);
    // Right padding > window width.
    test_pool2d(kind, /*window_dimensions=*/{1, 1}, /*padding=*/{0, 0, 0, 2},
                /*output_nhwc_shape=*/{1, 4, 6, 1},
                BuildAndComputeExpectation::kCreateGraphFailure);
    // Padding == window dimension.
    test_pool2d(kind, /*window_dimensions=*/{2, 2}, /*padding=*/{2, 0, 0, 0},
                /*output_nhwc_shape=*/{1, 5, 3, 1},
                BuildAndComputeExpectation::kCreateGraphFailure);
    // Padding < window dimension succeeds.
    test_pool2d(kind, /*window_dimensions=*/{2, 2}, /*padding=*/{1, 1, 1, 1},
                /*output_nhwc_shape=*/{1, 5, 5, 1},
                BuildAndComputeExpectation::kSuccess);
  }
}
#endif  // BUILDFLAG(IS_MAC)

// Regression test: identity-elided ops (`identity`, single-input `concat`,
// empty-axes `reverse`, and scalar `pad`) alias their output operand directly
// to a constant TFLite tensor while keeping the WebNN operand kind `kOutput`.
// `dequantizeLinear` on that alias must still treat the underlying tensor as
// constant instead of emitting a native `DEQUANTIZE` graph output, which
// causes XNNPACK external-value ID aliasing and a heap-buffer-overflow when
// another output tensor is larger.
TEST_P(WebNNGraphImplBackendTest, DequantizeLinearAliasedConstantInput) {
  constexpr uint32_t kNumElements = 122;
  constexpr uint32_t kConcatCopies = 5;
  constexpr float kScale = 0.5f;
  constexpr int8_t kZeroPoint = 1;

  std::vector<int8_t> weights(kNumElements);
  std::vector<float> expected_y(kNumElements);
  for (uint32_t i = 0; i < kNumElements; ++i) {
    weights[i] = static_cast<int8_t>((i % 25) - 12);
    expected_y[i] = (static_cast<float>(weights[i]) - kZeroPoint) * kScale;
  }
  std::vector<int8_t> expected_z;
  expected_z.reserve(kNumElements * kConcatCopies);
  for (uint32_t copy = 0; copy < kConcatCopies; ++copy) {
    expected_z.insert(expected_z.end(), weights.begin(), weights.end());
  }

  enum class AliasKind {
    kIdentity,
    kChainedIdentity,
    kSingleInputConcat,
    kEmptyAxesReverse,
  };

  // Run on both the fixture's default context (`kGpu`) and an explicit `kCpu`
  // context so the TFLite/LiteRT XNNPACK CPU delegate is always exercised even
  // when a GPU accelerator is available.
  mojo::Remote<mojom::WebNNContext> cpu_context;
  mojo::Remote<mojom::WebNNCompilerContext> cpu_compiler_context;
  {
    base::test::TestFuture<mojom::CreateContextResultPtr> create_context_future;
    provider_remote_->CreateWebNNContext(
        mojom::CreateContextOptions::New(
            mojom::Device::kCpu,
            mojom::CreateContextOptions::PowerPreference::kDefault),
        create_context_future.GetCallback());
    mojom::CreateContextResultPtr create_context_result =
        create_context_future.Take();
    ASSERT_TRUE(create_context_result->is_success())
        << create_context_result->get_error()->message;
    cpu_context.Bind(
        std::move(create_context_result->get_success()->context_remote));
    if (create_context_result->get_success()
            ->compiler_context_remote.is_valid()) {
      cpu_compiler_context.Bind(std::move(
          create_context_result->get_success()->compiler_context_remote));
    }
  }

  auto bind_builder = [&](bool use_cpu) {
    if (!use_cpu) {
      return BindNewGraphBuilderRemote();
    }
    mojo::Remote<mojom::WebNNGraphBuilder> remote;
    if (cpu_compiler_context.is_bound()) {
      cpu_compiler_context->CreateGraphBuilder(
          remote.BindNewPipeAndPassReceiver());
    } else {
      cpu_context->CreateGraphBuilder(remote.BindNewPipeAndPassReceiver());
    }
    return remote;
  };

  for (bool use_cpu : {true, false}) {
    SCOPED_TRACE(use_cpu ? "kCpu" : "kGpu");
    mojo::Remote<mojom::WebNNContext>& active_context =
        use_cpu ? cpu_context : context();

    for (AliasKind alias_kind :
         {AliasKind::kIdentity, AliasKind::kChainedIdentity,
          AliasKind::kSingleInputConcat, AliasKind::kEmptyAxesReverse}) {
      SCOPED_TRACE(static_cast<int>(alias_kind));

      mojo::Remote<mojom::WebNNGraphBuilder> remote = bind_builder(use_cpu);
      GraphInfoBuilder builder(remote);

      const OperandId w_id = builder.BuildConstant(
          {kNumElements}, OperandDataType::kInt8, base::as_byte_span(weights));
      const std::array<float, 1> scale_data = {kScale};
      const OperandId scale_id = builder.BuildConstant(
          {1}, OperandDataType::kFloat32,
          base::as_byte_span(base::allow_nonunique_obj, scale_data));
      const std::array<int8_t, 1> zero_data = {kZeroPoint};
      const OperandId zero_id = builder.BuildConstant(
          {1}, OperandDataType::kInt8, base::as_byte_span(zero_data));

      const OperandId d_id = builder.BuildIntermediateOperand(
          {kNumElements}, OperandDataType::kFloat32);
      builder.BuildDequantizeLinear(w_id, scale_id, zero_id, d_id);

      const OperandId concat_id = builder.BuildIntermediateOperand(
          {kNumElements * kConcatCopies}, OperandDataType::kFloat32);
      builder.BuildConcat(std::vector<OperandId>(kConcatCopies, d_id),
                          concat_id, /*axis=*/0);

      const OperandId z_id = builder.BuildOutput(
          "z", {kNumElements * kConcatCopies}, OperandDataType::kInt8);
      builder.BuildQuantizeLinear(concat_id, scale_id, zero_id, z_id);

      const OperandId alias_id = builder.BuildIntermediateOperand(
          {kNumElements}, OperandDataType::kInt8);
      switch (alias_kind) {
        case AliasKind::kIdentity:
          builder.BuildElementWiseUnary(
              mojom::ElementWiseUnary::Kind::kIdentity, w_id, alias_id);
          break;
        case AliasKind::kChainedIdentity: {
          const OperandId first_alias_id = builder.BuildIntermediateOperand(
              {kNumElements}, OperandDataType::kInt8);
          builder.BuildElementWiseUnary(
              mojom::ElementWiseUnary::Kind::kIdentity, w_id, first_alias_id);
          builder.BuildElementWiseUnary(
              mojom::ElementWiseUnary::Kind::kIdentity, first_alias_id,
              alias_id);
          break;
        }
        case AliasKind::kSingleInputConcat:
          builder.BuildConcat({w_id}, alias_id, /*axis=*/0);
          break;
        case AliasKind::kEmptyAxesReverse:
          builder.BuildReverse(w_id, alias_id, /*axes=*/{});
          break;
      }

      const OperandId y_id =
          builder.BuildOutput("y", {kNumElements}, OperandDataType::kFloat32);
      builder.BuildDequantizeLinear(alias_id, scale_id, zero_id, y_id);

      base::test::TestFuture<
          base::expected<mojom::CreateGraphSuccessPtr, mojom::ErrorPtr>>
          create_graph_future;
      remote->CreateGraph(builder.TakeGraphInfo(),
                          create_graph_future.GetCallback());
      auto create_graph_result = create_graph_future.Take();
      ASSERT_TRUE(create_graph_result.has_value())
          << create_graph_result.error()->message;

      TensorRemoteAndHandle z_tensor = CreateTensor(
          active_context,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kInt8,
                  std::array<uint32_t, 1>{kNumElements * kConcatCopies}),
              MLTensorUsage{MLTensorUsageFlags::kRead}));
      TensorRemoteAndHandle y_tensor = CreateTensor(
          active_context,
          mojom::TensorInfo::New(OperandDescriptor::UnsafeCreateForTesting(
                                     OperandDataType::kFloat32,
                                     std::array<uint32_t, 1>{kNumElements}),
                                 MLTensorUsage{MLTensorUsageFlags::kRead}));

      active_context->Dispatch(
          create_graph_result.value()->graph_token, {},
          {{"z", z_tensor.handle}, {"y", y_tensor.handle}});

      base::test::TestFuture<mojom::ReadTensorResultPtr> read_z_future;
      z_tensor.remote->ReadTensor(read_z_future.GetCallback());
      mojom::ReadTensorResultPtr read_z_result = read_z_future.Take();
      ASSERT_FALSE(read_z_result->is_error());
      EXPECT_EQ(base::span(read_z_result->get_buffer()),
                base::as_byte_span(expected_z));

      base::test::TestFuture<mojom::ReadTensorResultPtr> read_y_future;
      y_tensor.remote->ReadTensor(read_y_future.GetCallback());
      mojom::ReadTensorResultPtr read_y_result = read_y_future.Take();
      ASSERT_FALSE(read_y_result->is_error());
      const mojo_base::BigBuffer y_buffer =
          std::move(read_y_result->get_buffer());
      ASSERT_EQ(y_buffer.size(), expected_y.size() * sizeof(float));
      std::vector<float> actual_y(kNumElements);
      base::as_writable_byte_span(base::allow_nonunique_obj, actual_y)
          .copy_from(base::span(y_buffer));
      VerifyFloatDataIsEqual(actual_y, expected_y);
    }

    // Also cover scalar `pad`, which elides to an identity on rank-0 tensors
    // (`pad` supports uint8 rather than int8).
    {
      SCOPED_TRACE("scalar_pad");
      constexpr uint8_t kUint8ZeroPoint = 1;
      constexpr uint8_t kScalarWeight = 42;
      const float expected_scalar_y =
          (static_cast<float>(kScalarWeight) - kUint8ZeroPoint) * kScale;

      std::vector<uint8_t> uint8_weights(kNumElements);
      for (uint32_t i = 0; i < kNumElements; ++i) {
        uint8_weights[i] = static_cast<uint8_t>(i);
      }
      std::vector<uint8_t> expected_uint8_z;
      expected_uint8_z.reserve(kNumElements * kConcatCopies);
      for (uint32_t copy = 0; copy < kConcatCopies; ++copy) {
        expected_uint8_z.insert(expected_uint8_z.end(), uint8_weights.begin(),
                                uint8_weights.end());
      }

      mojo::Remote<mojom::WebNNGraphBuilder> remote = bind_builder(use_cpu);
      GraphInfoBuilder builder(remote);

      const OperandId w_vec_id = builder.BuildConstant(
          {kNumElements}, OperandDataType::kUint8, uint8_weights);
      const std::array<float, 1> scale_data = {kScale};
      const OperandId scale_id = builder.BuildConstant(
          {1}, OperandDataType::kFloat32,
          base::as_byte_span(base::allow_nonunique_obj, scale_data));
      const std::array<uint8_t, 1> zero_data = {kUint8ZeroPoint};
      const OperandId zero_id =
          builder.BuildConstant({1}, OperandDataType::kUint8, zero_data);

      const OperandId d_id = builder.BuildIntermediateOperand(
          {kNumElements}, OperandDataType::kFloat32);
      builder.BuildDequantizeLinear(w_vec_id, scale_id, zero_id, d_id);

      const OperandId concat_id = builder.BuildIntermediateOperand(
          {kNumElements * kConcatCopies}, OperandDataType::kFloat32);
      builder.BuildConcat(std::vector<OperandId>(kConcatCopies, d_id),
                          concat_id, /*axis=*/0);

      const OperandId z_id = builder.BuildOutput(
          "z", {kNumElements * kConcatCopies}, OperandDataType::kUint8);
      builder.BuildQuantizeLinear(concat_id, scale_id, zero_id, z_id);

      const std::array<uint8_t, 1> scalar_weight_data = {kScalarWeight};
      const OperandId w_scalar_id = builder.BuildConstant(
          {}, OperandDataType::kUint8, scalar_weight_data);
      const OperandId scalar_scale_id = builder.BuildConstant(
          {}, OperandDataType::kFloat32,
          base::as_byte_span(base::allow_nonunique_obj, scale_data));
      const OperandId scalar_zero_id =
          builder.BuildConstant({}, OperandDataType::kUint8, zero_data);
      // Eagerly serialize `w_scalar_id` with matching quantization parameters
      // before `pad` aliases it, matching the QDQ fusion precondition.
      const OperandId d_scalar_id =
          builder.BuildIntermediateOperand({}, OperandDataType::kFloat32);
      builder.BuildDequantizeLinear(w_scalar_id, scalar_scale_id,
                                    scalar_zero_id, d_scalar_id);
      const OperandId z_scalar_id =
          builder.BuildOutput("z_scalar", {}, OperandDataType::kUint8);
      builder.BuildQuantizeLinear(d_scalar_id, scalar_scale_id, scalar_zero_id,
                                  z_scalar_id);

      const OperandId alias_id =
          builder.BuildIntermediateOperand({}, OperandDataType::kUint8);
      builder.BuildPad(w_scalar_id, alias_id, /*beginning_padding=*/{},
                       /*ending_padding=*/{},
                       mojom::PaddingMode::Tag::kConstant, /*value=*/0.0f);

      const OperandId y_id =
          builder.BuildOutput("y", {}, OperandDataType::kFloat32);
      builder.BuildDequantizeLinear(alias_id, scalar_scale_id, scalar_zero_id,
                                    y_id);

      base::test::TestFuture<
          base::expected<mojom::CreateGraphSuccessPtr, mojom::ErrorPtr>>
          create_graph_future;
      remote->CreateGraph(builder.TakeGraphInfo(),
                          create_graph_future.GetCallback());
      auto create_graph_result = create_graph_future.Take();
      ASSERT_TRUE(create_graph_result.has_value())
          << create_graph_result.error()->message;

      TensorRemoteAndHandle z_tensor = CreateTensor(
          active_context,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kUint8,
                  std::array<uint32_t, 1>{kNumElements * kConcatCopies}),
              MLTensorUsage{MLTensorUsageFlags::kRead}));
      TensorRemoteAndHandle z_scalar_tensor = CreateTensor(
          active_context,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kUint8, base::span<const uint32_t>()),
              MLTensorUsage{MLTensorUsageFlags::kRead}));
      TensorRemoteAndHandle y_tensor = CreateTensor(
          active_context,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kFloat32, base::span<const uint32_t>()),
              MLTensorUsage{MLTensorUsageFlags::kRead}));

      active_context->Dispatch(create_graph_result.value()->graph_token, {},
                               {{"z", z_tensor.handle},
                                {"z_scalar", z_scalar_tensor.handle},
                                {"y", y_tensor.handle}});

      base::test::TestFuture<mojom::ReadTensorResultPtr> read_z_future;
      z_tensor.remote->ReadTensor(read_z_future.GetCallback());
      mojom::ReadTensorResultPtr read_z_result = read_z_future.Take();
      ASSERT_FALSE(read_z_result->is_error());
      EXPECT_EQ(base::span(read_z_result->get_buffer()),
                base::span(expected_uint8_z));

      base::test::TestFuture<mojom::ReadTensorResultPtr> read_z_scalar_future;
      z_scalar_tensor.remote->ReadTensor(read_z_scalar_future.GetCallback());
      mojom::ReadTensorResultPtr read_z_scalar_result =
          read_z_scalar_future.Take();
      ASSERT_FALSE(read_z_scalar_result->is_error());
      EXPECT_EQ(base::span(read_z_scalar_result->get_buffer()),
                base::span(scalar_weight_data));

      base::test::TestFuture<mojom::ReadTensorResultPtr> read_y_future;
      y_tensor.remote->ReadTensor(read_y_future.GetCallback());
      mojom::ReadTensorResultPtr read_y_result = read_y_future.Take();
      ASSERT_FALSE(read_y_result->is_error());
      const mojo_base::BigBuffer y_buffer =
          std::move(read_y_result->get_buffer());
      ASSERT_EQ(y_buffer.size(), sizeof(float));
      float actual_scalar_y = 0.0f;
      base::byte_span_from_ref(base::allow_nonunique_obj, actual_scalar_y)
          .copy_from(base::span(y_buffer));
      EXPECT_FLOAT_EQ(actual_scalar_y, expected_scalar_y);
    }
  }

  cpu_compiler_context.reset();
  cpu_context.reset();
}

#if BUILDFLAG(WEBNN_USE_LITERT)
// Verifies that requesting a `kGpu` context in `WebNNContextProviderInRenderer`
// falls back cleanly to LiteRT CPU execution (rather than rejecting with
// `kNotSupportedError`) when WebGPU adapter/device acquisition fails at runtime
// or when ML Drift / Dawn is unavailable on the build platform.
TEST(WebNNLiteRtInRendererTest, GpuFallsBackToCpuWhenWebGpuUnavailable) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {
          webnn::mojom::features::kWebMachineLearningNeuralNetwork,
          webnn::mojom::features::kWebNNLiteRTGpuInRenderer,
      },
      /*disabled_features=*/{});

  base::test::TaskEnvironment task_environment;
  bool helper_invoked = false;
  mojo::ScopedMessagePipeHandle in_process_pipe =
      webnn::CreateInProcessContextProvider(
          /*weights_file_creator_pipe=*/mojo::ScopedMessagePipeHandle(),
          task_environment.GetMainThreadTaskRunner(),
          base::BindRepeating(
              [](bool* helper_invoked,
                 scoped_refptr<base::SingleThreadTaskRunner> worker_task_runner,
                 WebGpuContextHelperOnceCallback callback) {
                *helper_invoked = true;
                worker_task_runner->PostTask(
                    FROM_HERE, base::BindOnce(std::move(callback),
                                              WebGpuContextProperties()));
              },
              &helper_invoked));
  mojo::Remote<mojom::WebNNContextProvider> provider_remote(
      mojo::PendingRemote<mojom::WebNNContextProvider>(
          std::move(in_process_pipe), 0u));

  base::test::TestFuture<mojom::CreateContextResultPtr> create_context_future;
  provider_remote->CreateWebNNContext(
      mojom::CreateContextOptions::New(
          mojom::Device::kGpu,
          mojom::CreateContextOptions::PowerPreference::kDefault),
      create_context_future.GetCallback());
  mojom::CreateContextResultPtr create_context_result =
      create_context_future.Take();
  ASSERT_TRUE(create_context_result->is_success())
      << create_context_result->get_error()->message;

#if BUILDFLAG(BUILD_LITERT_WITH_ML_DRIFT) && BUILDFLAG(WEBNN_USE_DAWN)
  EXPECT_TRUE(helper_invoked);
#else
  EXPECT_FALSE(helper_invoked);
#endif
  // `GetContextProperties(kCpu)` retains `kInt64` (unlike `kGpu`), confirming
  // the context downgraded to LiteRT CPU execution.
  EXPECT_TRUE(create_context_result->get_success()
                  ->context_properties.data_type_limits.input.data_types.Has(
                      OperandDataType::kInt64));

  mojo::Remote<mojom::WebNNContext> webnn_context(
      std::move(create_context_result->get_success()->context_remote));
  ASSERT_TRUE(webnn_context.is_bound());

  mojo::Remote<mojom::WebNNGraphBuilder> builder_remote;
  webnn_context->CreateGraphBuilder(
      builder_remote.BindNewPipeAndPassReceiver());
  GraphInfoBuilder builder(builder_remote);
  const std::vector<uint32_t> shape = {1, 2, 2, 1};
  const OperandId input_id =
      builder.BuildInput("input", shape, OperandDataType::kFloat32);
  const OperandId output_id =
      builder.BuildOutput("output", shape, OperandDataType::kFloat32);
  builder.BuildClamp(input_id, output_id, /*min_value=*/0.0f,
                     /*max_value=*/3.0f);

  const std::array<float, 4> input_data = {-2.0f, 0.5f, 1.5f, 5.0f};
  base::flat_map<std::string, base::span<const float>> named_inputs;
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(webnn_context, std::move(builder_remote),
                      builder.TakeGraphInfo(), std::move(named_inputs));
  VerifyFloatDataIsEqual(named_outputs["output"],
                         std::array<float, 4>{0.0f, 0.5f, 1.5f, 3.0f});

  // Wait for `WebNNContextImpl::OnDisconnect()` and `~WebNNContextImpl()` on
  // the worker sequence to finish before resetting `provider_remote`, so
  // `WebNNContextProviderInRenderer`'s `SelfOwnedReceiver` teardown does not
  // destroy `context_impls_` while the context or tensor Mojo receivers are
  // still bound.
  base::RunLoop context_destroyed_loop;
  WebNNContextImpl::SetDestructionCallbackForTesting(
      context_destroyed_loop.QuitClosure());
  webnn_context.reset();
  context_destroyed_loop.Run();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  WebNNContextImpl::SetDestructionCallbackForTesting({});

  provider_remote.reset();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop provider_destroyed_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, provider_destroyed_loop.QuitClosure());
  provider_destroyed_loop.Run();
}

// Verifies end-to-end `WebNNContextProvider` routing for `kGpu` when
// `kWebNNLiteRTGpuInRenderer` is enabled across platforms with and without
// ML Drift / Dawn or an active WebGPU helper.
TEST(WebNNLiteRtInRendererTest, ContextProviderGpuRoutingWithFeatureEnabled) {
  std::vector<base::test::FeatureRef> enabled_features = {
      webnn::mojom::features::kWebMachineLearningNeuralNetwork,
      webnn::mojom::features::kWebNNLiteRTGpuInRenderer,
  };
  std::vector<base::test::FeatureRef> disabled_features;
#if BUILDFLAG(IS_WIN)
  disabled_features.push_back(webnn::mojom::features::kWebNNOnnxRuntime);
#endif
#if BUILDFLAG(IS_APPLE)
  disabled_features.push_back(webnn::mojom::features::kWebNNCoreML);
#endif
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(enabled_features, disabled_features);

  WebNNTestEnvironment webnn_test_environment;
  mojo::Remote<mojom::WebNNContextProvider> provider_remote;
  webnn_test_environment.BindWebNNContextProvider(
      provider_remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<mojom::CreateContextResultPtr> create_context_future;
  provider_remote->CreateWebNNContext(
      mojom::CreateContextOptions::New(
          mojom::Device::kGpu,
          mojom::CreateContextOptions::PowerPreference::kDefault),
      create_context_future.GetCallback());
  mojom::CreateContextResultPtr create_context_result =
      create_context_future.Take();
  ASSERT_TRUE(create_context_result->is_success())
      << create_context_result->get_error()->message;

  // The GPU-process `WebNNContextProviderImpl` should route `kGpu` to the
  // in-renderer provider (`kFallbackToInProcess`) rather than creating a
  // GPU-process context.
  EXPECT_THAT(webnn_test_environment.GetContextBackendNames(),
              testing::IsEmpty());

  mojo::Remote<mojom::WebNNContext> webnn_context(
      std::move(create_context_result->get_success()->context_remote));
  ASSERT_TRUE(webnn_context.is_bound());

  mojo::Remote<mojom::WebNNGraphBuilder> builder_remote;
  webnn_context->CreateGraphBuilder(
      builder_remote.BindNewPipeAndPassReceiver());
  GraphInfoBuilder builder(builder_remote);
  const std::vector<uint32_t> shape = {1, 2, 2, 1};
  const OperandId input_id =
      builder.BuildInput("input", shape, OperandDataType::kFloat32);
  const OperandId output_id =
      builder.BuildOutput("output", shape, OperandDataType::kFloat32);
  builder.BuildClamp(input_id, output_id, /*min_value=*/0.0f,
                     /*max_value=*/3.0f);

  const std::array<float, 4> input_data = {-2.0f, 0.5f, 1.5f, 5.0f};
  base::flat_map<std::string, base::span<const float>> named_inputs;
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(webnn_context, std::move(builder_remote),
                      builder.TakeGraphInfo(), std::move(named_inputs));
  VerifyFloatDataIsEqual(named_outputs["output"],
                         std::array<float, 4>{0.0f, 0.5f, 1.5f, 3.0f});

  webnn_context.reset();
  webnn_test_environment.WaitForAllContextsToBeDestroyed();
  provider_remote.reset();
  webnn_test_environment.TearDown();
}

// Verifies that tearing down an in-renderer LiteRT `kGpu` context while a
// graph dispatch has pending Dawn wire commands completes cleanly and leaves
// pooled Dawn native instances healthy for subsequent contexts.
TEST(WebNNLiteRtInRendererTest, DestroyGpuContextWithPendingDispatch) {
  std::vector<base::test::FeatureRef> enabled_features = {
      webnn::mojom::features::kWebMachineLearningNeuralNetwork,
      webnn::mojom::features::kWebNNLiteRTGpuInRenderer,
  };
  std::vector<base::test::FeatureRef> disabled_features;
#if BUILDFLAG(IS_WIN)
  disabled_features.push_back(webnn::mojom::features::kWebNNOnnxRuntime);
#endif
#if BUILDFLAG(IS_APPLE)
  disabled_features.push_back(webnn::mojom::features::kWebNNCoreML);
#endif
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(enabled_features, disabled_features);

  WebNNTestEnvironment webnn_test_environment;
  mojo::Remote<mojom::WebNNContextProvider> provider_remote;
  webnn_test_environment.BindWebNNContextProvider(
      provider_remote.BindNewPipeAndPassReceiver());

  auto create_gpu_context = [&]() -> mojo::Remote<mojom::WebNNContext> {
    base::test::TestFuture<mojom::CreateContextResultPtr> create_context_future;
    provider_remote->CreateWebNNContext(
        mojom::CreateContextOptions::New(
            mojom::Device::kGpu,
            mojom::CreateContextOptions::PowerPreference::kDefault),
        create_context_future.GetCallback());
    mojom::CreateContextResultPtr create_context_result =
        create_context_future.Take();
    if (!create_context_result->is_success()) {
      ADD_FAILURE() << create_context_result->get_error()->message;
      return {};
    }
#if BUILDFLAG(IS_LINUX) && BUILDFLAG(BUILD_LITERT_WITH_ML_DRIFT) && \
    BUILDFLAG(WEBNN_USE_DAWN)
    EXPECT_FALSE(create_context_result->get_success()
                     ->context_properties.data_type_limits.input.data_types.Has(
                         OperandDataType::kInt64));
#endif
    return mojo::Remote<mojom::WebNNContext>(
        std::move(create_context_result->get_success()->context_remote));
  };

  // Create a GPU context, build and dispatch a graph without waiting for
  // ReadTensor, and immediately tear down the context.
  {
    mojo::Remote<mojom::WebNNContext> webnn_context = create_gpu_context();
    ASSERT_TRUE(webnn_context.is_bound());

    mojo::Remote<mojom::WebNNGraphBuilder> builder_remote;
    webnn_context->CreateGraphBuilder(
        builder_remote.BindNewPipeAndPassReceiver());
    GraphInfoBuilder builder(builder_remote);
    const std::vector<uint32_t> shape = {1, 2, 2, 1};
    const OperandId input_id =
        builder.BuildInput("input", shape, OperandDataType::kFloat32);
    const OperandId output_id =
        builder.BuildOutput("output", shape, OperandDataType::kFloat32);
    builder.BuildClamp(input_id, output_id, /*min_value=*/0.0f,
                       /*max_value=*/3.0f);

    mojom::GraphInfoPtr graph_info = builder.TakeGraphInfo();
    const std::array<float, 4> input_data = {-2.0f, 0.5f, 1.5f, 5.0f};
    auto input_tensor = CreateTensorWithValues(
        webnn_context,
        mojom::TensorInfo::New(
            graph_info->operands.at(input_id.value())->descriptor,
            MLTensorUsage{MLTensorUsageFlags::kWrite}),
        base::as_byte_span(base::allow_nonunique_obj, input_data));
    auto output_tensor =
        CreateTensor(webnn_context,
                     mojom::TensorInfo::New(
                         graph_info->operands.at(output_id.value())->descriptor,
                         MLTensorUsage{MLTensorUsageFlags::kRead}));

    base::test::TestFuture<
        base::expected<mojom::CreateGraphSuccessPtr, mojom::ErrorPtr>>
        create_graph_future;
    builder_remote->CreateGraph(std::move(graph_info),
                                create_graph_future.GetCallback());
    auto create_graph_result = create_graph_future.Take();
    ASSERT_TRUE(create_graph_result.has_value())
        << create_graph_result.error()->message;

    webnn_context->Dispatch(create_graph_result.value()->graph_token,
                            {{"input", input_tensor.handle}},
                            {{"output", output_tensor.handle}});
    webnn_context.FlushForTesting();
  }
  webnn_test_environment.WaitForAllContextsToBeDestroyed();

  // Verify a subsequent GPU context still computes correctly.
  {
    mojo::Remote<mojom::WebNNContext> webnn_context = create_gpu_context();
    ASSERT_TRUE(webnn_context.is_bound());

    mojo::Remote<mojom::WebNNGraphBuilder> builder_remote;
    webnn_context->CreateGraphBuilder(
        builder_remote.BindNewPipeAndPassReceiver());
    GraphInfoBuilder builder(builder_remote);
    const std::vector<uint32_t> shape = {1, 2, 2, 1};
    const OperandId input_id =
        builder.BuildInput("input", shape, OperandDataType::kFloat32);
    const OperandId output_id =
        builder.BuildOutput("output", shape, OperandDataType::kFloat32);
    builder.BuildClamp(input_id, output_id, /*min_value=*/0.0f,
                       /*max_value=*/3.0f);

    const std::array<float, 4> input_data = {-1.0f, 1.0f, 2.0f, 4.0f};
    base::flat_map<std::string, base::span<const float>> named_inputs;
    named_inputs.insert({"input", input_data});
    base::flat_map<std::string, std::vector<float>> named_outputs =
        BuildAndCompute(webnn_context, std::move(builder_remote),
                        builder.TakeGraphInfo(), std::move(named_inputs));
    VerifyFloatDataIsEqual(named_outputs["output"],
                           std::array<float, 4>{0.0f, 1.0f, 2.0f, 3.0f});
  }
  webnn_test_environment.WaitForAllContextsToBeDestroyed();
  provider_remote.reset();
  webnn_test_environment.TearDown();
}

// Verifies that uploading and computing with a constant larger than the 1 MiB
// serializer chunk capacity (covering both C2S upload and S2C readback chunk
// rollovers) properly flushes, queues, and recycles chunks without corrupting
// commands or results.
TEST(WebNNLiteRtInRendererTest, GpuLargeConstantChunkedFlushAndCompute) {
  std::vector<base::test::FeatureRef> enabled_features = {
      webnn::mojom::features::kWebMachineLearningNeuralNetwork,
      webnn::mojom::features::kWebNNLiteRTGpuInRenderer,
  };
  std::vector<base::test::FeatureRef> disabled_features;
#if BUILDFLAG(IS_WIN)
  disabled_features.push_back(webnn::mojom::features::kWebNNOnnxRuntime);
#endif
#if BUILDFLAG(IS_APPLE)
  disabled_features.push_back(webnn::mojom::features::kWebNNCoreML);
#endif
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(enabled_features, disabled_features);

  WebNNTestEnvironment webnn_test_environment;
  mojo::Remote<mojom::WebNNContextProvider> provider_remote;
  webnn_test_environment.BindWebNNContextProvider(
      provider_remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<mojom::CreateContextResultPtr> create_context_future;
  provider_remote->CreateWebNNContext(
      mojom::CreateContextOptions::New(
          mojom::Device::kGpu,
          mojom::CreateContextOptions::PowerPreference::kDefault),
      create_context_future.GetCallback());
  mojom::CreateContextResultPtr create_context_result =
      create_context_future.Take();
  ASSERT_TRUE(create_context_result->is_success())
      << create_context_result->get_error()->message;
#if BUILDFLAG(IS_LINUX) && BUILDFLAG(BUILD_LITERT_WITH_ML_DRIFT) && \
    BUILDFLAG(WEBNN_USE_DAWN)
  // `GetContextProperties(kGpu)` omits `kInt64`, confirming LiteRT GPU
  // execution is active rather than a silent CPU fallback.
  EXPECT_FALSE(create_context_result->get_success()
                   ->context_properties.data_type_limits.input.data_types.Has(
                       OperandDataType::kInt64));
#endif

  mojo::Remote<mojom::WebNNContext> webnn_context(
      std::move(create_context_result->get_success()->context_remote));
  ASSERT_TRUE(webnn_context.is_bound());

  // 300,000 float32 elements = 1.2 MB > 1 MiB serializer chunk size.
  constexpr uint32_t kElementCount = 300000;
  std::vector<float> constant_data(kElementCount);
  std::vector<float> input_data(kElementCount);
  for (uint32_t i = 0; i < kElementCount; ++i) {
    constant_data[i] = static_cast<float>(i % 97);
    input_data[i] = static_cast<float>((i * 3) % 53);
  }

  mojo::Remote<mojom::WebNNGraphBuilder> builder_remote;
  webnn_context->CreateGraphBuilder(
      builder_remote.BindNewPipeAndPassReceiver());
  GraphInfoBuilder builder(builder_remote);
  const std::vector<uint32_t> shape = {1, kElementCount};
  const OperandId input_id =
      builder.BuildInput("input", shape, OperandDataType::kFloat32);
  const OperandId constant_id = builder.BuildConstant(
      shape, OperandDataType::kFloat32,
      base::as_byte_span(base::allow_nonunique_obj, constant_data));
  const OperandId output_id =
      builder.BuildOutput("output", shape, OperandDataType::kFloat32);
  builder.BuildElementWiseBinary(mojom::ElementWiseBinary::Kind::kAdd, input_id,
                                 constant_id, output_id);

  base::flat_map<std::string, base::span<const float>> named_inputs;
  named_inputs.insert({"input", input_data});
  base::flat_map<std::string, std::vector<float>> named_outputs =
      BuildAndCompute(webnn_context, std::move(builder_remote),
                      builder.TakeGraphInfo(), std::move(named_inputs));
  const std::vector<float>& output = named_outputs["output"];
  ASSERT_EQ(output.size(), kElementCount);
  for (uint32_t idx :
       {0u, 1024u, 262143u, 262144u, 262145u, kElementCount - 1}) {
    EXPECT_FLOAT_EQ(output[idx], input_data[idx] + constant_data[idx]);
  }

  webnn_context.reset();
  webnn_test_environment.WaitForAllContextsToBeDestroyed();
  provider_remote.reset();
  webnn_test_environment.TearDown();
}

// Verifies that tearing down `TestDawnWireContext` while an unflushed
// `Queue::Submit` work-done callback is pending drains device teardown before
// releasing the wire `Instance` so `EventManager::SetFutureReady` does not
// use-after-free the destroyed `Instance`.
TEST(WebNNLiteRtInRendererTest, DestroyDawnWireContextWithPendingQueueSubmit) {
  base::test::TaskEnvironment task_environment;
  base::test::TestFuture<WebGpuContextProperties> future;
  CreateTestWebGpuContext(task_environment.GetMainThreadTaskRunner(),
                          future.GetCallback());
  std::optional<WebGpuContextProperties> properties = future.Take();
#if BUILDFLAG(IS_LINUX) && BUILDFLAG(BUILD_LITERT_WITH_ML_DRIFT) && \
    BUILDFLAG(WEBNN_USE_DAWN)
  ASSERT_TRUE(properties->IsValid());
#else
  if (!properties->IsValid()) {
    GTEST_SKIP() << "WebGPU device unavailable in this test environment.";
  }
#endif

  const DawnProcTable* dawn_procs =
      static_cast<const DawnProcTable*>(properties->dawn_procs.get());
  ASSERT_NE(dawn_procs, nullptr);
  WGPUQueue queue = dawn_procs->deviceGetQueue(properties->wgpu_device.get());
  ASSERT_NE(queue, nullptr);
  dawn_procs->queueSubmit(queue, 0, nullptr);
  dawn_procs->queueRelease(queue);
  // Drop `properties` (and `TestDawnWireContext`) without calling
  // `properties->webgpu_flush` first.
  properties.reset();
}
#endif  // BUILDFLAG(WEBNN_USE_LITERT)

}  // namespace webnn::test
