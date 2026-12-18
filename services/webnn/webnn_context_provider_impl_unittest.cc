// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/webnn_context_provider_impl.h"

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/webnn/buildflags.h"
#include "services/webnn/public/mojom/features.mojom-features.h"
#include "services/webnn/public/mojom/webnn_context.mojom.h"
#include "services/webnn/public/mojom/webnn_context_provider.mojom.h"
#include "services/webnn/public/mojom/webnn_error.mojom.h"
#include "services/webnn/webnn_test_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_MAC)
#include <optional>
#include <string_view>
#include <vector>

#include "base/mac/mac_util.h"
#include "services/webnn/public/mojom/webnn_device.mojom.h"
#endif  // BUILDFLAG(IS_MAC)

namespace webnn {

#if !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC) && \
    !BUILDFLAG(WEBNN_USE_TFLITE) && !BUILDFLAG(WEBNN_USE_LITERT)

// `WebNNContextProviderImplTest` only focuses on the non-supported platforms.
// For supported platforms, it should be tested by the backend specific test
// cases.
//
// For platforms using LiteRT, `litert::ContextImplLiteRt` is always available.
class WebNNContextProviderImplTest : public testing::Test {
 public:
  WebNNContextProviderImplTest(const WebNNContextProviderImplTest&) = delete;
  WebNNContextProviderImplTest& operator=(const WebNNContextProviderImplTest&) =
      delete;

  test::WebNNTestEnvironment& test_environment() {
    return webnn_test_environment_;
  }

 protected:
  WebNNContextProviderImplTest()
      : scoped_feature_list_(
            webnn::mojom::features::kWebMachineLearningNeuralNetwork) {}
  ~WebNNContextProviderImplTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  test::WebNNTestEnvironment webnn_test_environment_;
};

TEST_F(WebNNContextProviderImplTest, NotSupported) {
  mojo::Remote<mojom::WebNNContextProvider> provider_remote;

  test_environment().BindWebNNContextProvider(
      provider_remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<mojom::CreateContextResultPtr> future;
  provider_remote->CreateWebNNContext(mojom::CreateContextOptions::New(),
                                      future.GetCallback());
  mojom::CreateContextResultPtr result = future.Take();
  ASSERT_TRUE(result->is_error());
  const mojom::ErrorPtr& create_context_error = result->get_error();
  EXPECT_EQ(create_context_error->code, mojom::Error::Code::kNotSupportedError);
  EXPECT_EQ(create_context_error->message,
            "WebNN is not supported on this platform.");
}

#endif

#if BUILDFLAG(IS_MAC)

class WebNNContextProviderImplMacTest : public testing::Test {
 public:
  WebNNContextProviderImplMacTest()
      : scoped_feature_list_(
            mojom::features::kWebMachineLearningNeuralNetwork) {}
  ~WebNNContextProviderImplMacTest() override = default;

  WebNNContextProviderImplMacTest(const WebNNContextProviderImplMacTest&) =
      delete;
  WebNNContextProviderImplMacTest& operator=(
      const WebNNContextProviderImplMacTest&) = delete;

 protected:
  void SetUp() override {
    if (base::mac::MacOSVersion() < 14'04'00 ||
        base::mac::GetCPUType() != base::mac::CPUType::kArm) {
      GTEST_SKIP() << "Core ML backend requires macOS 14.4+ on Apple Silicon.";
    }
    webnn_test_environment_.emplace();
  }

  void TearDown() override {
    if (webnn_test_environment_) {
      webnn_test_environment_->TearDown();
    }
  }

  void CreateContextAndExpectGpuProcessBackends(
      bool is_incognito,
      bool are_third_party_cookies_blocked,
      mojom::Device device,
      const std::vector<std::string_view>& expected_gpu_process_backends) {
    mojo::Remote<mojom::WebNNContextProvider> provider_remote;
    webnn_test_environment_->BindWebNNContextProvider(
        provider_remote.BindNewPipeAndPassReceiver(), is_incognito,
        are_third_party_cookies_blocked);

    base::test::TestFuture<mojom::CreateContextResultPtr> future;
    provider_remote->CreateWebNNContext(
        mojom::CreateContextOptions::New(
            device, mojom::CreateContextOptions::PowerPreference::kDefault),
        future.GetCallback());
    mojom::CreateContextResultPtr result = future.Take();
    ASSERT_TRUE(result->is_success()) << result->get_error()->message;
    EXPECT_EQ(webnn_test_environment_->GetContextBackendNames(),
              expected_gpu_process_backends);
    if (expected_gpu_process_backends.empty()) {
      EXPECT_EQ(result->get_success()->command_buffer_id, 0u);
      EXPECT_FALSE(result->get_success()->compiler_context_remote.is_valid());
    }

    result.reset();
    webnn_test_environment_->WaitForAllContextsToBeDestroyed();
    provider_remote.reset();
    webnn_test_environment_->TearDown();
  }

  test::WebNNTestEnvironment& test_environment() {
    return *webnn_test_environment_;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<test::WebNNTestEnvironment> webnn_test_environment_;
};

TEST_F(WebNNContextProviderImplMacTest, CoreMLUsedByDefaultForGpuAndNpu) {
  CreateContextAndExpectGpuProcessBackends(
      /*is_incognito=*/false, /*are_third_party_cookies_blocked=*/false,
      mojom::Device::kGpu, {"CoreML"});
  CreateContextAndExpectGpuProcessBackends(
      /*is_incognito=*/false, /*are_third_party_cookies_blocked=*/false,
      mojom::Device::kNpu, {"CoreML"});
}

#if BUILDFLAG(WEBNN_USE_LITERT)
TEST_F(WebNNContextProviderImplMacTest, CpuFallsBackToInProcessLiteRt) {
  // Verify the GPU-process provider explicitly returns `kFallbackToInProcess`
  // for `kCpu` so CPU inference runs in the sandboxed renderer via LiteRT
  // instead of Core ML.
  {
    mojo::Remote<mojom::WebNNContextProvider> gpu_provider_remote;
    test_environment().BindGpuProcessWebNNContextProvider(
        gpu_provider_remote.BindNewPipeAndPassReceiver(),
        /*is_incognito=*/false, /*are_third_party_cookies_blocked=*/false);

    base::test::TestFuture<mojom::CreateContextResultPtr> future;
    gpu_provider_remote->CreateWebNNContext(
        mojom::CreateContextOptions::New(
            mojom::Device::kCpu,
            mojom::CreateContextOptions::PowerPreference::kDefault),
        future.GetCallback());
    mojom::CreateContextResultPtr result = future.Take();
    ASSERT_TRUE(result->is_error());
    EXPECT_EQ(result->get_error()->code,
              mojom::Error::Code::kFallbackToInProcess);
    EXPECT_TRUE(test_environment().GetContextBackendNames().empty());

    gpu_provider_remote.reset();
    test_environment().TearDown();
  }

  // Verify the full fallback path succeeds in-renderer without creating any
  // GPU-process Core ML context.
  CreateContextAndExpectGpuProcessBackends(
      /*is_incognito=*/false, /*are_third_party_cookies_blocked=*/false,
      mojom::Device::kCpu, /*expected_gpu_process_backends=*/{});
}

TEST_F(WebNNContextProviderImplMacTest,
       FallsBackToLiteRtWhenThirdPartyCookiesBlocked) {
  // With `kWebNNLiteRTGpuInRenderer` enabled by default, skipping Core ML
  // routes GPU, CPU, and NPU requests to the in-renderer LiteRT provider
  // rather than creating a GPU-process context in `WebNNContextProviderImpl`.
  CreateContextAndExpectGpuProcessBackends(
      /*is_incognito=*/false, /*are_third_party_cookies_blocked=*/true,
      mojom::Device::kGpu, /*expected_gpu_process_backends=*/{});
  CreateContextAndExpectGpuProcessBackends(
      /*is_incognito=*/true, /*are_third_party_cookies_blocked=*/false,
      mojom::Device::kGpu, /*expected_gpu_process_backends=*/{});
  CreateContextAndExpectGpuProcessBackends(
      /*is_incognito=*/false, /*are_third_party_cookies_blocked=*/true,
      mojom::Device::kCpu, /*expected_gpu_process_backends=*/{});
  CreateContextAndExpectGpuProcessBackends(
      /*is_incognito=*/false, /*are_third_party_cookies_blocked=*/true,
      mojom::Device::kNpu, /*expected_gpu_process_backends=*/{});
}
#endif  // BUILDFLAG(WEBNN_USE_LITERT)

#endif  // BUILDFLAG(IS_MAC)

}  // namespace webnn
