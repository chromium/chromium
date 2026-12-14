// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_tab_context/http_rpc_based_ephemeral_key_fetcher.h"

#include <memory>
#include <string>
#include <utility>

#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_tab_context/proto/ephemeral_key_service.pb.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/tink/src/tink/aead.h"
#include "third_party/tink/src/tink/aead/aead_key_templates.h"
#include "third_party/tink/src/tink/aead/config_2026.h"
#include "third_party/tink/src/tink/aead/key_gen_config_2026.h"
#include "third_party/tink/src/tink/insecure_secret_key_access.h"
#include "third_party/tink/src/tink/keyset_handle.h"
#include "third_party/tink/src/tink/proto_keyset_format.h"
#include "third_party/tink/src/tink/secret_data.h"

namespace sync_tab_context {
namespace {

using ::testing::NotNull;

const char kTestServerUrl[] = "https://example.com/generate_key";

std::string CreateSerializedTinkAeadKeyset() {
  std::unique_ptr<crypto::tink::KeysetHandle> keyset_handle =
      crypto::tink::KeysetHandle::GenerateNew(
          crypto::tink::AeadKeyTemplates::Aes256GcmNoPrefix(),
          crypto::tink::KeyGenConfigAead2026())
          .value();
  const crypto::tink::SecretData serialized =
      crypto::tink::SerializeKeysetToProtoKeysetFormat(
          *keyset_handle, crypto::tink::InsecureSecretKeyAccess::Get())
          .value();
  return std::string(serialized.AsStringView());
}

class HttpRpcBasedEphemeralKeyFetcherTest : public ::testing::Test {
 protected:
  HttpRpcBasedEphemeralKeyFetcherTest()
      : test_shared_loader_factory_(
            base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
                &test_url_loader_factory_)),
        fetcher_(identity_test_env_.identity_manager(),
                 GetUrlLoaderFactoryGetter(),
                 GURL(kTestServerUrl)) {
    primary_account_ = identity_test_env_.MakePrimaryAccountAvailable(
        "test@example.com", signin::ConsentLevel::kSignin);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);
  }

  // Returns a `UrlLoaderFactoryGetter` callback that returns
  // `test_shared_loader_factory_`.
  HttpRpcBasedEphemeralKeyFetcher::UrlLoaderFactoryGetter
  GetUrlLoaderFactoryGetter() const {
    return base::BindRepeating(
        [](scoped_refptr<network::SharedURLLoaderFactory> factory) {
          return factory;
        },
        test_shared_loader_factory_);
  }

  // Synchronously fetches an ephemeral key using `fetcher_`, simulating an
  // HTTP response with `status_code` and `response_body`.
  std::optional<EphemeralKeyFetcher::Result> FetchEphemeralKey(
      net::HttpStatusCode status_code,
      const std::string& response_body) {
    base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future;
    fetcher_.FetchEphemeralKey(primary_account_.GetGaiaId(),
                               future.GetCallback());
    if (test_url_loader_factory_.IsPending(kTestServerUrl)) {
      test_url_loader_factory_.SimulateResponseForPendingRequest(
          kTestServerUrl, response_body, status_code);
    }
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
  AccountInfo primary_account_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_;
  HttpRpcBasedEphemeralKeyFetcher fetcher_;
};

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenServerUrlIsInvalid) {
  HttpRpcBasedEphemeralKeyFetcher fetcher(identity_test_env_.identity_manager(),
                                          GetUrlLoaderFactoryGetter(),
                                          GURL("invalid-url"));
  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future;
  fetcher.FetchEphemeralKey(primary_account_.GetGaiaId(), future.GetCallback());
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenAccessTokenFetchFails) {
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);
  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future;
  fetcher_.FetchEphemeralKey(primary_account_.GetGaiaId(),
                             future.GetCallback());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromServiceError(""));
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenAccountIsUnknown) {
  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future;
  fetcher_.FetchEphemeralKey(GaiaId("unknown_gaia_id"), future.GetCallback());
  EXPECT_EQ(future.Take(), std::nullopt);
  EXPECT_FALSE(test_url_loader_factory_.IsPending(kTestServerUrl));
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldFetchAccessTokenForRequestedAccount) {
  const AccountInfo other_account =
      identity_test_env_.MakeAccountAvailable("other@example.com");
  ASSERT_NE(other_account.GetGaiaId(), primary_account_.GetGaiaId());
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);

  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future;
  fetcher_.FetchEphemeralKey(other_account.GetGaiaId(), future.GetCallback());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      other_account.GetAccountId(), "other_account_token", base::Time::Max());

  ASSERT_TRUE(test_url_loader_factory_.IsPending(kTestServerUrl));
  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_THAT(pending_request, NotNull());
  EXPECT_EQ(pending_request->request.headers.GetHeader(
                net::HttpRequestHeaders::kAuthorization),
            "Bearer other_account_token");

  GenerateEphemeralKeyResponse response_proto;
  response_proto.set_name("other_account_key");
  response_proto.set_tink_key_set(CreateSerializedTinkAeadKeyset());
  response_proto.mutable_expire_time()->set_seconds(1234567890);

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestServerUrl, response_proto.SerializeAsString(), net::HTTP_OK);

  const std::optional<EphemeralKeyFetcher::Result> result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->name, "other_account_key");
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenHttpErrorOccurs) {
  EXPECT_EQ(FetchEphemeralKey(net::HTTP_INTERNAL_SERVER_ERROR, ""),
            std::nullopt);
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldSuccessfullyFetchAndParseEphemeralKey) {
  std::unique_ptr<crypto::tink::KeysetHandle> expected_keyset =
      crypto::tink::KeysetHandle::GenerateNew(
          crypto::tink::AeadKeyTemplates::Aes256GcmNoPrefix(),
          crypto::tink::KeyGenConfigAead2026())
          .value();
  const crypto::tink::SecretData serialized_keyset =
      crypto::tink::SerializeKeysetToProtoKeysetFormat(
          *expected_keyset, crypto::tink::InsecureSecretKeyAccess::Get())
          .value();

  GenerateEphemeralKeyResponse response_proto;
  response_proto.set_name("test_server_token_123");
  response_proto.set_tink_key_set(
      std::string(serialized_keyset.AsStringView()));
  response_proto.mutable_expire_time()->set_seconds(1234567890);
  response_proto.mutable_expire_time()->set_nanos(500000000);

  const std::optional<EphemeralKeyFetcher::Result> result =
      FetchEphemeralKey(net::HTTP_OK, response_proto.SerializeAsString());

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->name, "test_server_token_123");
  EXPECT_EQ(result->expire_time,
            base::Time::FromSecondsSinceUnixEpoch(1234567890) +
                base::Nanoseconds(500000000));
  ASSERT_THAT(result->ephemeral_key, NotNull());

  const std::string ciphertext =
      result->ephemeral_key->Encrypt("hello", /*associated_data=*/"").value();
  std::unique_ptr<crypto::tink::Aead> expected_aead =
      expected_keyset
          ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
          .value();
  EXPECT_EQ(expected_aead->Decrypt(ciphertext, /*associated_data=*/"").value(),
            "hello");
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest, ShouldSupportConcurrentRequests) {
  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future1;
  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future2;

  fetcher_.FetchEphemeralKey(primary_account_.GetGaiaId(),
                             future1.GetCallback());
  fetcher_.FetchEphemeralKey(primary_account_.GetGaiaId(),
                             future2.GetCallback());

  EXPECT_EQ(fetcher_.ongoing_operations_count_for_testing(), 2u);

  GenerateEphemeralKeyResponse response1;
  response1.set_name("token_server_1");
  response1.set_tink_key_set(CreateSerializedTinkAeadKeyset());
  response1.mutable_expire_time()->set_seconds(100);

  GenerateEphemeralKeyResponse response2;
  response2.set_name("token_server_2");
  response2.set_tink_key_set(CreateSerializedTinkAeadKeyset());
  response2.mutable_expire_time()->set_seconds(200);

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestServerUrl, response1.SerializeAsString());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestServerUrl, response2.SerializeAsString());

  const std::optional<EphemeralKeyFetcher::Result> res1 = future1.Take();
  const std::optional<EphemeralKeyFetcher::Result> res2 = future2.Take();

  ASSERT_TRUE(res1.has_value());
  ASSERT_TRUE(res2.has_value());
  EXPECT_EQ(res1->name, "token_server_1");
  EXPECT_EQ(res2->name, "token_server_2");
  EXPECT_EQ(fetcher_.ongoing_operations_count_for_testing(), 0u);
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldFetchEphemeralKeyWithLazyUrlLoaderFactoryGetter) {
  testing::NiceMock<base::MockRepeatingCallback<
      scoped_refptr<network::SharedURLLoaderFactory>()>>
      mock_factory_getter;

  EXPECT_CALL(mock_factory_getter, Run()).Times(0);

  HttpRpcBasedEphemeralKeyFetcher fetcher(identity_test_env_.identity_manager(),
                                          mock_factory_getter.Get(),
                                          GURL(kTestServerUrl));

  EXPECT_CALL(mock_factory_getter, Run())
      .WillOnce(testing::Return(test_shared_loader_factory_));

  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future;
  fetcher.FetchEphemeralKey(primary_account_.GetGaiaId(), future.GetCallback());
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenUrlLoaderFactoryGetterReturnsNull) {
  HttpRpcBasedEphemeralKeyFetcher fetcher(
      identity_test_env_.identity_manager(),
      base::BindRepeating(
          []() -> scoped_refptr<network::SharedURLLoaderFactory> {
            return nullptr;
          }),
      GURL(kTestServerUrl));

  base::test::TestFuture<std::optional<EphemeralKeyFetcher::Result>> future;
  fetcher.FetchEphemeralKey(primary_account_.GetGaiaId(), future.GetCallback());
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenExpireTimeIsMissing) {
  GenerateEphemeralKeyResponse response_proto;
  response_proto.set_name("test_server_token_123");
  response_proto.set_tink_key_set(CreateSerializedTinkAeadKeyset());

  const std::optional<EphemeralKeyFetcher::Result> result =
      FetchEphemeralKey(net::HTTP_OK, response_proto.SerializeAsString());

  EXPECT_EQ(result, std::nullopt);
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenTinkKeySetIsMissing) {
  GenerateEphemeralKeyResponse response_proto;
  response_proto.set_name("test_server_token_123");
  response_proto.mutable_expire_time()->set_seconds(1234567890);

  const std::optional<EphemeralKeyFetcher::Result> result =
      FetchEphemeralKey(net::HTTP_OK, response_proto.SerializeAsString());

  EXPECT_EQ(result, std::nullopt);
}

TEST_F(HttpRpcBasedEphemeralKeyFetcherTest,
       ShouldReturnNulloptWhenTinkKeySetIsMalformed) {
  GenerateEphemeralKeyResponse response_proto;
  response_proto.set_name("test_server_token_123");
  response_proto.set_tink_key_set("not_a_valid_tink_keyset");
  response_proto.mutable_expire_time()->set_seconds(1234567890);

  const std::optional<EphemeralKeyFetcher::Result> result =
      FetchEphemeralKey(net::HTTP_OK, response_proto.SerializeAsString());

  EXPECT_EQ(result, std::nullopt);
}

}  // namespace
}  // namespace sync_tab_context
