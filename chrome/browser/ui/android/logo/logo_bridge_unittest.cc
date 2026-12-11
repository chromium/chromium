// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/logo/logo_bridge.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

class LogoBridgeTest : public testing::Test {
 public:
  void SetUp() override {
    TestingProfile::Builder profile_builder;
    profile_builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    profile_ = profile_builder.Build();
    logo_bridge_ = std::make_unique<LogoBridge>(profile_.get());
  }

  void TearDown() override {
    logo_bridge_.reset();
    profile_.reset();
  }

 protected:
  using ImpressionCallback = LogoBridge::ImpressionCallback;

  void RecordImpression(std::string_view log_url, ImpressionCallback callback) {
    logo_bridge_->RecordImpressionInternal(log_url, std::move(callback));
  }

  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<LogoBridge> logo_bridge_;
};

TEST_F(LogoBridgeTest, RecordImpressionParsesBothFieldsAndResolvesRelativeUrl) {
  constexpr char kLogUrl[] =
      "https://www.google.co.uk/async/ddllog?async=doodle:1,slot:27,type:1";
  base::test::TestFuture<std::optional<std::string>, std::optional<std::string>>
      result;

  RecordImpression(kLogUrl, result.GetCallback());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_EQ(
      network::mojom::CredentialsMode::kInclude,
      test_url_loader_factory_.GetPendingRequest(0)->request.credentials_mode);
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kLogUrl, R"json()]}'
  {
    "ddllog": {
      "target_url_params": "ved=0ahUKEwi123&ictx=3",
      "interaction_log_url": "gen_204?atyp=i&ved=0ahUKEwi123"
    }
  })json"));

  EXPECT_EQ(std::optional<std::string>("ved=0ahUKEwi123&ictx=3"),
            result.Get<0>());
  EXPECT_EQ(std::optional<std::string>(
                "https://www.google.co.uk/gen_204?atyp=i&ved=0ahUKEwi123"),
            result.Get<1>());
}

TEST_F(LogoBridgeTest, RecordImpressionHandlesHttpAndNetworkErrors) {
  constexpr char kHttpErrorUrl[] = "https://www.google.com/async/ddllog?case=1";
  base::test::TestFuture<std::optional<std::string>, std::optional<std::string>>
      http_error_result;

  RecordImpression(kHttpErrorUrl, http_error_result.GetCallback());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kHttpErrorUrl, R"()]}'{"ddllog":{"target_url_params":"ved=123"}})",
      net::HTTP_INTERNAL_SERVER_ERROR));

  EXPECT_EQ(std::nullopt, http_error_result.Get<0>());
  EXPECT_EQ(std::nullopt, http_error_result.Get<1>());

  constexpr char kNetErrorUrl[] = "https://www.google.com/async/ddllog?case=2";
  base::test::TestFuture<std::optional<std::string>, std::optional<std::string>>
      net_error_result;

  RecordImpression(kNetErrorUrl, net_error_result.GetCallback());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      GURL(kNetErrorUrl), network::URLLoaderCompletionStatus(net::ERR_FAILED),
      network::mojom::URLResponseHead::New(), ""));

  EXPECT_EQ(std::nullopt, net_error_result.Get<0>());
  EXPECT_EQ(std::nullopt, net_error_result.Get<1>());
}

TEST_F(LogoBridgeTest, RecordImpressionHandlesMalformedJson) {
  constexpr char kLogUrl[] = "https://www.google.com/async/ddllog?case=bad";
  base::test::TestFuture<std::optional<std::string>, std::optional<std::string>>
      result;

  RecordImpression(kLogUrl, result.GetCallback());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kLogUrl, "not valid ddllog payload"));

  EXPECT_EQ(std::nullopt, result.Get<0>());
  EXPECT_EQ(std::nullopt, result.Get<1>());
}

TEST_F(LogoBridgeTest, RecordImpressionIgnoresInvalidOrNonHttpsUrls) {
  base::MockCallback<ImpressionCallback> empty_url_callback;
  EXPECT_CALL(empty_url_callback, Run).Times(0);
  RecordImpression("", empty_url_callback.Get());

  base::MockCallback<ImpressionCallback> http_url_callback;
  EXPECT_CALL(http_url_callback, Run).Times(0);
  RecordImpression("http://www.google.com/async/ddllog?case=http",
                   http_url_callback.Get());

  base::MockCallback<ImpressionCallback> non_http_callback;
  EXPECT_CALL(non_http_callback, Run).Times(0);
  RecordImpression("javascript:alert(1)", non_http_callback.Get());

  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

TEST_F(LogoBridgeTest, RecordImpressionSkipsCallbackAfterDestroy) {
  constexpr char kLogUrl[] = "https://www.google.com/async/ddllog?case=destroy";
  base::MockCallback<ImpressionCallback> callback;
  EXPECT_CALL(callback, Run).Times(0);

  RecordImpression(kLogUrl, callback.Get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  // Destroying `LogoBridge` lets the ping finish without invoking the callback.
  logo_bridge_.reset();
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kLogUrl, R"()]}'{"ddllog":{"target_url_params":"ved=123"}})"));
}
