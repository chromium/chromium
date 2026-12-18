// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "gpu/config/gpu_finch_features.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "services/webnn/buildflags.h"
#include "services/webnn/error.h"
#include "services/webnn/public/cpp/in_renderer_tensor_handle.h"
#include "services/webnn/public/cpp/ml_tensor_usage.h"
#include "services/webnn/public/cpp/operand_descriptor.h"
#include "services/webnn/public/mojom/features.mojom-features.h"
#include "services/webnn/public/mojom/webnn_context.mojom.h"
#include "services/webnn/public/mojom/webnn_context_provider.mojom.h"
#include "services/webnn/public/mojom/webnn_tensor.mojom.h"
#include "services/webnn/webnn_context_impl.h"
#include "services/webnn/webnn_context_provider_impl.h"
#include "services/webnn/webnn_tensor_impl.h"
#include "services/webnn/webnn_test_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif  // BUILDFLAG(IS_MAC)

namespace webnn::test {

namespace {

class BadMessageTestHelper {
 public:
  BadMessageTestHelper() = default;
  ~BadMessageTestHelper() = default;

  const std::optional<std::string>& GetLastBadMessage() const {
    return last_bad_message_report_;
  }

 private:
  void OnBadMessage(const std::string& reason) {
    ASSERT_FALSE(last_bad_message_report_.has_value());
    last_bad_message_report_ = reason;
  }

  std::optional<std::string> last_bad_message_report_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_{
      base::BindRepeating(&BadMessageTestHelper::OnBadMessage,
                          base::Unretained(this))};
};

struct CreateContextSuccess {
  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  blink::WebNNContextToken webnn_context_handle;
};

struct CreateTensorSuccess {
  mojo::AssociatedRemote<mojom::WebNNTensor> webnn_tensor_remote;
  blink::WebNNTensorToken webnn_tensor_handle;
};

#if BUILDFLAG(IS_MAC)
class WebNNTensorImplBackendTest : public testing::Test {
 public:
  explicit WebNNTensorImplBackendTest(
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(
            {webnn::mojom::features::kWebMachineLearningNeuralNetwork},
            disabled_features) {}

  void SetUp() override;
  void TearDown() override;

 protected:
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
  CreateWebNNContext(mojom::Device device = mojom::Device::kGpu);

  base::test::ScopedFeatureList scoped_feature_list_;
  WebNNTestEnvironment webnn_test_environment_;
  mojo::Remote<mojom::WebNNContextProvider> webnn_provider_remote_;
};

void WebNNTensorImplBackendTest::SetUp() {
  if (base::mac::MacOSVersion() < 14'00'00) {
    GTEST_SKIP() << "Skipping test because WebNN is not supported on Mac OS "
                 << base::mac::MacOSVersion();
  }

  webnn_test_environment_.BindWebNNContextProvider(
      webnn_provider_remote_.BindNewPipeAndPassReceiver());

  GTEST_SKIP() << "WebNNTensor not implemented on macOS";
}
#elif BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)
class WebNNTensorImplBackendTest : public testing::Test {
 public:
  explicit WebNNTensorImplBackendTest(
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(
            {webnn::mojom::features::kWebMachineLearningNeuralNetwork},
            disabled_features) {
    webnn_test_environment_.BindWebNNContextProvider(
        webnn_provider_remote_.BindNewPipeAndPassReceiver());
  }

  void TearDown() override;

 protected:
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
  CreateWebNNContext(mojom::Device device = mojom::Device::kGpu);

  base::test::ScopedFeatureList scoped_feature_list_;
  WebNNTestEnvironment webnn_test_environment_;
  mojo::Remote<mojom::WebNNContextProvider> webnn_provider_remote_;
};
#endif  // BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)

void WebNNTensorImplBackendTest::TearDown() {
  // Give WebNNContext a chance to disconnect and complete teardown.
  webnn_test_environment_.WaitForAllContextsToBeDestroyed();
}

base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
WebNNTensorImplBackendTest::CreateWebNNContext(mojom::Device device) {
  base::test::TestFuture<mojom::CreateContextResultPtr> create_context_future;
  webnn_provider_remote_->CreateWebNNContext(
      mojom::CreateContextOptions::New(
          device, mojom::CreateContextOptions::PowerPreference::kDefault),
      create_context_future.GetCallback());
  auto create_context_result = create_context_future.Take();
  if (create_context_result->is_success()) {
    mojo::Remote<mojom::WebNNContext> webnn_context_remote;
    webnn_context_remote.Bind(
        std::move(create_context_result->get_success()->context_remote));
    return CreateContextSuccess{
        std::move(webnn_context_remote),
        std::move(create_context_result->get_success()->context_handle)};
  } else {
    return base::unexpected(create_context_result->get_error()->code);
  }
}

base::expected<CreateTensorSuccess, webnn::mojom::Error::Code>
CreateWebNNTensor(mojo::Remote<mojom::WebNNContext>& webnn_context_remote,
                  mojom::TensorInfoPtr tensor_info) {
  base::test::TestFuture<mojom::CreateTensorResultPtr> create_tensor_future;
  webnn_context_remote->CreateTensor(std::move(tensor_info),
                                     create_tensor_future.GetCallback());
  mojom::CreateTensorResultPtr create_tensor_result =
      create_tensor_future.Take();
  if (create_tensor_result->is_success()) {
    mojo::AssociatedRemote<mojom::WebNNTensor> webnn_tensor_remote;
    webnn_tensor_remote.Bind(
        std::move(create_tensor_result->get_success()->tensor_remote));
    return CreateTensorSuccess{
        std::move(webnn_tensor_remote),
        std::move(create_tensor_result->get_success()->tensor_handle)};
  } else {
    return base::unexpected(create_tensor_result->get_error()->code);
  }
}

bool IsBufferDataEqual(const mojo_base::BigBuffer& a,
                       const mojo_base::BigBuffer& b) {
  return base::span(a) == base::span(b);
}

// TODO(crbug.com/595273372): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_CreateTensorImplTest DISABLED_CreateTensorImplTest
#else
#define MAYBE_CreateTensorImplTest CreateTensorImplTest
#endif
TEST_F(WebNNTensorImplBackendTest, MAYBE_CreateTensorImplTest) {
  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext();
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote =
        std::move(context_result.value().webnn_context_remote);
  }

  ASSERT_TRUE(webnn_context_remote.is_bound());

  EXPECT_TRUE(CreateWebNNTensor(webnn_context_remote,
                                mojom::TensorInfo::New(
                                    OperandDescriptor::UnsafeCreateForTesting(
                                        OperandDataType::kFloat32,
                                        std::array<uint32_t, 2>{3, 4}),
                                    MLTensorUsage()))
                  .has_value());

  webnn_context_remote.FlushForTesting();
  EXPECT_FALSE(bad_message_helper.GetLastBadMessage().has_value());
}

// A freshly created tensor must read back as zeros, so a renderer cannot
// observe whatever the allocation previously held. Reading a tensor requires
// read usage, which keeps it in mappable memory, so this covers clearing a
// mapped tensor. `NewGraphInputTensorIsZeroInitialized` covers the tensors
// that may be placed in device-only memory.
// TODO(crbug.com/595273372): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_NewTensorIsZeroInitializedTest \
  DISABLED_NewTensorIsZeroInitializedTest
#else
#define MAYBE_NewTensorIsZeroInitializedTest NewTensorIsZeroInitializedTest
#endif
TEST_F(WebNNTensorImplBackendTest, MAYBE_NewTensorIsZeroInitializedTest) {
  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext();
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote =
        std::move(context_result.value().webnn_context_remote);
  }

  ASSERT_TRUE(webnn_context_remote.is_bound());

  for (uint32_t size : {uint32_t{1}, uint32_t{4 * 1024 * 1024},
                        uint32_t{9 * 1024 * 1024 + 7}}) {
    SCOPED_TRACE(size);

    base::expected<CreateTensorSuccess, webnn::mojom::Error::Code>
        tensor_result = CreateWebNNTensor(
            webnn_context_remote,
            mojom::TensorInfo::New(
                OperandDescriptor::UnsafeCreateForTesting(
                    OperandDataType::kUint8, std::array<uint32_t, 1>{size}),
                MLTensorUsage{MLTensorUsageFlags::kRead}));
    ASSERT_TRUE(tensor_result.has_value());

    mojo::AssociatedRemote<mojom::WebNNTensor> webnn_tensor_remote =
        std::move(tensor_result.value().webnn_tensor_remote);
    ASSERT_TRUE(webnn_tensor_remote.is_bound());

    base::test::TestFuture<mojom::ReadTensorResultPtr> future;
    webnn_tensor_remote->ReadTensor(future.GetCallback());
    mojom::ReadTensorResultPtr result = future.Take();
    ASSERT_FALSE(result->is_error());

    const mojo_base::BigBuffer buffer = std::move(result->get_buffer());
    ASSERT_EQ(buffer.size(), size);
    EXPECT_TRUE(std::ranges::all_of(base::span(buffer),
                                    [](uint8_t byte) { return byte == 0; }));
  }

  webnn_context_remote.FlushForTesting();
  EXPECT_FALSE(bad_message_helper.GetLastBadMessage().has_value());
}

// Creating two or more WebNNTensor(s) with separate tokens should always
// succeed.
// TODO(crbug.com/595273372): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_CreateTensorImplManyTest DISABLED_CreateTensorImplManyTest
#else
#define MAYBE_CreateTensorImplManyTest CreateTensorImplManyTest
#endif
TEST_F(WebNNTensorImplBackendTest, MAYBE_CreateTensorImplManyTest) {
  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext();
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote =
        std::move(context_result.value().webnn_context_remote);
  }

  const auto tensor_info = mojom::TensorInfo::New(
      OperandDescriptor::UnsafeCreateForTesting(OperandDataType::kInt32,
                                                std::array<uint32_t, 2>{4, 3}),
      MLTensorUsage());

  EXPECT_TRUE(CreateWebNNTensor(webnn_context_remote, tensor_info->Clone())
                  .has_value());

  EXPECT_TRUE(CreateWebNNTensor(webnn_context_remote, tensor_info->Clone())
                  .has_value());

  webnn_context_remote.FlushForTesting();
  EXPECT_FALSE(bad_message_helper.GetLastBadMessage().has_value());
}

// Test creating a WebNNTensor larger than tensor byte length limit.
// TODO(crbug.com/595273372): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_CreateTooLargeTensorTest DISABLED_CreateTooLargeTensorTest
#else
#define MAYBE_CreateTooLargeTensorTest CreateTooLargeTensorTest
#endif
TEST_F(WebNNTensorImplBackendTest, MAYBE_CreateTooLargeTensorTest) {
// Use a large shape that the element count is within int32_t, and
// byte size within size_t but exceed tensor byte length limits.
#if defined(ARCH_CPU_64_BITS)
  const std::array<uint32_t, 1> large_shape{
      std::numeric_limits<uint32_t>::max() / 4 + 1};
#else
  const std::array<uint32_t, 1> large_shape{
      static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) / 4 + 1};
#endif
  const OperandDataType data_type = OperandDataType::kInt32;

  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext();
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote =
        std::move(context_result.value().webnn_context_remote);
  }

  // The callback will not be called when the tensor is invalid.
  mojom::WebNNContext::CreateTensorCallback create_tensor_callback =
      base::BindOnce([](mojom::CreateTensorResultPtr create_tensor_result) {});
  webnn_context_remote->CreateTensor(
      mojom::TensorInfo::New(
          OperandDescriptor::UnsafeCreateForTesting(data_type, large_shape),
          MLTensorUsage{MLTensorUsageFlags::kWrite}),
      std::move(create_tensor_callback));

  webnn_context_remote.FlushForTesting();
  EXPECT_EQ(bad_message_helper.GetLastBadMessage(), kBadMessageInvalidTensor);
}

// TODO(https://crbug.com/40278771): Test the tensor gets destroyed.

// TODO(crbug.com/595273372): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_WriteTensorImplTest DISABLED_WriteTensorImplTest
#else
#define MAYBE_WriteTensorImplTest WriteTensorImplTest
#endif
TEST_F(WebNNTensorImplBackendTest, MAYBE_WriteTensorImplTest) {
  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext();
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote =
        std::move(context_result.value().webnn_context_remote);
  }

  mojo::AssociatedRemote<mojom::WebNNTensor> webnn_tensor_remote;
  base::expected<CreateTensorSuccess, webnn::mojom::Error::Code> tensor_result =
      CreateWebNNTensor(
          webnn_context_remote,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kUint8, std::array<uint32_t, 2>{2, 2}),
              MLTensorUsage{MLTensorUsageFlags::kWrite,
                            MLTensorUsageFlags::kRead}));
  if (tensor_result.has_value()) {
    webnn_tensor_remote = std::move(tensor_result.value().webnn_tensor_remote);
  }

  EXPECT_TRUE(webnn_tensor_remote.is_bound());

  const std::array<const uint8_t, 4> input_data{0xAA, 0xAA, 0xAA, 0xAA};
  webnn_tensor_remote->WriteTensor(mojo_base::BigBuffer(input_data));

  webnn_context_remote.FlushForTesting();
  EXPECT_FALSE(bad_message_helper.GetLastBadMessage().has_value());

  base::test::TestFuture<mojom::ReadTensorResultPtr> future;
  webnn_tensor_remote->ReadTensor(future.GetCallback());
  mojom::ReadTensorResultPtr result = future.Take();
  ASSERT_FALSE(result->is_error());
  EXPECT_TRUE(IsBufferDataEqual(mojo_base::BigBuffer(input_data),
                                std::move(result->get_buffer())));
}

// Test writing to a WebNNTensor smaller than the data being written fails.
// TODO(crbug.com/595273372): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_WriteTensorImplTooLargeTest DISABLED_WriteTensorImplTooLargeTest
#else
#define MAYBE_WriteTensorImplTooLargeTest WriteTensorImplTooLargeTest
#endif
TEST_F(WebNNTensorImplBackendTest, MAYBE_WriteTensorImplTooLargeTest) {
  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext();
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote =
        std::move(context_result.value().webnn_context_remote);
  }

  mojo::AssociatedRemote<mojom::WebNNTensor> webnn_tensor_remote;
  base::expected<CreateTensorSuccess, webnn::mojom::Error::Code> tensor_result =
      CreateWebNNTensor(
          webnn_context_remote,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kUint8, std::array<uint32_t, 2>{2, 2}),
              MLTensorUsage{MLTensorUsageFlags::kWrite}));
  if (tensor_result.has_value()) {
    webnn_tensor_remote = std::move(tensor_result.value().webnn_tensor_remote);
  }

  EXPECT_TRUE(webnn_tensor_remote.is_bound());

  webnn_tensor_remote->WriteTensor(mojo_base::BigBuffer(
      std::array<const uint8_t, 5>({0xBB, 0xBB, 0xBB, 0xBB, 0xBB})));

  webnn_context_remote.FlushForTesting();
  EXPECT_EQ(bad_message_helper.GetLastBadMessage(), kBadMessageInvalidTensor);
}

// Creating two or more WebNNContexts(s) with separate tokens should always
// succeed.
// TODO(crbug.com/595273372): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_CreateContextImplManyTest DISABLED_CreateContextImplManyTest
#else
#define MAYBE_CreateContextImplManyTest CreateContextImplManyTest
#endif
TEST_F(WebNNTensorImplBackendTest, MAYBE_CreateContextImplManyTest) {
  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote_1;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_1_result = CreateWebNNContext();
  if (!context_1_result.has_value() &&
      context_1_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote_1 =
        std::move(context_1_result.value().webnn_context_remote);
  }

  EXPECT_TRUE(webnn_context_remote_1.is_bound());

  mojo::Remote<mojom::WebNNContext> webnn_context_remote_2;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_2_result = CreateWebNNContext();
  if (!context_2_result.has_value() &&
      context_2_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote_2 =
        std::move(context_2_result.value().webnn_context_remote);
  }

  EXPECT_TRUE(webnn_context_remote_2.is_bound());

  webnn_provider_remote_.FlushForTesting();
  EXPECT_FALSE(bad_message_helper.GetLastBadMessage().has_value());
}

class WebNNTensorImplBackendSyncPointGraphValidationDisabledTest
    : public WebNNTensorImplBackendTest {
 public:
  WebNNTensorImplBackendSyncPointGraphValidationDisabledTest()
      : WebNNTensorImplBackendTest({features::kSyncPointGraphValidation}) {}
};

// Test that ExportTensor() is rejected when SyncPointGraphValidation is
// disabled.
// TODO(crbug.com/595273593): Re-enable once COM/WinRT MTA teardown race on
// Windows 11 24H2+ (WinAppRuntime / WinML EP rollout) is fixed.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ExportTensorAsyncRejected DISABLED_ExportTensorAsyncRejected
#else
#define MAYBE_ExportTensorAsyncRejected ExportTensorAsyncRejected
#endif
TEST_F(WebNNTensorImplBackendSyncPointGraphValidationDisabledTest,
       MAYBE_ExportTensorAsyncRejected) {
  ASSERT_FALSE(features::IsSyncPointGraphValidationEnabled());

  BadMessageTestHelper bad_message_helper;

  mojo::Remote<mojom::WebNNContext> webnn_context_remote;
  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext();
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  } else {
    webnn_context_remote =
        std::move(context_result.value().webnn_context_remote);
  }

  mojo::AssociatedRemote<mojom::WebNNTensor> webnn_tensor_remote;
  base::expected<CreateTensorSuccess, webnn::mojom::Error::Code> tensor_result =
      CreateWebNNTensor(
          webnn_context_remote,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kUint8, std::array<uint32_t, 2>{2, 2}),
              MLTensorUsage{MLTensorUsageFlags::kWebGpuInterop}));
  if (tensor_result.has_value()) {
    webnn_tensor_remote = std::move(tensor_result.value().webnn_tensor_remote);
  }

  ASSERT_TRUE(webnn_tensor_remote.is_bound());

  // Simulate a compromised renderer calling the async entrypoint directly. With
  // the feature disabled, the service must report a bad message and drop the
  // call rather than scheduling the export.
  webnn_tensor_remote->ExportTensor(/*flow_id=*/0u, /*release_count=*/1u);

  webnn_context_remote.FlushForTesting();
  EXPECT_EQ(bad_message_helper.GetLastBadMessage(),
            kBadMessageAsyncExportNotSupported);
}

#if BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)
class WebNNTensorImplBackendInRendererTest : public WebNNTensorImplBackendTest {
 public:
  WebNNTensorImplBackendInRendererTest()
      : WebNNTensorImplBackendTest(
#if BUILDFLAG(IS_WIN)
            // Disable the GPU-process ONNX Runtime backend on Windows so
            // context creation falls back to the in-renderer LiteRT backend
            // that registers `InRendererTensorHandle`.
            {webnn::mojom::features::kWebNNOnnxRuntime}
#endif  // BUILDFLAG(IS_WIN)
        ) {
  }
};

// Verifies that when two `InRendererTensorHandle::BeginReadTensor` calls are
// issued before a `WriteTensor`, completing the first read and allowing the
// subsequent write to replace the tensor's underlying buffer does not
// invalidate or overwrite the second in-flight read's buffer span before its
// `read_complete` closure is run.
TEST_F(WebNNTensorImplBackendInRendererTest,
       InRendererConcurrentReadsAndWriteTest) {
  BadMessageTestHelper bad_message_helper;

  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext(mojom::Device::kCpu);
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  }
  ASSERT_TRUE(context_result.has_value());
  mojo::Remote<mojom::WebNNContext> webnn_context_remote =
      std::move(context_result.value().webnn_context_remote);
  ASSERT_TRUE(webnn_context_remote.is_bound());

  base::expected<CreateTensorSuccess, webnn::mojom::Error::Code> tensor_result =
      CreateWebNNTensor(
          webnn_context_remote,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kUint8, std::array<uint32_t, 2>{2, 2}),
              MLTensorUsage{MLTensorUsageFlags::kWrite,
                            MLTensorUsageFlags::kRead}));
  ASSERT_TRUE(tensor_result.has_value());

  scoped_refptr<InRendererTensorHandle> handle =
      InRendererTensorRegistry::Get(tensor_result->webnn_tensor_handle);
  ASSERT_TRUE(handle);

  const std::array<const uint8_t, 4> initial_data{0x11, 0x11, 0x11, 0x11};
  const std::array<const uint8_t, 4> updated_data{0x22, 0x22, 0x22, 0x22};
  handle->WriteTensor(initial_data);

  base::test::TestFuture<base::span<const uint8_t>, base::OnceClosure>
      read1_future;
  base::test::TestFuture<base::span<const uint8_t>, base::OnceClosure>
      read2_future;
  handle->BeginReadTensor(read1_future.GetSequenceBoundCallback());
  handle->BeginReadTensor(read2_future.GetSequenceBoundCallback());
  handle->WriteTensor(updated_data);

  auto [read1_span, read1_complete] = read1_future.Take();
  EXPECT_EQ(read1_span, base::span(initial_data));
  std::move(read1_complete).Run();

  auto [read2_span, read2_complete] = read2_future.Take();

  // Wait for a third read after `WriteTensor(updated_data)` to confirm the
  // tensor's underlying buffer has already been replaced while `read2_span` is
  // still held prior to running `read2_complete`.
  base::test::TestFuture<base::span<const uint8_t>, base::OnceClosure>
      read3_future;
  handle->BeginReadTensor(read3_future.GetSequenceBoundCallback());
  auto [read3_span, read3_complete] = read3_future.Take();
  EXPECT_EQ(read3_span, base::span(updated_data));
  std::move(read3_complete).Run();

  // `read2_span` must remain valid and still observe `initial_data` until
  // `read2_complete` is run.
  EXPECT_EQ(read2_span, base::span(initial_data));
  std::move(read2_complete).Run();

  webnn_context_remote.FlushForTesting();
  EXPECT_FALSE(bad_message_helper.GetLastBadMessage().has_value());
}

// Verifies that on a GPU context, where an in-renderer tensor is a WebGPU
// buffer, each read observes the tensor as of its `BeginReadTensor` call:
// write(A), read1, read2, write(B), read3 returns A, A, B even though write(B)
// is issued while the readbacks of read1 and read2 are still in flight.
TEST_F(WebNNTensorImplBackendInRendererTest,
       InRendererGpuReadsObserveContentAtReadTimeTest) {
  BadMessageTestHelper bad_message_helper;

  base::expected<CreateContextSuccess, webnn::mojom::Error::Code>
      context_result = CreateWebNNContext(mojom::Device::kGpu);
  if (!context_result.has_value() &&
      context_result.error() == mojom::Error::Code::kNotSupportedError) {
    GTEST_SKIP() << "WebNN not supported on this platform.";
  }
  ASSERT_TRUE(context_result.has_value());
  mojo::Remote<mojom::WebNNContext> webnn_context_remote =
      std::move(context_result.value().webnn_context_remote);
  ASSERT_TRUE(webnn_context_remote.is_bound());

  base::expected<CreateTensorSuccess, webnn::mojom::Error::Code> tensor_result =
      CreateWebNNTensor(
          webnn_context_remote,
          mojom::TensorInfo::New(
              OperandDescriptor::UnsafeCreateForTesting(
                  OperandDataType::kInt32, std::array<uint32_t, 2>{2, 2}),
              MLTensorUsage{MLTensorUsageFlags::kWrite,
                            MLTensorUsageFlags::kRead}));
  ASSERT_TRUE(tensor_result.has_value());

  scoped_refptr<InRendererTensorHandle> handle =
      InRendererTensorRegistry::Get(tensor_result->webnn_tensor_handle);
  ASSERT_TRUE(handle);

  const std::array<const int32_t, 4> data_a{1, 2, 3, 4};
  const std::array<const int32_t, 4> data_b{5, 6, 7, 8};

  base::test::TestFuture<base::span<const uint8_t>, base::OnceClosure>
      read1_future;
  base::test::TestFuture<base::span<const uint8_t>, base::OnceClosure>
      read2_future;
  base::test::TestFuture<base::span<const uint8_t>, base::OnceClosure>
      read3_future;
  handle->WriteTensor(base::as_byte_span(data_a));
  handle->BeginReadTensor(read1_future.GetSequenceBoundCallback());
  handle->BeginReadTensor(read2_future.GetSequenceBoundCallback());
  handle->WriteTensor(base::as_byte_span(data_b));
  handle->BeginReadTensor(read3_future.GetSequenceBoundCallback());

  auto [read1_span, read1_complete] = read1_future.Take();
  EXPECT_EQ(read1_span, base::as_byte_span(data_a));
  std::move(read1_complete).Run();

  auto [read2_span, read2_complete] = read2_future.Take();
  EXPECT_EQ(read2_span, base::as_byte_span(data_a));
  std::move(read2_complete).Run();

  auto [read3_span, read3_complete] = read3_future.Take();
  EXPECT_EQ(read3_span, base::as_byte_span(data_b));
  std::move(read3_complete).Run();

  webnn_context_remote.FlushForTesting();
  EXPECT_FALSE(bad_message_helper.GetLastBadMessage().has_value());
}
#endif  // BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)

}  // namespace

}  // namespace webnn::test
