// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/gca_service_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/version_info/channel.h"
#include "chrome/browser/devtools/devtools_dispatch_http_request_params.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/url_loader_interceptor.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

// Bypasses AidaClient availability checks so tests can exercise BaseURL()
// through Request() on both branded and non-branded builds.
class TestGcaServiceHandler : public GcaServiceHandler {
 public:
  explicit TestGcaServiceHandler(version_info::Channel channel)
      : GcaServiceHandler(channel) {}
  ~TestGcaServiceHandler() override = default;

 private:
  void CanMakeRequest(
      Profile* profile,
      base::OnceCallback<void(bool success)> callback) override {
    std::move(callback).Run(true);
  }
};

enum class FeatureConfig {
  kDisabled,
  kEnabledWithoutStagingParam,
  kEnabledWithStagingTrue,
};

struct BaseUrlTestCase {
  const char* name;
  FeatureConfig config;
  version_info::Channel channel;
  const char* expected_url;
};

base::test::ScopedFeatureList CreateFeatureList(FeatureConfig config) {
  base::test::ScopedFeatureList feature_list;
  switch (config) {
    case FeatureConfig::kDisabled:
      feature_list.InitAndDisableFeature(features::kDevToolsUseGcaApi);
      break;
    case FeatureConfig::kEnabledWithoutStagingParam:
      feature_list.InitAndEnableFeature(features::kDevToolsUseGcaApi);
      break;
    case FeatureConfig::kEnabledWithStagingTrue:
      feature_list.InitAndEnableFeatureWithParameters(
          features::kDevToolsUseGcaApi, {{"use_staging", "true"}});
      break;
  }
  return feature_list;
}

class GcaServiceHandlerTest : public testing::TestWithParam<BaseUrlTestCase> {
 protected:
  GcaServiceHandlerTest()
      : feature_list_(CreateFeatureList(GetParam().config)) {}

  void SetUp() override {
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_test_env_adaptor_->identity_test_env()
        ->MakePrimaryAccountAvailable("test@google.com",
                                      signin::ConsentLevel::kSignin);
  }

  GURL SendRequestAndCaptureUrl(std::string_view path) {
    GURL captured_url;
    content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&captured_url](
            content::URLLoaderInterceptor::RequestParams* request_params) {
          captured_url = request_params->url_request.url;
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/plain\n\n", "OK",
              request_params->client.get());
          return true;
        }));
    base::test::TestFuture<std::unique_ptr<DevToolsHttpServiceHandler::Result>>
        result_future;
    TestGcaServiceHandler handler(GetParam().channel);

    DevToolsDispatchHttpRequestParams params;
    params.service = "gcaService";
    params.path = std::string(path);
    params.method = "POST";

    handler.Request(profile_.get(), params, std::nullopt,
                    result_future.GetCallback());

    identity_test_env_adaptor_->identity_test_env()
        ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
            "test_token", base::Time::Max());

    std::unique_ptr<DevToolsHttpServiceHandler::Result> result =
        result_future.Take();
    EXPECT_TRUE(result);
    if (result) {
      EXPECT_EQ(result->error,
                DevToolsHttpServiceHandler::Result::Error::kNone);
    }
    return captured_url;
  }

  // Must be initialized before task_environment_ to avoid TSAN races when
  // worker threads read feature flags.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

TEST_P(GcaServiceHandlerTest, ResolvesExpectedBaseUrl) {
  GURL url = SendRequestAndCaptureUrl("/v1beta:generateContent");
  EXPECT_EQ(url, GURL(GetParam().expected_url));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GcaServiceHandlerTest,
    testing::Values(
        BaseUrlTestCase{
            .name = "FeatureDisabled",
            .config = FeatureConfig::kDisabled,
            .channel = version_info::Channel::UNKNOWN,
            .expected_url =
                "https://aicode.googleapis.com/v1beta:generateContent",
        },
        BaseUrlTestCase{
            .name = "StagingParamOmitted",
            .config = FeatureConfig::kEnabledWithoutStagingParam,
            .channel = version_info::Channel::UNKNOWN,
            .expected_url =
                "https://aicode.googleapis.com/v1beta:generateContent",
        },
        BaseUrlTestCase{
            .name = "StagingParamEnabledOnUnknown",
            .config = FeatureConfig::kEnabledWithStagingTrue,
            .channel = version_info::Channel::UNKNOWN,
            .expected_url = "https://staging-aicode.sandbox.googleapis.com/"
                            "v1beta:generateContent",
        },
        BaseUrlTestCase{
            .name = "StagingParamEnabledOnCanary",
            .config = FeatureConfig::kEnabledWithStagingTrue,
            .channel = version_info::Channel::CANARY,
            .expected_url = "https://staging-aicode.sandbox.googleapis.com/"
                            "v1beta:generateContent",
        },
        BaseUrlTestCase{
            .name = "StagingParamEnabledOnDev",
            .config = FeatureConfig::kEnabledWithStagingTrue,
            .channel = version_info::Channel::DEV,
            .expected_url = "https://staging-aicode.sandbox.googleapis.com/"
                            "v1beta:generateContent",
        },
        BaseUrlTestCase{
            .name = "StagingParamBlockedOnBeta",
            .config = FeatureConfig::kEnabledWithStagingTrue,
            .channel = version_info::Channel::BETA,
            .expected_url =
                "https://aicode.googleapis.com/v1beta:generateContent",
        },
        BaseUrlTestCase{
            .name = "StagingParamBlockedOnStable",
            .config = FeatureConfig::kEnabledWithStagingTrue,
            .channel = version_info::Channel::STABLE,
            .expected_url =
                "https://aicode.googleapis.com/v1beta:generateContent",
        }),
    [](const testing::TestParamInfo<BaseUrlTestCase>& info) {
      return info.param.name;
    });

}  // namespace
