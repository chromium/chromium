// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/corp_service_client.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "net/http/http_request_headers.h"
#include "remoting/base/fake_oauth_token_getter.h"
#include "remoting/base/oauth_token_getter.h"
#include "remoting/base/oauth_token_info.h"
#include "remoting/proto/network_traversal_service.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

TEST(CorpServiceClientTest, GenerateIceConfigUsesProvidedOAuthTokenGetter) {
  base::test::SingleThreadTaskEnvironment task_environment;
  network::TestURLLoaderFactory test_url_loader_factory;
  CorpServiceClient client(
      test_url_loader_factory.GetSafeWeakWrapper(),
      std::make_unique<FakeOAuthTokenGetter>(
          OAuthTokenGetter::SUCCESS,
          OAuthTokenInfo("fake_access_token", "fake_robot@example.com")));

  client.GenerateIceConfig(base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return test_url_loader_factory.NumPending() == 1; }));

  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      test_url_loader_factory.GetPendingRequest(0);
  ASSERT_NE(pending_request, nullptr);
  EXPECT_EQ(pending_request->request.method,
            net::HttpRequestHeaders::kGetMethod);
  EXPECT_EQ(pending_request->request.headers.GetHeader(
                net::HttpRequestHeaders::kAuthorization),
            std::optional<std::string>("Bearer fake_access_token"));
}

TEST(CorpServiceClientTest, RejectsNullOAuthTokenGetter) {
  base::test::SingleThreadTaskEnvironment task_environment;
  network::TestURLLoaderFactory test_url_loader_factory;
  EXPECT_CHECK_DEATH(
      CorpServiceClient(test_url_loader_factory.GetSafeWeakWrapper(), nullptr));
}

}  // namespace
}  // namespace remoting
