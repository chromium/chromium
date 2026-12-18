// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/passphrase_enums.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/model/data_type_store.h"
#include "components/sync/protocol/encrypted_tab_context_container_specifics.pb.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/test/data_type_store_test_util.h"
#include "components/sync/test/mock_data_type_worker.h"
#include "components/sync_tab_context/conformance/token_minting_conformance_test.pb.h"
#include "components/sync_tab_context/conformance/token_minting_conformance_test_utils.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/http_rpc_based_ephemeral_key_fetcher.h"
#include "components/sync_tab_context/tab_context_sync_client.h"
#include "components/sync_tab_context/tab_context_sync_service_impl.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace sync_tab_context {
namespace {

class FakeTabContextSyncClient : public TabContextSyncClient {
 public:
  std::optional<syncer::PassphraseType> GetPassphraseType() const override {
    return syncer::PassphraseType::kTrustedVaultPassphrase;
  }
};

std::optional<std::string> RunConformanceCase(
    const TokenMintingConformanceTestCase::Input& input) {
  static constexpr char kTestServerUrl[] =
      "https://example.com/v1/ephemeralKeys";
  base::test::TaskEnvironment task_environment;
  network::TestURLLoaderFactory url_loader_factory;
  scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory =
      url_loader_factory.GetSafeWeakWrapper();
  const std::optional<std::string> server_response =
      SerializeConformanceServerResponse(input);
  if (server_response.has_value()) {
    url_loader_factory.AddResponse(kTestServerUrl, *server_response);
  } else {
    url_loader_factory.AddResponse(kTestServerUrl, "",
                                   net::HTTP_INTERNAL_SERVER_ERROR);
  }

  signin::IdentityTestEnvironment identity_test_env;
  identity_test_env.SetAutomaticIssueOfAccessTokens(true);

  std::unique_ptr<syncer::DataTypeStore> store =
      syncer::DataTypeStoreTestUtil::CreateInMemoryStoreForTest();
  auto fetcher = std::make_unique<HttpRpcBasedEphemeralKeyFetcher>(
      identity_test_env.identity_manager(),
      base::BindRepeating(
          [](scoped_refptr<network::SharedURLLoaderFactory> factory) {
            return factory;
          },
          shared_url_loader_factory),
      GURL(kTestServerUrl));
  TabContextSyncServiceImpl service(
      std::make_unique<FakeTabContextSyncClient>(),
      syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(store.get()),
      std::move(fetcher), base::DoNothing());

  std::unique_ptr<syncer::MockDataTypeWorker> container_worker;
  if (!input.obfuscated_gaia_id().empty()) {
    const GaiaId gaia_id(input.obfuscated_gaia_id());
    signin::MakeAccountAvailable(identity_test_env.identity_manager(),
                                 signin::AccountAvailabilityOptionsBuilder()
                                     .AsPrimary(signin::ConsentLevel::kSignin)
                                     .WithGaiaId(gaia_id)
                                     .WithRefreshToken("refresh_token")
                                     .Build("test@example.com"));

    syncer::DataTypeActivationRequest request;
    request.error_handler = base::DoNothing();
    request.cache_guid = "test_cache_guid";
    request.authenticated_gaia_id = gaia_id;

    base::test::TestFuture<std::unique_ptr<syncer::DataTypeActivationResponse>>
        activation_future;
    service.GetSyncControllerDelegateForContainer()->OnSyncStarting(
        request, activation_future.GetCallback());
    container_worker = syncer::MockDataTypeWorker::CreateWorkerAndConnectSync(
        activation_future.Take());

    if (input.has_container()) {
      sync_pb::EntitySpecifics specifics;
      *specifics.mutable_encrypted_tab_context_container() = input.container();
      container_worker->UpdateFromServer(
          syncer::ClientTagHash::FromUnhashed(
              syncer::ENCRYPTED_TAB_CONTEXT_CONTAINER,
              input.container().uuid()),
          specifics);
    } else {
      container_worker->UpdateFromServer();
    }

    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return service.GetTrackedGaiaId() == gaia_id; }));
  }

  const ContainerId container_id(
      base::Uuid::ParseLowercase(input.container_id()));
  base::test::TestFuture<std::optional<std::string>> token_future;
  service.GetContainerAccessToken(container_id, token_future.GetCallback());
  std::optional<std::string> minted_token = token_future.Take();
  if (!server_response.has_value()) {
    EXPECT_EQ(url_loader_factory.total_requests(), 0u);
  }
  return minted_token;
}

// Unique container UUIDs simplify running the suite in environments (such as
// end-to-end tests) that preload all containers into a shared state instead of
// isolating each vector in a separate session.
TEST(TokenMintingConformanceTest,
     ShouldHaveUniqueNonEmptyNamesAndContainerUuids) {
  const TokenMintingConformanceTestSuite suite =
      LoadTokenMintingConformanceTestSuite();
  ASSERT_FALSE(suite.test_cases().empty());

  std::set<std::string> seen_names;
  std::set<std::string> seen_uuids;
  for (const TokenMintingConformanceTestCase& test_case : suite.test_cases()) {
    EXPECT_FALSE(test_case.name().empty());
    EXPECT_TRUE(seen_names.insert(test_case.name()).second)
        << "Duplicate conformance test case name: " << test_case.name();
    if (test_case.input().has_container()) {
      const std::string& uuid = test_case.input().container().uuid();
      EXPECT_FALSE(uuid.empty()) << test_case.name();
      EXPECT_TRUE(seen_uuids.insert(uuid).second)
          << "Duplicate conformance container UUID: " << uuid;
    }
  }
}

TEST(TokenMintingConformanceTest, ShouldMatchAllConformanceTestCases) {
  const TokenMintingConformanceTestSuite suite =
      LoadTokenMintingConformanceTestSuite();
  ASSERT_FALSE(suite.test_cases().empty());

  for (const TokenMintingConformanceTestCase& test_case : suite.test_cases()) {
    SCOPED_TRACE(test_case.name());
    const std::optional<std::string> minted_token =
        RunConformanceCase(test_case.input());
    EXPECT_TRUE(
        VerifyConformanceTokenResult(minted_token, test_case.expectation()));
  }
}

}  // namespace
}  // namespace sync_tab_context
