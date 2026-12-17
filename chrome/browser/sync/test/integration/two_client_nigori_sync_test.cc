// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ostream>
#include <vector>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/test/test_future.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/test/integration/committed_all_nudged_changes_checker.h"
#include "chrome/browser/sync/test/integration/encryption_helper.h"
#include "chrome/browser/sync/test/integration/passwords_helper.h"
#include "chrome/browser/sync/test/integration/single_client_status_change_checker.h"
#include "chrome/browser/sync/test/integration/status_change_checker.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/passphrase_enums.h"
#include "components/sync/service/sync_service_impl.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/fake_server.h"
#include "components/sync/test/nigori_test_utils.h"
#include "components/trusted_vault/command_line_switches.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_client.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_security_domains_server.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "content/public/test/browser_test.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using syncer::KeyParamsForTesting;
using syncer::KeystoreKeyParamsForTesting;
using syncer::TrustedVaultKeyParamsForTesting;
using testing::Eq;
using testing::Optional;
using testing::SizeIs;

// Waits until `IsTrustedVaultPassphraseAllowed()` becomes true for `service`,
// observing both `SyncService` state changes and `IdentityManager` extended
// account info updates (for asynchronous capability fetches on live Gaia).
class TrustedVaultPassphraseAllowedChecker
    : public SingleClientStatusChangeChecker,
      public signin::IdentityManager::Observer {
 public:
  TrustedVaultPassphraseAllowedChecker(
      syncer::SyncServiceImpl* service,
      signin::IdentityManager* identity_manager)
      : SingleClientStatusChangeChecker(service) {
    identity_manager_observation_.Observe(identity_manager);
  }

  TrustedVaultPassphraseAllowedChecker(
      const TrustedVaultPassphraseAllowedChecker&) = delete;
  TrustedVaultPassphraseAllowedChecker& operator=(
      const TrustedVaultPassphraseAllowedChecker&) = delete;

  ~TrustedVaultPassphraseAllowedChecker() override = default;

  // StatusChangeChecker implementation.
  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for IsTrustedVaultPassphraseAllowed() to become true";
    return service()->GetUserSettings()->IsTrustedVaultPassphraseAllowed();
  }

  // signin::IdentityManager::Observer implementation.
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override {
    CheckExitCondition();
  }

 private:
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
};

class FakeSecurityDomainsServerMemberStatusChecker
    : public StatusChangeChecker,
      public trusted_vault::FakeSecurityDomainsServer::Observer {
 public:
  FakeSecurityDomainsServerMemberStatusChecker(
      size_t expected_member_count,
      const std::vector<uint8_t>& expected_trusted_vault_key,
      trusted_vault::FakeSecurityDomainsServer* server)
      : expected_member_count_(expected_member_count),
        expected_trusted_vault_key_(expected_trusted_vault_key),
        server_(CHECK_DEREF(server)) {
    observation_.Observe(&server_.get());
  }

  FakeSecurityDomainsServerMemberStatusChecker(
      const FakeSecurityDomainsServerMemberStatusChecker&) = delete;
  FakeSecurityDomainsServerMemberStatusChecker& operator=(
      const FakeSecurityDomainsServerMemberStatusChecker&) = delete;

  ~FakeSecurityDomainsServerMemberStatusChecker() override = default;

 protected:
  // StatusChangeChecker implementation.
  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for security domains server to have members with expected "
           "key.";
    if (const size_t member_count = server_->GetMemberCount(
            trusted_vault::SecurityDomainId::kChromeSync);
        member_count != expected_member_count_) {
      *os << " Member count (" << member_count << ") does not match expected ("
          << expected_member_count_ << ").";
      return false;
    }
    if (!server_->AllMembersHaveKey(
            trusted_vault::SecurityDomainId::kChromeSync,
            expected_trusted_vault_key_)) {
      *os << " Some members don't have expected key.";
      return false;
    }
    return true;
  }

 private:
  // FakeSecurityDomainsServer::Observer implementation.
  void OnRequestHandled() override { CheckExitCondition(); }

  const size_t expected_member_count_;
  const std::vector<uint8_t> expected_trusted_vault_key_;
  const raw_ref<trusted_vault::FakeSecurityDomainsServer> server_;
  base::ScopedObservation<trusted_vault::FakeSecurityDomainsServer,
                          trusted_vault::FakeSecurityDomainsServer::Observer>
      observation_{this};
};

class TwoClientNigoriSyncTest
    : public SyncTest,
      public testing::WithParamInterface<SyncTest::SetupSyncMode> {
 public:
  TwoClientNigoriSyncTest() : SyncTest(TWO_CLIENT) {}

  TwoClientNigoriSyncTest(const TwoClientNigoriSyncTest&) = delete;
  TwoClientNigoriSyncTest& operator=(const TwoClientNigoriSyncTest&) = delete;

  ~TwoClientNigoriSyncTest() override = default;

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return GetParam();
  }

  // SyncTest overrides:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    switch (server_type()) {
      case IN_PROCESS_FAKE_SERVER: {
        // Override the Security Domain Service URL so Trusted Vault requests
        // hit the in-process `FakeSecurityDomainsServer`.
        ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
        command_line->AppendSwitchASCII(
            trusted_vault::kTrustedVaultServiceURLSwitch,
            trusted_vault::FakeSecurityDomainsServer::GetServerURL(
                embedded_https_test_server().base_url())
                .spec());
        break;
      }
      case EXTERNAL_LIVE_SERVER:
        // Live E2E runs talk to the real Security Domain Service endpoint.
        break;
    }

    SyncTest::SetUpCommandLine(command_line);
  }

  void SetUpOnMainThread() override {
    SyncTest::SetUpOnMainThread();

    switch (server_type()) {
      case IN_PROCESS_FAKE_SERVER:
        security_domains_server_ =
            std::make_unique<trusted_vault::FakeSecurityDomainsServer>(
                embedded_https_test_server().base_url());
        embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
            &trusted_vault::FakeSecurityDomainsServer::HandleRequest,
            base::Unretained(security_domains_server_.get())));
        embedded_https_test_server().StartAcceptingConnections();
        break;
      case EXTERNAL_LIVE_SERVER:
        break;
    }
  }

  void TearDown() override {
    if (embedded_https_test_server().Started()) {
      // Test server shutdown is required before `security_domains_server_` can
      // be destroyed.
      ASSERT_TRUE(embedded_https_test_server().ShutdownAndWaitUntilComplete());
    }
    SyncTest::TearDown();
  }

  trusted_vault::FakeSecurityDomainsServer* security_domains_server() {
    return security_domains_server_.get();
  }

  trusted_vault::TrustedVaultClient* GetSyncTrustedVaultClient(int index) {
    return TrustedVaultServiceFactory::GetForProfile(GetProfile(index))
        ->GetTrustedVaultClient(trusted_vault::SecurityDomainId::kChromeSync);
  }

  [[nodiscard]] bool WaitForTrustedVaultIdle(int index) {
    base::test::TestFuture<void> idle_future;
    static_cast<trusted_vault::StandaloneTrustedVaultClient*>(
        GetSyncTrustedVaultClient(index))
        ->WaitForIdleForTesting(idle_future.GetCallback());
    return idle_future.Wait();
  }

  [[nodiscard]] bool WaitForTrustedVaultPassphraseAllowed(int index) {
    return TrustedVaultPassphraseAllowedChecker(
               GetSyncService(index),
               IdentityManagerFactory::GetForProfile(GetProfile(index)))
        .Wait();
  }

  [[nodiscard]] bool SetupSingleClient(int index) {
    const bool sync_started =
        GetSetupSyncMode() == SetupSyncMode::kSyncTheFeature
            ? GetClient(index)->SetupSync()
            : (GetClient(index)->SignInNoWaitForCompletion() &&
               GetClient(index)->AwaitSyncTransportActive());
    return sync_started &&
           GetClient(index)->AwaitInvalidationsStatus(
               /*expected_status=*/true) &&
           CommittedAllNudgedChangesChecker(GetSyncService(index)).Wait();
  }

  password_manager::PasswordForm::Store GetPasswordStoreType() const {
    if (GetSetupSyncMode() == SetupSyncMode::kSyncTransportOnly) {
      return password_manager::PasswordForm::Store::kAccountStore;
    }
    return password_manager::PasswordForm::Store::kProfileStore;
  }

  password_manager::PasswordStoreInterface* GetPasswordStore(int index) {
    return passwords_helper::GetPasswordStoreInterface(index,
                                                       GetPasswordStoreType());
  }

 private:
  std::unique_ptr<trusted_vault::FakeSecurityDomainsServer>
      security_domains_server_;
};

INSTANTIATE_TEST_SUITE_P(,
                         TwoClientNigoriSyncTest,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(
    TwoClientNigoriSyncTest,
    E2E_ENABLED(ShouldSilentlyEnrollAndTransitionPreEnrolledPeerClient)) {
  ASSERT_TRUE(ResetSyncForPrimaryAccount());

  switch (server_type()) {
    case IN_PROCESS_FAKE_SERVER:
      // `FakeSecurityDomainsServer` has no pre-configured Gaia password public
      // key, whereas live Gaia/SDS accounts already have one. Seed a synthetic
      // public key so `DownloadGaiaPasswordPublicKey()` succeeds and enables
      // silent enrollment.
      security_domains_server()->SetGaiaPasswordPublicKey(
          trusted_vault::SecureBoxKeyPair::GenerateRandom()
              ->public_key()
              .ExportToBytes());
      break;
    case EXTERNAL_LIVE_SERVER:
      break;
  }

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(WaitForTrustedVaultPassphraseAllowed(0));
  ASSERT_TRUE(WaitForTrustedVaultPassphraseAllowed(1));
  ASSERT_TRUE(WaitForTrustedVaultIdle(0));
  ASSERT_TRUE(WaitForTrustedVaultIdle(1));
  ASSERT_THAT(GetSyncService(0)->GetUserSettings()->GetPassphraseType(),
              Eq(syncer::PassphraseType::kKeystorePassphrase));
  ASSERT_THAT(GetSyncService(1)->GetUserSettings()->GetPassphraseType(),
              Eq(syncer::PassphraseType::kKeystorePassphrase));

  // Sync an initial password under `kKeystorePassphrase` across both clients.
  const password_manager::PasswordForm password_form1 =
      passwords_helper::CreateTestPasswordForm(1, GetPasswordStoreType());
  GetPasswordStore(0)->AddLogin(
      password_manager::FromPasswordForm(password_form1));
  ASSERT_TRUE(SamePasswordFormsChecker(GetPasswordStoreType()).Wait());
  ASSERT_EQ(passwords_helper::GetPasswordCount(1, GetPasswordStoreType()), 1);

  base::test::TestFuture<bool> can_enroll_future;
  GetSyncService(0)->GetUserSettings()->IsTrustedVaultEnrollmentPossible(
      can_enroll_future.GetCallback());
  EXPECT_TRUE(can_enroll_future.Get());

  base::test::TestFuture<bool> enroll_future;
  GetSyncService(0)->GetUserSettings()->EnrollInTrustedVault(
      enroll_future.GetCallback());
  ASSERT_TRUE(enroll_future.Get());

  // Both Client 0 and pre-enrolled Client 1 must transition to
  // `kTrustedVaultPassphrase` with zero user interaction on Client 1.
  EXPECT_TRUE(
      PassphraseTypeChecker(GetSyncService(0),
                            syncer::PassphraseType::kTrustedVaultPassphrase)
          .Wait());
  EXPECT_TRUE(
      PassphraseTypeChecker(GetSyncService(1),
                            syncer::PassphraseType::kTrustedVaultPassphrase)
          .Wait());

  // Verify bidirectional E2EE password sync after enrollment.
  const password_manager::PasswordForm password_form2 =
      passwords_helper::CreateTestPasswordForm(2, GetPasswordStoreType());
  const password_manager::PasswordForm password_form3 =
      passwords_helper::CreateTestPasswordForm(3, GetPasswordStoreType());
  GetPasswordStore(0)->AddLogin(
      password_manager::FromPasswordForm(password_form2));
  GetPasswordStore(1)->AddLogin(
      password_manager::FromPasswordForm(password_form3));
  EXPECT_TRUE(SamePasswordFormsChecker(GetPasswordStoreType()).Wait());
  EXPECT_FALSE(
      GetSyncService(0)->GetUserSettings()->IsTrustedVaultKeyRequired());
  EXPECT_FALSE(
      GetSyncService(1)->GetUserSettings()->IsTrustedVaultKeyRequired());
  EXPECT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));
  EXPECT_TRUE(GetSyncService(1)->GetActiveDataTypes().Has(syncer::PASSWORDS));
  EXPECT_EQ(passwords_helper::GetPasswordCount(0, GetPasswordStoreType()), 3);
  EXPECT_EQ(passwords_helper::GetPasswordCount(1, GetPasswordStoreType()), 3);
}

IN_PROC_BROWSER_TEST_P(
    TwoClientNigoriSyncTest,
    ShouldRequireTrustedVaultKeysOnLateJoiningClientAfterEnrollment) {
  ASSERT_EQ(server_type(), IN_PROCESS_FAKE_SERVER);

  // `FakeSecurityDomainsServer` has no pre-configured Gaia password public key;
  // seed a synthetic key pair so `DownloadGaiaPasswordPublicKey()` succeeds and
  // the test can unwrap the rotated key for Client 1.
  std::unique_ptr<trusted_vault::SecureBoxKeyPair> gaia_password_key_pair =
      trusted_vault::SecureBoxKeyPair::GenerateRandom();
  security_domains_server()->SetGaiaPasswordPublicKey(
      gaia_password_key_pair->public_key().ExportToBytes());

  ASSERT_TRUE(SetupClients());

  // Set up only Client 0 first, save an initial password, and silently enroll
  // Client 0 in Trusted Vault encryption before Client 1 ever signs in.
  ASSERT_TRUE(SetupSingleClient(0));
  ASSERT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/1,
                  /*expected_trusted_vault_key=*/
                  trusted_vault::GetConstantTrustedVaultKey(),
                  security_domains_server())
                  .Wait());
  ASSERT_TRUE(WaitForTrustedVaultIdle(0));

  const KeyParamsForTesting keystore_key_params =
      KeystoreKeyParamsForTesting(GetFakeServer()->GetKeystoreKeys().back());
  const password_manager::PasswordForm password_form1 =
      passwords_helper::CreateTestPasswordForm(1, GetPasswordStoreType());
  GetPasswordStore(0)->AddLogin(
      password_manager::FromPasswordForm(password_form1));
  ASSERT_TRUE(
      ServerPasswordsEqualityChecker(GetFakeServer(), {password_form1},
                                     keystore_key_params.password,
                                     keystore_key_params.derivation_params)
          .Wait());

  base::test::TestFuture<bool> enroll_future;
  GetSyncService(0)->GetUserSettings()->EnrollInTrustedVault(
      enroll_future.GetCallback());
  ASSERT_TRUE(enroll_future.Get());
  ASSERT_TRUE(
      ServerPassphraseTypeChecker(
          GetFakeServer(), syncer::PassphraseType::kTrustedVaultPassphrase)
          .Wait());

  const std::optional<std::vector<std::vector<uint8_t>>>
      all_trusted_vault_keys = security_domains_server()->UnwrapKeysForMember(
          trusted_vault::SecurityDomainId::kChromeSync,
          *gaia_password_key_pair);
  ASSERT_THAT(all_trusted_vault_keys, Optional(SizeIs(2)));
  const std::vector<uint8_t>& rotated_key = all_trusted_vault_keys->back();
  const int last_key_version = security_domains_server()->GetCurrentEpoch(
      trusted_vault::SecurityDomainId::kChromeSync);
  const KeyParamsForTesting rotated_key_params =
      TrustedVaultKeyParamsForTesting(rotated_key);
  ASSERT_TRUE(
      ServerPasswordsEqualityChecker(GetFakeServer(), {password_form1},
                                     rotated_key_params.password,
                                     rotated_key_params.derivation_params)
          .Wait());

  // Sign in on late-joining Client 1, which was not pre-enrolled before the
  // key rotation and therefore cannot silently recover `rotated_key`.
  ASSERT_TRUE(SetupSingleClient(1));
  ASSERT_TRUE(
      PassphraseTypeChecker(GetSyncService(1),
                            syncer::PassphraseType::kTrustedVaultPassphrase)
          .Wait());
  ASSERT_TRUE(TrustedVaultKeyRequiredStateChecker(GetSyncService(1),
                                                  /*desired_state=*/true)
                  .Wait());
  EXPECT_TRUE(
      GetSyncService(1)->GetUserSettings()->IsTrustedVaultKeyRequired());
  EXPECT_FALSE(GetSyncService(1)->GetActiveDataTypes().Has(syncer::PASSWORDS));
  EXPECT_EQ(passwords_helper::GetPasswordCount(1, GetPasswordStoreType()), 0);

  // Supplying the Trusted Vault keys to Client 1 resolves the pending keys
  // state, registers Client 1's physical device, activates `PASSWORDS`, and
  // resumes bidirectional password sync.
  GetSyncTrustedVaultClient(1)->StoreKeys(
      GetSyncService(1)->GetAccountInfo().gaia, *all_trusted_vault_keys,
      last_key_version,
      /*trigger=*/std::nullopt);
  EXPECT_TRUE(TrustedVaultKeyRequiredStateChecker(GetSyncService(1),
                                                  /*desired_state=*/false)
                  .Wait());
  EXPECT_FALSE(
      GetSyncService(1)->GetUserSettings()->IsTrustedVaultKeyRequired());
  EXPECT_TRUE(PasswordSyncActiveChecker(GetSyncService(1)).Wait());
  EXPECT_TRUE(SamePasswordFormsChecker(GetPasswordStoreType()).Wait());
  EXPECT_EQ(passwords_helper::GetPasswordCount(1, GetPasswordStoreType()), 1);

  const password_manager::PasswordForm password_form2 =
      passwords_helper::CreateTestPasswordForm(2, GetPasswordStoreType());
  GetPasswordStore(1)->AddLogin(
      password_manager::FromPasswordForm(password_form2));
  EXPECT_TRUE(SamePasswordFormsChecker(GetPasswordStoreType()).Wait());
  EXPECT_EQ(passwords_helper::GetPasswordCount(0, GetPasswordStoreType()), 2);
  EXPECT_TRUE(ServerPasswordsEqualityChecker(
                  GetFakeServer(), {password_form1, password_form2},
                  rotated_key_params.password,
                  rotated_key_params.derivation_params)
                  .Wait());
  // Expect 3 members: Client 0's physical device, the Gaia password recovery
  // factor, and Client 1's physical device.
  EXPECT_TRUE(
      FakeSecurityDomainsServerMemberStatusChecker(
          /*expected_member_count=*/3, rotated_key, security_domains_server())
          .Wait());
  EXPECT_FALSE(security_domains_server()->ReceivedInvalidRequest());
}

}  // namespace
