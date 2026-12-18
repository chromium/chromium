// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/corp_session_authz_service_client_factory.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "net/http/http_request_headers.h"
#include "remoting/base/authentication_method.h"
#include "remoting/base/buildflags.h"
#include "remoting/base/fake_oauth_token_getter.h"
#include "remoting/base/oauth_token_getter.h"
#include "remoting/base/oauth_token_info.h"
#include "remoting/base/session_authz_service_client.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(REMOTING_INTERNAL)
#include "base/strings/strcat.h"
#include "remoting/base/internal_headers.h"
#endif

namespace remoting {
namespace {

using testing::_;
#if BUILDFLAG(REMOTING_INTERNAL)
using testing::EndsWith;
#endif

constexpr char kFakeAccessToken[] = "fake_access_token";
constexpr char kFakeUserEmail[] = "fake_robot@example.com";

TEST(CorpSessionAuthzServiceClientFactoryTest,
     CreatesClientUsingProvidedTokenGetterForRemoteAccess) {
  base::test::TaskEnvironment task_environment;
  network::TestURLLoaderFactory test_url_loader_factory;
  FakeOAuthTokenGetter token_getter(
      OAuthTokenGetter::SUCCESS,
      OAuthTokenInfo(kFakeAccessToken, kFakeUserEmail));

  auto factory = base::MakeRefCounted<CorpSessionAuthzServiceClientFactory>(
      test_url_loader_factory.GetSafeWeakWrapper(), token_getter.GetWeakPtr());
  EXPECT_EQ(factory->method(),
            AuthenticationMethod::CORP_SESSION_AUTHZ_SPAKE2_CURVE25519);

  std::unique_ptr<SessionAuthzServiceClient> client = factory->Create();
  ASSERT_NE(client, nullptr);

  client->GenerateHostToken(base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return test_url_loader_factory.NumPending() == 1; }));

  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      test_url_loader_factory.GetPendingRequest(0);
  ASSERT_NE(pending_request, nullptr);
  EXPECT_EQ(pending_request->request.headers.GetHeader(
                net::HttpRequestHeaders::kAuthorization),
            std::optional<std::string>("Bearer fake_access_token"));
#if BUILDFLAG(REMOTING_INTERNAL)
  EXPECT_THAT(
      pending_request->request.url.path(),
      EndsWith(base::StrCat({internal::GetRemoteAccessSessionAuthzPath(), ":",
                             internal::GetGenerateHostTokenRequestVerb()})));
#endif
}

TEST(CorpSessionAuthzServiceClientFactoryTest,
     DropsRequestsAfterTokenGetterDestroyed) {
  base::test::TaskEnvironment task_environment;
  network::TestURLLoaderFactory test_url_loader_factory;
  auto token_getter = std::make_unique<FakeOAuthTokenGetter>(
      OAuthTokenGetter::SUCCESS,
      OAuthTokenInfo(kFakeAccessToken, kFakeUserEmail));

  auto factory = base::MakeRefCounted<CorpSessionAuthzServiceClientFactory>(
      test_url_loader_factory.GetSafeWeakWrapper(), token_getter->GetWeakPtr());
  std::unique_ptr<SessionAuthzServiceClient> client = factory->Create();
  ASSERT_NE(client, nullptr);

  token_getter.reset();

  // OAuthTokenGetterProxy silently drops requests once its WeakPtr target is
  // destroyed, so neither the HTTP request nor the caller's callback runs.
  base::MockCallback<SessionAuthzServiceClient::GenerateHostTokenCallback>
      callback;
  EXPECT_CALL(callback, Run(_, _)).Times(0);
  client->GenerateHostToken(callback.Get());
  // Flush the main sequence so any unexpectedly posted proxy task would run.
  base::RunLoop run_loop;
  task_environment.GetMainThreadTaskRunner()->PostTask(FROM_HERE,
                                                       run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(test_url_loader_factory.NumPending(), 0);
}

}  // namespace
}  // namespace remoting
