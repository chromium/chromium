// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_client.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/trusted_vault/command_line_switches.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_security_domains_server.h"
#include "components/trusted_vault/test/fake_security_domains_url_loader_factory.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_throttling_connection_impl.h"
#if BUILDFLAG(IS_MAC)
#include "crypto/apple/scoped_fake_keychain_v2.h"
#endif
#include "google_apis/gaia/gaia_id.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {
namespace {

using testing::_;
using testing::ElementsAre;
using testing::Eq;
using testing::Field;
using testing::IsEmpty;
using testing::Not;
using testing::Optional;
using testing::UnorderedElementsAreArray;

constexpr char kTestEmail[] = "test@gmail.com";
constexpr char kTestServerUrl[] = "http://trusted-vault.test";

#if BUILDFLAG(IS_MAC)
constexpr char kKeychainAccessGroupPrefix[] = "test-access-group-prefix";
constexpr char kKeychainAccessGroup[] =
    "test-access-group-prefix.com.google.common.folsom";
#endif

testing::Matcher<FakeSecurityDomainsServer::Member> MemberType(
    trusted_vault_pb::SecurityDomainMember::MemberType expected_member_type) {
  return Field(&FakeSecurityDomainsServer::Member::member_type,
               expected_member_type);
}

// On Mac, both the physical device recovery factor and the iCloud Keychain
// recovery factor are registered by default once non-constant keys exist.
std::vector<testing::Matcher<FakeSecurityDomainsServer::Member>>
DefaultLocalRecoveryFactorMatchers() {
  return {
      MemberType(
          trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE),
#if BUILDFLAG(IS_MAC)
      MemberType(
          trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_ICLOUD_KEYCHAIN),
#endif
  };
}

class MockTrustedVaultClientObserver : public TrustedVaultClient::Observer {
 public:
  MockTrustedVaultClientObserver() = default;
  ~MockTrustedVaultClientObserver() override = default;

  MOCK_METHOD(void,
              OnTrustedVaultKeysChanged,
              (std::optional<TrustedVaultUserActionTriggerForUMA>),
              (override));
  MOCK_METHOD(void, OnTrustedVaultRecoverabilityChanged, (), (override));
};

// TESTING BOUNDARY AND CLASSES UNDER TEST:
// This fixture implements multi-class client integration tests that evaluate
// the complete standalone trusted vault client subsystem without a browser
// process.
//
// 1. Classes Under Test:
//    - StandaloneTrustedVaultClient (public client API)
//    - StandaloneTrustedVaultBackend (core engine, running in a sequence)
//    - Persistent disk storage layer
//    - Recovery factor registration / retrieval logic
//
// 2. Testing Boundaries:
//    - All test interactions occur through the public TrustedVaultClient
//      interface.
//    - RPC calls to SecurityDomainsService are intercepted and faked at the
//      TrustedVaultConnection boundary using FakeSecurityDomainsServer and
//      FakeSecurityDomainsURLLoaderFactory (in-memory, no real TCP sockets).
//    - Persistent protobuf serialization (trusted_vault.pb) is exercised
//      against a real disk directory using base::ScopedTempDir.
//
// Note: These tests do not aim to cover all possible edge cases - there are
// more suitable places to do that, e.g. in
// standalone_trusted_vault_backend_unittest.cc. The goal here is to test the
// interaction of the various components (connection, storage, recovery
// factors, helpers, etc.) for relevant user scenarios.
class StandaloneTrustedVaultClientTest : public testing::Test {
 public:
  StandaloneTrustedVaultClientTest() = default;
  ~StandaloneTrustedVaultClientTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    const GURL test_server_url(kTestServerUrl);
    fake_security_domains_server_ =
        std::make_unique<FakeSecurityDomainsServer>(test_server_url);
    url_loader_factory_ =
        base::MakeRefCounted<FakeSecurityDomainsURLLoaderFactory>(
            fake_security_domains_server_.get(), test_server_url);

    base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
        kTrustedVaultServiceURLSwitch,
        FakeSecurityDomainsServer::GetServerURL(test_server_url).spec());

    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);
  }

  void TearDown() override {
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        kTrustedVaultServiceURLSwitch);
    // Make sure to run all pending deletions.
    task_environment_.RunUntilIdle();
  }

  scoped_refptr<StandaloneTrustedVaultFrontend> CreateFrontend() {
    return CreateFrontendForBaseDir(temp_dir_.GetPath());
  }

  scoped_refptr<StandaloneTrustedVaultFrontend> CreateFrontendForBaseDir(
      const base::FilePath& base_dir) {
    return base::MakeRefCounted<StandaloneTrustedVaultFrontend>(
        os_crypt_async_.get(),
#if BUILDFLAG(IS_MAC)
        kKeychainAccessGroupPrefix,
#endif
        base_dir, identity_test_env_.identity_manager(), url_loader_factory_);
  }

  std::unique_ptr<StandaloneTrustedVaultClient> CreateClient(
      SecurityDomainId security_domain = SecurityDomainId::kChromeSync,
      scoped_refptr<StandaloneTrustedVaultFrontend> frontend = nullptr) {
    if (!frontend) {
      frontend = CreateFrontend();
    }
    return std::make_unique<StandaloneTrustedVaultClient>(security_domain,
                                                          std::move(frontend));
  }

  CoreAccountInfo MakeAccountAvailable(const std::string& email) {
    return identity_test_env_
        .MakePrimaryAccountAvailable(email, signin::ConsentLevel::kSignin)
        .GetCoreAccountInfo();
  }

  void WaitForIdle(StandaloneTrustedVaultClient* client) {
    base::test::TestFuture<void> future;
    client->WaitForIdleForTesting(future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  std::vector<TrustedVaultKeyAndVersion> FetchKeys(
      StandaloneTrustedVaultClient* client,
      const CoreAccountInfo& account) {
    base::test::TestFuture<const std::vector<TrustedVaultKeyAndVersion>&>
        future;
    client->FetchKeys(account, future.GetCallback());
    return future.Get();
  }

  void StoreKeys(StandaloneTrustedVaultClient* client,
                 const GaiaId& gaia_id,
                 base::span<const TrustedVaultKeyAndVersion> keys) {
    CHECK(!keys.empty());
    client->StoreKeys(gaia_id,
                      base::ToVector(keys, &TrustedVaultKeyAndVersion::key),
                      keys.back().version, /*trigger=*/std::nullopt);
  }

  bool MarkLocalKeysAsStale(StandaloneTrustedVaultClient* client,
                            const CoreAccountInfo& account) {
    base::test::TestFuture<bool> future;
    client->MarkLocalKeysAsStale(account, future.GetCallback());
    return future.Get();
  }

  void AddTrustedRecoveryMethod(StandaloneTrustedVaultClient* client,
                                const GaiaId& gaia_id,
                                const std::vector<uint8_t>& public_key,
                                int method_type_hint) {
    base::test::TestFuture<bool> future;
    client->AddTrustedRecoveryMethod(gaia_id, public_key, method_type_hint,
                                     future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  bool CanEnroll(StandaloneTrustedVaultClient* client,
                 const CoreAccountInfo& account) {
    base::test::TestFuture<bool> future;
    client->CanEnroll(account, future.GetCallback());
    return future.Get();
  }

  std::pair<std::vector<uint8_t>, int> Enroll(
      StandaloneTrustedVaultClient* client,
      const CoreAccountInfo& account) {
    base::test::TestFuture<const std::vector<uint8_t>&, int> future;
    client->Enroll(account, future.GetCallback());
    return {future.Get<0>(), future.Get<1>()};
  }

 protected:
#if BUILDFLAG(IS_MAC)
  crypto::apple::ScopedFakeKeychainV2 fake_keychain_{kKeychainAccessGroup};
#endif
  base::test::ScopedFeatureList scoped_feature_list_{
      {kTrustedVaultSharedRecoveryFactorsAndEncryption,
       kTrustedVaultClearLocalStateOnReset}};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_ =
      os_crypt_async::GetTestOSCryptAsyncForTesting();
  std::unique_ptr<FakeSecurityDomainsServer> fake_security_domains_server_;
  scoped_refptr<FakeSecurityDomainsURLLoaderFactory> url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
};

TEST_F(StandaloneTrustedVaultClientTest, ShouldPreEnrollOnStartup) {
  std::unique_ptr<StandaloneTrustedVaultClient> client = CreateClient();
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);
  // During pre-enrollment (when only constant keys exist), iCloud Keychain
  // recovery factor registration is not supported, so only physical device
  // recovery factor is registered.
  WaitForIdle(client.get());
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      ElementsAre(MemberType(trusted_vault_pb::SecurityDomainMember::
                                 MEMBER_TYPE_PHYSICAL_DEVICE)));

  EXPECT_THAT(FetchKeys(client.get(), account_info), IsEmpty());
  EXPECT_GT(fake_security_domains_server_->GetCurrentEpoch(
                SecurityDomainId::kChromeSync),
            0);
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey()}));
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldFallbackToKeyRetrievalWhenPreEnrollmentRejected) {
  const TrustedVaultKeyAndVersion kServerKey({1, 2, 3, 4}, /*version=*/10);
  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kChromeSync, {kServerKey.key}, kServerKey.version);

  std::unique_ptr<StandaloneTrustedVaultClient> client = CreateClient();
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);
  WaitForIdle(client.get());

  // Background pre-enrollment registration was rejected with
  // kLocalDataObsolete.
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      IsEmpty());
  EXPECT_THAT(FetchKeys(client.get(), account_info), IsEmpty());

  // Fallback key retrieval via StoreKeys resolves error and registers factors.
  MockTrustedVaultClientObserver observer;
  client->AddObserver(&observer);

  EXPECT_CALL(observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));
  StoreKeys(client.get(), account_info.gaia, {kServerKey});
  WaitForIdle(client.get());
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {kServerKey.key}));

  EXPECT_THAT(FetchKeys(client.get(), account_info), ElementsAre(kServerKey));
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldFollowKeyRotationOnUserEnrolment) {
  std::unique_ptr<StandaloneTrustedVaultClient> client = CreateClient();
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);
  WaitForIdle(client.get());
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      ElementsAre(MemberType(trusted_vault_pb::SecurityDomainMember::
                                 MEMBER_TYPE_PHYSICAL_DEVICE)));
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey()}));

  // FetchKeys() returns empty when no non-constant keys exist on the server.
  // Because the server responds with kNoNewKeys, the connection records a
  // failed request and throttles subsequent requests for kThrottlingDuration.
  // We advance time past the throttling interval so post-rotation requests
  // are not blocked.
  MockTrustedVaultClientObserver observer;
  base::ScopedObservation<TrustedVaultClient, TrustedVaultClient::Observer>
      observation(&observer);
  observation.Observe(client.get());
  EXPECT_CALL(observer, OnTrustedVaultKeysChanged).Times(0);
  ASSERT_THAT(FetchKeys(client.get(), account_info), IsEmpty());
  testing::Mock::VerifyAndClearExpectations(&observer);
  task_environment_.FastForwardBy(
      TrustedVaultThrottlingConnectionImpl::kThrottlingDuration +
      base::Seconds(1));

  // Mimic user enrolment by rotating the server side key. Only the
  // pre-enrollment constant key is stored locally, so `MarkLocalKeysAsStale()`
  // returns false and `FetchKeys()` still contacts the server.
  std::vector<uint8_t> new_epoch_key =
      fake_security_domains_server_->RotateTrustedVaultKey(
          SecurityDomainId::kChromeSync, GetConstantTrustedVaultKey());
  EXPECT_FALSE(MarkLocalKeysAsStale(client.get(), account_info));

  // `FetchKeys()` should follow the server side key rotation, notify observers,
  // and register local factors if applicable.
  EXPECT_CALL(observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));
  EXPECT_THAT(FetchKeys(client.get(), account_info),
              ElementsAre(TrustedVaultKeyAndVersion(
                  new_epoch_key, fake_security_domains_server_->GetCurrentEpoch(
                                     SecurityDomainId::kChromeSync))));
  WaitForIdle(client.get());
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync,
      {GetConstantTrustedVaultKey(), new_epoch_key}));
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldResolveErrorAndRegisterFactorsAfterFollowingKeyRotation) {
  const TrustedVaultKeyAndVersion kLocalKeyV1({1, 1, 1, 1}, /*version=*/1);
  const TrustedVaultKeyAndVersion kRemoteKeyV2({2, 2, 2, 2}, /*version=*/2);

  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kChromeSync, {kLocalKeyV1.key, kRemoteKeyV2.key},
      kRemoteKeyV2.version);

  std::unique_ptr<StandaloneTrustedVaultClient> client = CreateClient();
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);
  WaitForIdle(client.get());

  MockTrustedVaultClientObserver observer;
  client->AddObserver(&observer);

  EXPECT_CALL(observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));
  StoreKeys(client.get(), account_info.gaia, {kLocalKeyV1});
  WaitForIdle(client.get());
  ASSERT_THAT(FetchKeys(client.get(), account_info), ElementsAre(kLocalKeyV1));

  // Attempting to add a recovery method with stale local key fails with
  // kLocalDataObsolete.
  std::unique_ptr<SecureBoxKeyPair> key_pair =
      SecureBoxKeyPair::GenerateRandom();
  AddTrustedRecoveryMethod(client.get(), account_info.gaia,
                           key_pair->public_key().ExportToBytes(),
                           /*method_type_hint=*/3);
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      IsEmpty());

  // Storing retrieved remote keys resolves kLocalDataObsolete and
  // auto-registers the default recovery factors.
  EXPECT_CALL(observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));
  StoreKeys(client.get(), account_info.gaia, {kLocalKeyV1, kRemoteKeyV2});
  WaitForIdle(client.get());
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {kLocalKeyV1.key, kRemoteKeyV2.key}));

  EXPECT_THAT(FetchKeys(client.get(), account_info),
              ElementsAre(kLocalKeyV1, kRemoteKeyV2));
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldReadKeysAndStateFromDiskOnClientRestart) {
  const TrustedVaultKeyAndVersion kKey({5, 6, 7, 8}, /*version=*/10);
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);

  {
    std::unique_ptr<StandaloneTrustedVaultClient> client_a = CreateClient();
    StoreKeys(client_a.get(), account_info.gaia, {kKey});
    WaitForIdle(client_a.get());
  }

  {
    std::unique_ptr<StandaloneTrustedVaultClient> client_b = CreateClient();
    EXPECT_THAT(FetchKeys(client_b.get(), account_info), ElementsAre(kKey));
  }
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldShareFrontendAndRouteDomainNotifications) {
  const TrustedVaultKeyAndVersion kSyncKey({1, 2, 3, 4}, /*version=*/10);
  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kChromeSync, {kSyncKey.key}, kSyncKey.version);
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);

  scoped_refptr<StandaloneTrustedVaultFrontend> frontend = CreateFrontend();
  std::unique_ptr<StandaloneTrustedVaultClient> sync_client =
      CreateClient(SecurityDomainId::kChromeSync, frontend);
  std::unique_ptr<StandaloneTrustedVaultClient> passkeys_client =
      CreateClient(SecurityDomainId::kPasskeys, frontend);
  WaitForIdle(sync_client.get());

  MockTrustedVaultClientObserver sync_observer;
  MockTrustedVaultClientObserver passkeys_observer;
  sync_client->AddObserver(&sync_observer);
  passkeys_client->AddObserver(&passkeys_observer);

  // Storing keys in `kChromeSync` should notify only `sync_observer` and
  // propagate the user action trigger.
  EXPECT_CALL(
      sync_observer,
      OnTrustedVaultKeysChanged(
          /*trigger=*/Eq(TrustedVaultUserActionTriggerForUMA::kSettings)));
  EXPECT_CALL(passkeys_observer, OnTrustedVaultKeysChanged).Times(0);
  sync_client->StoreKeys(account_info.gaia, {kSyncKey.key}, kSyncKey.version,
                         TrustedVaultUserActionTriggerForUMA::kSettings);
  WaitForIdle(sync_client.get());
  testing::Mock::VerifyAndClearExpectations(&sync_observer);
  testing::Mock::VerifyAndClearExpectations(&passkeys_observer);

  EXPECT_THAT(FetchKeys(sync_client.get(), account_info),
              ElementsAre(kSyncKey));

  // Downloading rotated keys via `FetchKeys()` in `kChromeSync` should notify
  // only `sync_observer`.
  const std::vector<uint8_t> rotated_sync_key =
      fake_security_domains_server_->RotateTrustedVaultKey(
          SecurityDomainId::kChromeSync, kSyncKey.key);
  EXPECT_TRUE(MarkLocalKeysAsStale(sync_client.get(), account_info));
  EXPECT_CALL(sync_observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));
  EXPECT_CALL(passkeys_observer, OnTrustedVaultKeysChanged).Times(0);
  EXPECT_THAT(
      FetchKeys(sync_client.get(), account_info),
      ElementsAre(kSyncKey, TrustedVaultKeyAndVersion(rotated_sync_key,
                                                      kSyncKey.version + 1)));
  testing::Mock::VerifyAndClearExpectations(&sync_observer);
  testing::Mock::VerifyAndClearExpectations(&passkeys_observer);

  // Recoverability degraded notifications from the backend should be routed to
  // the respective domain client only.
  fake_security_domains_server_->SetIsRecoverabilityDegradedCallback(
      SecurityDomainId::kChromeSync,
      base::BindRepeating(
          [](FakeSecurityDomainsServer::DomainStatus,
             base::span<const FakeSecurityDomainsServer::Member>) {
            return true;
          }));
  base::RunLoop recoverability_run_loop;
  EXPECT_CALL(sync_observer, OnTrustedVaultRecoverabilityChanged)
      .WillOnce(
          [&recoverability_run_loop]() { recoverability_run_loop.Quit(); });
  EXPECT_CALL(passkeys_observer, OnTrustedVaultRecoverabilityChanged).Times(0);
  sync_client->GetIsRecoverabilityDegraded(account_info, base::DoNothing());
  recoverability_run_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&sync_observer);
  testing::Mock::VerifyAndClearExpectations(&passkeys_observer);

  // Cookie jar changes in IdentityManager should notify all registered clients.
  EXPECT_CALL(sync_observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));
  EXPECT_CALL(passkeys_observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));
  identity_test_env_.SetCookieAccounts({});
  testing::Mock::VerifyAndClearExpectations(&sync_observer);
  testing::Mock::VerifyAndClearExpectations(&passkeys_observer);

  sync_client->RemoveObserver(&sync_observer);
  passkeys_client->RemoveObserver(&passkeys_observer);
}

TEST_F(StandaloneTrustedVaultClientTest, ShouldStoreAndFetchKeysAcrossDomains) {
  const TrustedVaultKeyAndVersion kSyncKey({1, 2, 3, 4}, /*version=*/1);
  const TrustedVaultKeyAndVersion kPasskeysKey({5, 6, 7, 8}, /*version=*/2);
  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kChromeSync, {kSyncKey.key}, kSyncKey.version);
  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kPasskeys, {kPasskeysKey.key}, kPasskeysKey.version);
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);

  {
    scoped_refptr<StandaloneTrustedVaultFrontend> frontend = CreateFrontend();
    std::unique_ptr<StandaloneTrustedVaultClient> sync_client =
        CreateClient(SecurityDomainId::kChromeSync, frontend);
    std::unique_ptr<StandaloneTrustedVaultClient> passkeys_client =
        CreateClient(SecurityDomainId::kPasskeys, frontend);
    WaitForIdle(sync_client.get());

    StoreKeys(sync_client.get(), account_info.gaia, {kSyncKey});
    StoreKeys(passkeys_client.get(), account_info.gaia, {kPasskeysKey});
    WaitForIdle(sync_client.get());

    EXPECT_THAT(
        fake_security_domains_server_->GetMembers(
            SecurityDomainId::kChromeSync),
        UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));
    EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
        SecurityDomainId::kChromeSync, {kSyncKey.key}));
    EXPECT_THAT(
        fake_security_domains_server_->GetMembers(SecurityDomainId::kPasskeys),
        UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));
    EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
        SecurityDomainId::kPasskeys, {kPasskeysKey.key}));
    EXPECT_FALSE(fake_security_domains_server_->ReceivedInvalidRequest());

    EXPECT_THAT(FetchKeys(sync_client.get(), account_info),
                ElementsAre(kSyncKey));
    EXPECT_THAT(FetchKeys(passkeys_client.get(), account_info),
                ElementsAre(kPasskeysKey));
  }

  // Verify persistence across frontend/client restart with LocalDomainsStorage.
  {
    scoped_refptr<StandaloneTrustedVaultFrontend> frontend = CreateFrontend();
    std::unique_ptr<StandaloneTrustedVaultClient> sync_client =
        CreateClient(SecurityDomainId::kChromeSync, frontend);
    std::unique_ptr<StandaloneTrustedVaultClient> passkeys_client =
        CreateClient(SecurityDomainId::kPasskeys, frontend);

    EXPECT_THAT(FetchKeys(sync_client.get(), account_info),
                ElementsAre(kSyncKey));
    EXPECT_THAT(FetchKeys(passkeys_client.get(), account_info),
                ElementsAre(kPasskeysKey));
  }
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldMigrateFromLegacyStorageOnRestart) {
  const TrustedVaultKeyAndVersion kKey1({1, 2, 3, 4}, /*version=*/10);
  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kChromeSync, {kKey1.key}, kKey1.version);

  const base::FilePath legacy_file_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("trusted_vault.pb"));
  const base::FilePath new_file_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("local_domains_data.pb"));

  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);

  // First run with legacy storage enabled
  // (`kTrustedVaultSharedRecoveryFactorsAndEncryption` disabled).
  std::vector<FakeSecurityDomainsServer::Member> initial_members;
  {
    base::test::ScopedFeatureList disable_new_storage;
    disable_new_storage.InitAndDisableFeature(
        kTrustedVaultSharedRecoveryFactorsAndEncryption);

    std::unique_ptr<StandaloneTrustedVaultClient> client = CreateClient();
    StoreKeys(client.get(), account_info.gaia, {kKey1});
    WaitForIdle(client.get());

    EXPECT_TRUE(base::PathExists(legacy_file_path));
    EXPECT_FALSE(base::PathExists(new_file_path));
    initial_members = fake_security_domains_server_->GetMembers(
        SecurityDomainId::kChromeSync);
    EXPECT_THAT(initial_members, UnorderedElementsAreArray(
                                     DefaultLocalRecoveryFactorMatchers()));
  }
  task_environment_.RunUntilIdle();

  // Simulate restart with the new encrypted storage format enabled.
  std::unique_ptr<StandaloneTrustedVaultClient> migrated_client =
      CreateClient();
  WaitForIdle(migrated_client.get());

  EXPECT_TRUE(base::PathExists(new_file_path));
  // Cached keys should be immediately returned from migrated storage without
  // re-registering recovery factors.
  EXPECT_THAT(FetchKeys(migrated_client.get(), account_info),
              ElementsAre(kKey1));
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      Eq(initial_members));

  // Verify that the migrated physical device private key can decrypt newly
  // rotated server keys.
  const std::vector<uint8_t> new_epoch_key =
      fake_security_domains_server_->RotateTrustedVaultKey(
          SecurityDomainId::kChromeSync, kKey1.key);
  EXPECT_TRUE(MarkLocalKeysAsStale(migrated_client.get(), account_info));
  EXPECT_THAT(FetchKeys(migrated_client.get(), account_info),
              ElementsAre(kKey1, TrustedVaultKeyAndVersion(new_epoch_key,
                                                           kKey1.version + 1)));
}

TEST_F(StandaloneTrustedVaultClientTest, ShouldCheckCanEnrollEligibility) {
  scoped_refptr<StandaloneTrustedVaultFrontend> frontend = CreateFrontend();
  std::unique_ptr<StandaloneTrustedVaultClient> sync_client =
      CreateClient(SecurityDomainId::kChromeSync, frontend);
  std::unique_ptr<StandaloneTrustedVaultClient> passkeys_client =
      CreateClient(SecurityDomainId::kPasskeys, frontend);
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);
  WaitForIdle(sync_client.get());
  WaitForIdle(passkeys_client.get());

  // Not eligible before a Gaia password public key is available on the server.
  EXPECT_FALSE(CanEnroll(sync_client.get(), account_info));
  EXPECT_FALSE(CanEnroll(passkeys_client.get(), account_info));

  // Eligible for `kChromeSync` once a Gaia password key is available, while
  // `kPasskeys` does not support enrollment yet.
  fake_security_domains_server_->SetGaiaPasswordPublicKey(
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes());
  EXPECT_TRUE(CanEnroll(sync_client.get(), account_info));
  EXPECT_FALSE(CanEnroll(passkeys_client.get(), account_info));
}

TEST_F(StandaloneTrustedVaultClientTest, ShouldEnroll) {
  std::unique_ptr<SecureBoxKeyPair> gaia_password_key_pair =
      SecureBoxKeyPair::GenerateRandom();
  const std::vector<uint8_t> gaia_password_public_key =
      gaia_password_key_pair->public_key().ExportToBytes();
  fake_security_domains_server_->SetGaiaPasswordPublicKey(
      gaia_password_public_key);
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);

  std::unique_ptr<StandaloneTrustedVaultClient> client = CreateClient();
  WaitForIdle(client.get());
  ASSERT_TRUE(CanEnroll(client.get(), account_info));

  MockTrustedVaultClientObserver observer;
  base::ScopedObservation<TrustedVaultClient, TrustedVaultClient::Observer>
      observation(&observer);
  observation.Observe(client.get());
  EXPECT_CALL(observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));

  const auto [rotated_key, rotated_key_version] =
      Enroll(client.get(), account_info);
  EXPECT_THAT(rotated_key, Not(IsEmpty()));
  EXPECT_EQ(rotated_key_version, fake_security_domains_server_->GetCurrentEpoch(
                                     SecurityDomainId::kChromeSync));
  WaitForIdle(client.get());

  // Default local recovery factors plus the newly registered Gaia password
  // member should all hold `rotated_key`, and cryptographic proofs should
  // verify against the unwrapped keys.
  std::vector<testing::Matcher<FakeSecurityDomainsServer::Member>>
      expected_members = DefaultLocalRecoveryFactorMatchers();
  expected_members.push_back(Eq(FakeSecurityDomainsServer::Member{
      gaia_password_public_key,
      trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_GAIA_PASSWORD}));
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      UnorderedElementsAreArray(expected_members));
  const std::optional<std::vector<std::vector<uint8_t>>> unwrapped_keys =
      fake_security_domains_server_->UnwrapKeysForMember(
          SecurityDomainId::kChromeSync, *gaia_password_key_pair);
  ASSERT_THAT(unwrapped_keys,
              Optional(ElementsAre(GetConstantTrustedVaultKey(), rotated_key)));
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, *unwrapped_keys));
  EXPECT_FALSE(fake_security_domains_server_->ReceivedInvalidRequest());

  EXPECT_FALSE(CanEnroll(client.get(), account_info));
  EXPECT_THAT(
      FetchKeys(client.get(), account_info),
      ElementsAre(TrustedVaultKeyAndVersion(rotated_key, rotated_key_version)));
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldFollowKeyRotationOnSecondClientAfterEnroll) {
  const base::FilePath second_client_dir =
      temp_dir_.GetPath().AppendASCII("second_client");
  ASSERT_TRUE(base::CreateDirectory(second_client_dir));
  fake_security_domains_server_->SetGaiaPasswordPublicKey(
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes());
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);

  std::unique_ptr<StandaloneTrustedVaultClient> first_client = CreateClient();
  std::unique_ptr<StandaloneTrustedVaultClient> second_client =
      CreateClient(SecurityDomainId::kChromeSync,
                   CreateFrontendForBaseDir(second_client_dir));
  WaitForIdle(first_client.get());
  WaitForIdle(second_client.get());

  const auto [rotated_key, rotated_key_version] =
      Enroll(first_client.get(), account_info);
  ASSERT_THAT(rotated_key, Not(IsEmpty()));
  WaitForIdle(first_client.get());

  // `second_client` only holds the pre-enrollment constant key locally, so
  // `MarkLocalKeysAsStale()` returns false and `FetchKeys()` still downloads
  // and unwraps `rotated_key`.
  MockTrustedVaultClientObserver second_observer;
  base::ScopedObservation<TrustedVaultClient, TrustedVaultClient::Observer>
      observation(&second_observer);
  observation.Observe(second_client.get());
  EXPECT_CALL(second_observer,
              OnTrustedVaultKeysChanged(/*trigger=*/Eq(std::nullopt)));

  EXPECT_FALSE(MarkLocalKeysAsStale(second_client.get(), account_info));
  EXPECT_THAT(
      FetchKeys(second_client.get(), account_info),
      ElementsAre(TrustedVaultKeyAndVersion(rotated_key, rotated_key_version)));
  WaitForIdle(second_client.get());
  EXPECT_FALSE(CanEnroll(second_client.get(), account_info));
}

TEST_F(StandaloneTrustedVaultClientTest,
       ShouldReRegisterLocalRecoveryFactorsOnDisjointStoreKeysAfterReset) {
  const TrustedVaultKeyAndVersion kPasskeysKey({5, 6, 7, 8}, /*version=*/2);
  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kPasskeys, {kPasskeysKey.key}, kPasskeysKey.version);

  scoped_refptr<StandaloneTrustedVaultFrontend> frontend = CreateFrontend();
  std::unique_ptr<StandaloneTrustedVaultClient> sync_client =
      CreateClient(SecurityDomainId::kChromeSync, frontend);
  std::unique_ptr<StandaloneTrustedVaultClient> passkeys_client =
      CreateClient(SecurityDomainId::kPasskeys, frontend);
  CoreAccountInfo account_info = MakeAccountAvailable(kTestEmail);
  WaitForIdle(sync_client.get());

  const std::vector<FakeSecurityDomainsServer::Member> initial_members =
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync);
  ASSERT_THAT(initial_members,
              ElementsAre(MemberType(trusted_vault_pb::SecurityDomainMember::
                                         MEMBER_TYPE_PHYSICAL_DEVICE)));
  const FakeSecurityDomainsServer::Member initial_physical_device_member =
      initial_members.front();

  // Complete initial enrollment so `kChromeSync` holds a non-constant key and
  // local recovery factors are registered on the server.
  const std::vector<uint8_t> initial_sync_key =
      fake_security_domains_server_->RotateTrustedVaultKey(
          SecurityDomainId::kChromeSync, GetConstantTrustedVaultKey());
  const int initial_sync_epoch = fake_security_domains_server_->GetCurrentEpoch(
      SecurityDomainId::kChromeSync);
  StoreKeys(sync_client.get(), account_info.gaia,
            {TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                       initial_sync_epoch - 1),
             TrustedVaultKeyAndVersion(initial_sync_key, initial_sync_epoch)});
  StoreKeys(passkeys_client.get(), account_info.gaia, {kPasskeysKey});
  WaitForIdle(sync_client.get());
  ASSERT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));
  ASSERT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kPasskeys),
      UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));

  // Mimic a server-side security domain reset and recreation that dropped local
  // recovery factor members and moved `kChromeSync` to disjoint
  // `reset_sync_key`.
  const TrustedVaultKeyAndVersion reset_sync_key({9, 8, 7, 6},
                                                 initial_sync_epoch + 1);
  fake_security_domains_server_->ResetDomainToState(
      SecurityDomainId::kChromeSync, {reset_sync_key.key},
      reset_sync_key.version);
  ASSERT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      IsEmpty());
  ASSERT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kPasskeys),
      UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));

  // Delivering disjoint `reset_sync_key` clears stale `kChromeSync` recovery
  // factor registrations and immediately re-enrolls local recovery factors
  // (reusing the preserved physical device key pair) at
  // `reset_sync_key.version` without disturbing `kPasskeys`.
  StoreKeys(sync_client.get(), account_info.gaia, {reset_sync_key});
  WaitForIdle(sync_client.get());

  std::vector<testing::Matcher<FakeSecurityDomainsServer::Member>>
      expected_post_reset_members = {Eq(initial_physical_device_member)};
#if BUILDFLAG(IS_MAC)
  expected_post_reset_members.push_back(MemberType(
      trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_ICLOUD_KEYCHAIN));
#endif
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kChromeSync),
      UnorderedElementsAreArray(expected_post_reset_members));
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {reset_sync_key.key}));
  EXPECT_THAT(
      fake_security_domains_server_->GetMembers(SecurityDomainId::kPasskeys),
      UnorderedElementsAreArray(DefaultLocalRecoveryFactorMatchers()));
  EXPECT_TRUE(fake_security_domains_server_->VerifyCryptographicProofs(
      SecurityDomainId::kPasskeys, {kPasskeysKey.key}));
  EXPECT_FALSE(fake_security_domains_server_->ReceivedInvalidRequest());
  EXPECT_THAT(FetchKeys(sync_client.get(), account_info),
              ElementsAre(reset_sync_key));
  EXPECT_THAT(FetchKeys(passkeys_client.get(), account_info),
              ElementsAre(kPasskeysKey));

  // Subsequent server-side key rotations can be silently unwrapped via the
  // re-enrolled physical device key pair.
  const std::vector<uint8_t> post_reset_rotated_key =
      fake_security_domains_server_->RotateTrustedVaultKey(
          SecurityDomainId::kChromeSync, reset_sync_key.key);
  const int post_reset_rotated_epoch =
      fake_security_domains_server_->GetCurrentEpoch(
          SecurityDomainId::kChromeSync);
  EXPECT_TRUE(MarkLocalKeysAsStale(sync_client.get(), account_info));
  EXPECT_THAT(FetchKeys(sync_client.get(), account_info),
              ElementsAre(reset_sync_key,
                          TrustedVaultKeyAndVersion(post_reset_rotated_key,
                                                    post_reset_rotated_epoch)));
}

}  // namespace
}  // namespace trusted_vault
