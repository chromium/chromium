// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_backend.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/trusted_vault/enrollment_handler.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/legacy_standalone_trusted_vault_storage.h"
#include "components/trusted_vault/legacy_standalone_trusted_vault_storage_adapter.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/test/legacy_fake_file_access.h"
#include "components/trusted_vault/test/mock_trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_crypto.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_throttling_connection_impl.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {

namespace {

using testing::_;
using testing::ByMove;
using testing::ElementsAre;
using testing::Eq;
using testing::Ge;
using testing::IsEmpty;
using testing::IsNull;
using testing::Mock;
using testing::Ne;
using testing::NotNull;
using testing::Return;
using testing::SaveArg;
using testing::SizeIs;

MATCHER_P(MatchTrustedVaultKeyAndVersions, expected, "") {
  const auto* trusted_vault_keys =
      std::get_if<std::vector<TrustedVaultKeyAndVersion>>(&arg);
  if (!trusted_vault_keys) {
    *result_listener << "does not hold a vector of TrustedVaultKeyAndVersion";
    return false;
  }
  return testing::ExplainMatchResult(*trusted_vault_keys, expected,
                                     result_listener);
}

MATCHER_P(KeyMaterialEq, expected, "") {
  const std::string& key_material = arg.key_material();
  const std::vector<uint8_t> key_material_as_bytes =
      ProtoStringToBytes(key_material);
  return key_material_as_bytes == expected;
}

MATCHER_P2(TrustedVaultKeyAndVersionEq, expected_key, expected_version, "") {
  const TrustedVaultKeyAndVersion& key_and_version = arg;
  return key_and_version.key == expected_key &&
         key_and_version.version == expected_version;
}

MATCHER_P(PublicKeyWhenExportedEq, expected, "") {
  const SecureBoxPublicKey& actual_public_key = arg;
  return actual_public_key.ExportToBytes() == expected;
}

CoreAccountInfo MakeAccountInfoWithGaiaId(const std::string& gaia_id) {
  CoreAccountInfo account_info;
  account_info.gaia = GaiaId(gaia_id);
  return account_info;
}

trusted_vault_pb::LocalDomainsData MakeLocalDataWithCachedGpmPin(
    const CoreAccountInfo& account) {
  trusted_vault_pb::LocalDomainsData data;
  auto* user = data.add_user();
  user->set_gaia_id(account.gaia.ToString());
  auto* pin = user->mutable_gpm_pin_data();
  pin->set_scrypt_hash(std::string(HashedGpmPin::kScryptHashSize, 'p'));
  pin->set_hash_salt("pin_salt");
  pin->set_hash_difficulty(16384);
  pin->set_pin_form(trusted_vault_pb::GpmPinData::SIX_DIGITS);
  pin->set_failed_attempts(1);
  return data;
}

class MockDelegate : public StandaloneTrustedVaultBackend::Delegate {
 public:
  MockDelegate() = default;
  ~MockDelegate() override = default;
  MOCK_METHOD(void,
              NotifyVaultKeysChanged,
              (SecurityDomainId,
               std::optional<TrustedVaultUserActionTriggerForUMA>),
              (override));
  MOCK_METHOD(void,
              NotifyRecoverabilityDegradedChanged,
              (SecurityDomainId),
              (override));
};

class FakeLocalRecoveryFactor : public LocalRecoveryFactor {
 public:
  FakeLocalRecoveryFactor(StandaloneTrustedVaultStorage* storage,
                          TrustedVaultThrottlingConnection* connection,
                          CoreAccountInfo account)
      : storage_(storage), connection_(connection), account_(account) {}
  FakeLocalRecoveryFactor(const FakeLocalRecoveryFactor&) = delete;
  FakeLocalRecoveryFactor& operator=(const FakeLocalRecoveryFactor&) = delete;
  ~FakeLocalRecoveryFactor() override = default;

  LocalRecoveryFactorType GetRecoveryFactorType() const override {
    return LocalRecoveryFactorType::kPhysicalDevice;
  }

  void AttemptRecovery(SecurityDomainId security_domain_id,
                       AttemptRecoveryCallback callback) override {
    CHECK(connection_);
    CHECK(!recovery_callbacks_.contains(security_domain_id));
    attempt_recovery_was_called_ = true;

    if (!IsRegistered(security_domain_id)) {
      std::move(callback).Run(security_domain_id, RecoveryStatus::kFailure,
                              /*new_vault_keys=*/{},
                              /*last_vault_key_version=*/0);
      return;
    }
    if (connection_->AreRequestsThrottled(account_, security_domain_id)) {
      std::move(callback).Run(security_domain_id, RecoveryStatus::kFailure,
                              /*new_vault_keys=*/{},
                              /*last_vault_key_version=*/0);
      return;
    }

    recovery_callbacks_[security_domain_id] = std::move(callback);
  }

  bool IsRegistered(SecurityDomainId security_domain_id) override {
    // Clearing domain data in storage resets registration for all factors,
    // while `is_registered_` tracks per-instance state so multiple fake factors
    // sharing `kPhysicalDevice` can still register independently.
    if (!storage_->IsRecoveryFactorRegistered(account_.gaia, security_domain_id,
                                              GetRecoveryFactorType())) {
      is_registered_[security_domain_id] = false;
      return false;
    }
    return is_registered_[security_domain_id];
  }

  void MarkAsNotRegistered(SecurityDomainId security_domain_id) override {
    is_registered_[security_domain_id] = false;
  }

  TrustedVaultRecoveryFactorRegistrationStateForUMA MaybeRegister(
      SecurityDomainId security_domain_id,
      RegisterCallback callback) override {
    CHECK(connection_);
    maybe_register_called_domains_.insert(security_domain_id);

    if (IsRegistered(security_domain_id)) {
      std::move(callback).Run(
          security_domain_id,
          TrustedVaultRegistrationStatus::kRegistrationNotAttempted, 0, false);
      return TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kAlreadyRegisteredV1;
    }
    if (storage_->GetLastRegistrationReturnedLocalDataObsolete(
            account_.gaia, security_domain_id)) {
      std::move(callback).Run(
          security_domain_id,
          TrustedVaultRegistrationStatus::kRegistrationNotAttempted, 0, false);
      return TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kLocalKeysAreStale;
    }
    if (connection_->AreRequestsThrottled(account_, security_domain_id)) {
      std::move(callback).Run(
          security_domain_id,
          TrustedVaultRegistrationStatus::kRegistrationNotAttempted, 0, false);
      return TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kThrottledClientSide;
    }

    CancelOngoingRegistrations(security_domain_id);

    register_callbacks_[security_domain_id] = base::BindOnce(
        base::BindLambdaForTesting([this](RegisterCallback cb,
                                          SecurityDomainId domain,
                                          TrustedVaultRegistrationStatus status,
                                          int key_version,
                                          bool had_local_keys) {
          if (status == TrustedVaultRegistrationStatus::kSuccess ||
              status == TrustedVaultRegistrationStatus::kAlreadyRegistered) {
            is_registered_[domain] = true;
            storage_->SetRecoveryFactorRegistered(
                account_.gaia, domain, GetRecoveryFactorType(), true);
          }
          if (status == TrustedVaultRegistrationStatus::kLocalDataObsolete) {
            storage_->SetLastRegistrationReturnedLocalDataObsolete(
                account_.gaia, domain, true);
          }
          std::move(cb).Run(domain, status, key_version, had_local_keys);
        }),
        std::move(callback));

    if (key_pair_exists_[security_domain_id]) {
      return TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kAttemptingRegistrationWithExistingKeyPair;
    } else {
      key_pair_exists_[security_domain_id] = true;
      return TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kAttemptingRegistrationWithNewKeyPair;
    }
  }

  void CancelOngoingRegistrations(
      SecurityDomainId security_domain_id) override {
    auto it = register_callbacks_.find(security_domain_id);
    if (it != register_callbacks_.end()) {
      RegisterCallback old_cb = std::move(it->second);
      register_callbacks_.erase(it);
      std::move(old_cb).Run(
          security_domain_id,
          TrustedVaultRegistrationStatus::kRegistrationCancelled,
          /*key_version=*/0, /*had_local_keys=*/false);
    }
  }

  bool HasOngoingRegistration(SecurityDomainId security_domain_id) const {
    return register_callbacks_.contains(security_domain_id);
  }

  bool AttemptRecoveryWasCalled() const { return attempt_recovery_was_called_; }

  bool MaybeRegisterWasCalled() const {
    return !maybe_register_called_domains_.empty();
  }

  bool MaybeRegisterWasCalled(SecurityDomainId security_domain_id) const {
    return maybe_register_called_domains_.contains(security_domain_id);
  }

  void ExpectAttemptRecoveryAndRunCallback(
      RecoveryStatus status,
      const std::vector<std::vector<uint8_t>>& new_vault_keys,
      int last_vault_key_version,
      SecurityDomainId security_domain_id = SecurityDomainId::kChromeSync) {
    auto it = recovery_callbacks_.find(security_domain_id);
    ASSERT_TRUE(it != recovery_callbacks_.end());
    AttemptRecoveryCallback cb = std::move(it->second);
    recovery_callbacks_.erase(it);
    std::move(cb).Run(security_domain_id, status, new_vault_keys,
                      last_vault_key_version);
  }

  void ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus status,
      int key_version,
      bool had_local_keys,
      SecurityDomainId security_domain_id = SecurityDomainId::kChromeSync) {
    auto it = register_callbacks_.find(security_domain_id);
    ASSERT_TRUE(it != register_callbacks_.end());
    RegisterCallback cb = std::move(it->second);
    register_callbacks_.erase(it);
    std::move(cb).Run(security_domain_id, status, key_version, had_local_keys);
  }

  void SetStorage(StandaloneTrustedVaultStorage* storage) {
    storage_ = storage;
  }

  void SetConnection(TrustedVaultThrottlingConnection* new_connection) {
    connection_ = new_connection;
  }

  void ResetCallInfo() {
    recovery_callbacks_.clear();
    register_callbacks_.clear();
    attempt_recovery_was_called_ = false;
    maybe_register_called_domains_.clear();
  }

 private:
  raw_ptr<StandaloneTrustedVaultStorage> storage_;
  raw_ptr<TrustedVaultThrottlingConnection> connection_;
  const CoreAccountInfo account_;

  base::flat_map<SecurityDomainId, bool> is_registered_;
  base::flat_map<SecurityDomainId, bool> key_pair_exists_;
  bool attempt_recovery_was_called_ = false;
  base::flat_set<SecurityDomainId> maybe_register_called_domains_;
  base::flat_map<SecurityDomainId, AttemptRecoveryCallback> recovery_callbacks_;
  base::flat_map<SecurityDomainId, RegisterCallback> register_callbacks_;
};

// The LocalRecoveryFactor created by TestLocalRecoveryFactorsFactory below is
// destroyed every time the primary account of StandaloneTrustedVaultBackend is
// changed. However, for testing, we want to keep state in
// FakeLocalRecoveryFactor across those events. Thus, this class is introduced -
// it can repeatedly be re-created while still pointing to the same
// FakeLocalRecoveryFactor instance.
class ForwardingLocalRecoveryFactor : public LocalRecoveryFactor {
 public:
  explicit ForwardingLocalRecoveryFactor(raw_ptr<LocalRecoveryFactor> delegate)
      : delegate_(delegate) {
    CHECK(delegate_);
  }
  ForwardingLocalRecoveryFactor(const ForwardingLocalRecoveryFactor&) = delete;
  ForwardingLocalRecoveryFactor& operator=(
      const ForwardingLocalRecoveryFactor&) = delete;
  ~ForwardingLocalRecoveryFactor() override = default;

  LocalRecoveryFactorType GetRecoveryFactorType() const override {
    return delegate_->GetRecoveryFactorType();
  }
  void AttemptRecovery(SecurityDomainId security_domain_id,
                       AttemptRecoveryCallback callback) override {
    delegate_->AttemptRecovery(security_domain_id, std::move(callback));
  }
  bool IsRegistered(SecurityDomainId security_domain_id) override {
    return delegate_->IsRegistered(security_domain_id);
  }
  void MarkAsNotRegistered(SecurityDomainId security_domain_id) override {
    delegate_->MarkAsNotRegistered(security_domain_id);
  }
  TrustedVaultRecoveryFactorRegistrationStateForUMA MaybeRegister(
      SecurityDomainId security_domain_id,
      RegisterCallback callback) override {
    return delegate_->MaybeRegister(security_domain_id, std::move(callback));
  }
  void CancelOngoingRegistrations(
      SecurityDomainId security_domain_id) override {
    delegate_->CancelOngoingRegistrations(security_domain_id);
  }

 private:
  raw_ptr<LocalRecoveryFactor> delegate_;
};

class TestLocalRecoveryFactorsFactory
    : public StandaloneTrustedVaultBackend::LocalRecoveryFactorsFactory {
 public:
  explicit TestLocalRecoveryFactorsFactory(size_t num_local_recovery_factors)
      : num_local_recovery_factors_(num_local_recovery_factors) {
    CHECK(num_local_recovery_factors_ > 0);
  }
  TestLocalRecoveryFactorsFactory(const TestLocalRecoveryFactorsFactory&) =
      delete;
  TestLocalRecoveryFactorsFactory& operator=(
      const TestLocalRecoveryFactorsFactory&) = delete;
  ~TestLocalRecoveryFactorsFactory() override = default;

  std::vector<std::unique_ptr<LocalRecoveryFactor>> CreateLocalRecoveryFactors(
      StandaloneTrustedVaultStorage* storage,
      TrustedVaultThrottlingConnection* connection,
      const CoreAccountInfo& account) override {
    std::vector<FakeLocalRecoveryFactor*> fake_recovery_factors =
        GetOrCreateRecoveryFactors(storage, connection, account);

    std::vector<std::unique_ptr<LocalRecoveryFactor>> local_recovery_factors;
    for (auto* fake_recovery_factor : fake_recovery_factors) {
      fake_recovery_factor->ResetCallInfo();
      local_recovery_factors.emplace_back(
          std::make_unique<ForwardingLocalRecoveryFactor>(
              fake_recovery_factor));
    }
    return local_recovery_factors;
  }

  std::map<std::optional<GaiaId>,
           std::vector<std::unique_ptr<FakeLocalRecoveryFactor>>>
  GetRecoveryFactors() {
    return std::move(recovery_factors_);
  }

  void SetRecoveryFactors(
      StandaloneTrustedVaultStorage* new_storage,
      TrustedVaultThrottlingConnection* new_connection,
      std::map<std::optional<GaiaId>,
               std::vector<std::unique_ptr<FakeLocalRecoveryFactor>>>&&
          recovery_factors) {
    recovery_factors_ = std::move(recovery_factors);
    // Storage and the connection might have changed, make sure to update all
    // fake recovery factors to point to the new ones.
    for (auto& user_recovery_factors : recovery_factors_) {
      for (auto& recovery_factor : user_recovery_factors.second) {
        recovery_factor->SetStorage(new_storage);
        recovery_factor->SetConnection(new_connection);
      }
    }
  }

  std::vector<FakeLocalRecoveryFactor*> GetOrCreateRecoveryFactors(
      StandaloneTrustedVaultStorage* storage,
      TrustedVaultThrottlingConnection* connection,
      const CoreAccountInfo& account) {
    if (!recovery_factors_.contains(account.gaia)) {
      std::vector<std::unique_ptr<FakeLocalRecoveryFactor>> recovery_factors;
      for (size_t i = 0; i < num_local_recovery_factors_; ++i) {
        recovery_factors.emplace_back(std::make_unique<FakeLocalRecoveryFactor>(
            storage, connection, account));
      }
      recovery_factors_.emplace(account.gaia, std::move(recovery_factors));
    }

    std::vector<FakeLocalRecoveryFactor*> ret;
    for (const auto& it : recovery_factors_[account.gaia]) {
      ret.push_back(it.get());
    }
    return ret;
  }

 private:
  const size_t num_local_recovery_factors_;
  std::map<std::optional<GaiaId>,
           std::vector<std::unique_ptr<FakeLocalRecoveryFactor>>>
      recovery_factors_;
};

class MockEnrollmentHandler : public EnrollmentHandler {
 public:
  MockEnrollmentHandler() = default;
  MockEnrollmentHandler(const MockEnrollmentHandler&) = delete;
  MockEnrollmentHandler& operator=(const MockEnrollmentHandler&) = delete;
  ~MockEnrollmentHandler() override = default;

  // EnrollmentHandler:
  MOCK_METHOD(void, CanEnroll, (CanEnrollCallback), (override));
  MOCK_METHOD(void, Enroll, (EnrollCallback), (override));

  base::WeakPtr<MockEnrollmentHandler> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  // `StandaloneTrustedVaultBackend` owns `MockEnrollmentHandler` and destroys
  // it on primary account changes (and before `enrollment_handler_factory_` on
  // teardown), so `TestEnrollmentHandlerFactory` tracks active mocks via
  // `WeakPtr` rather than `raw_ptr`.
  base::WeakPtrFactory<MockEnrollmentHandler> weak_ptr_factory_{this};
};

class TestEnrollmentHandlerFactory
    : public StandaloneTrustedVaultBackend::EnrollmentHandlerFactory {
 public:
  TestEnrollmentHandlerFactory() = default;
  TestEnrollmentHandlerFactory(const TestEnrollmentHandlerFactory&) = delete;
  TestEnrollmentHandlerFactory& operator=(const TestEnrollmentHandlerFactory&) =
      delete;
  ~TestEnrollmentHandlerFactory() override = default;

  // StandaloneTrustedVaultBackend::EnrollmentHandlerFactory:
  std::unique_ptr<EnrollmentHandler> CreateEnrollmentHandler(
      SecurityDomainId security_domain,
      const CoreAccountInfo& primary_account,
      KeyStorage* storage,
      TrustedVaultConnection* connection) override {
    CHECK(storage);
    CHECK(connection);
    switch (security_domain) {
      case SecurityDomainId::kChromeSync: {
        auto handler =
            std::make_unique<testing::StrictMock<MockEnrollmentHandler>>();
        handlers_[security_domain] = handler->GetWeakPtr();
        return handler;
      }
      case SecurityDomainId::kPasskeys:
        return nullptr;
    }
    NOTREACHED();
  }

  MockEnrollmentHandler* GetHandler(SecurityDomainId security_domain) {
    auto it = handlers_.find(security_domain);
    return it != handlers_.end() ? it->second.get() : nullptr;
  }

 private:
  base::flat_map<SecurityDomainId, base::WeakPtr<MockEnrollmentHandler>>
      handlers_;
};

class StandaloneTrustedVaultBackendTest : public testing::Test {
 public:
  StandaloneTrustedVaultBackendTest() { ResetBackend(); }

  ~StandaloneTrustedVaultBackendTest() override = default;

  void ResetBackend() {
    ResetBackend(std::make_unique<
                 testing::NiceMock<MockTrustedVaultThrottlingConnection>>());
  }

  void ResetBackend(
      std::unique_ptr<testing::NiceMock<MockTrustedVaultThrottlingConnection>>
          connection) {
    auto file_access = std::make_unique<FakeLocalDomainsStorageFileAccess>();
    if (file_access_) {
      // We only want to reset the backend, not the underlying faked file.
      file_access->SetStoredLocalDomainsData(
          file_access_->GetStoredLocalDomainsData());
    }
    file_access_ = file_access.get();
    auto storage =
        LocalDomainsStorage::CreateForTesting(std::move(file_access));
    storage_ = storage.get();

    auto delegate = std::make_unique<testing::NiceMock<MockDelegate>>();

    auto local_recovery_factors_factory =
        std::make_unique<TestLocalRecoveryFactorsFactory>(
            num_local_recovery_factors_);
    if (local_recovery_factors_factory_) {
      // We only want to reset the backend, not the underlying faked recovery
      // factors incl. their state.
      local_recovery_factors_factory->SetRecoveryFactors(
          storage_, connection.get(),
          local_recovery_factors_factory_->GetRecoveryFactors());
    }
    local_recovery_factors_factory_ = local_recovery_factors_factory.get();

    auto enrollment_handler_factory =
        std::make_unique<TestEnrollmentHandlerFactory>();
    enrollment_handler_factory_ = enrollment_handler_factory.get();

    connection_ = connection.get();
    delegate_ = delegate.get();

    backend_ = StandaloneTrustedVaultBackend::CreateForTesting(
        std::move(storage), std::move(delegate), std::move(connection),
        std::move(local_recovery_factors_factory),
        std::move(enrollment_handler_factory));
    backend_->ReadDataFromDisk();
  }

  // Sets the number of local recovery factors to create during tests.
  // Note: This only takes effect when ResetBackend() is called.
  void SetNumLocalRecoveryFactors(size_t num_local_recovery_factors) {
    num_local_recovery_factors_ = num_local_recovery_factors;
  }

  LocalDomainsStorage* storage() { return storage_; }

  FakeLocalDomainsStorageFileAccess* file_access() { return file_access_; }

  MockDelegate* delegate() { return delegate_; }

  MockTrustedVaultThrottlingConnection* connection() { return connection_; }

  MockEnrollmentHandler* GetEnrollmentHandler(
      SecurityDomainId security_domain) {
    return enrollment_handler_factory_->GetHandler(security_domain);
  }

  std::vector<FakeLocalRecoveryFactor*> GetOrCreateRecoveryFactors(
      const CoreAccountInfo& account) {
    return local_recovery_factors_factory_->GetOrCreateRecoveryFactors(
        storage_, connection_, account);
  }

  // Shorthand to get/create the first recovery factor.
  FakeLocalRecoveryFactor* GetOrCreateRecoveryFactor(
      const CoreAccountInfo& account) {
    return GetOrCreateRecoveryFactors(account)[0];
  }

  std::string GetRecoveryFactorTypeForUMA(
      FakeLocalRecoveryFactor* recovery_factor) {
    return GetLocalRecoveryFactorNameForUma(
        recovery_factor->GetRecoveryFactorType());
  }

  StandaloneTrustedVaultBackend* backend() { return backend_.get(); }

  SecurityDomainId security_domain_id() const {
    return SecurityDomainId::kChromeSync;
  }

  std::string security_domain_name_for_uma() const {
    return GetSecurityDomainNameForUma(security_domain_id());
  }

  void SetPrimaryAccountWithUnknownAuthError(
      std::optional<CoreAccountInfo> primary_account) {
    backend_->SetPrimaryAccount(
        primary_account,
        StandaloneTrustedVaultBackend::RefreshTokenErrorState::kUnknown);
  }

  // Stores |vault_keys| and mimics successful recovery factor registration
  // (using the FakeRecoveryFactor).
  void StoreKeysAndMimicRecoveryFactorRegistration(
      const std::vector<std::vector<uint8_t>>& vault_keys,
      int last_vault_key_version,
      CoreAccountInfo account_info) {
    DCHECK(!vault_keys.empty());
    backend_->StoreKeys(account_info.gaia, security_domain_id(), vault_keys,
                        last_vault_key_version);

    // Setting the primary account will trigger recovery factor registration.
    SetPrimaryAccountWithUnknownAuthError(account_info);

    // Pretend that the registration completed successfully.
    for (auto* recovery_factor : GetOrCreateRecoveryFactors(account_info)) {
      recovery_factor->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kSuccess, last_vault_key_version,
          true);
    }

    // Reset primary account.
    SetPrimaryAccountWithUnknownAuthError(/*primary_account=*/std::nullopt);
  }

 private:
  size_t num_local_recovery_factors_ = 1;
  std::unique_ptr<StandaloneTrustedVaultBackend> backend_;
  raw_ptr<LocalDomainsStorage> storage_ = nullptr;
  raw_ptr<FakeLocalDomainsStorageFileAccess> file_access_ = nullptr;
  raw_ptr<testing::NiceMock<MockDelegate>> delegate_ = nullptr;
  raw_ptr<testing::NiceMock<MockTrustedVaultThrottlingConnection>> connection_ =
      nullptr;
  raw_ptr<TestLocalRecoveryFactorsFactory> local_recovery_factors_factory_;
  raw_ptr<TestEnrollmentHandlerFactory> enrollment_handler_factory_ = nullptr;
};

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldInvokeGetIsRecoverabilityDegradedCallbackImmediately) {
  // The TaskEnvironment is needed because this test initializes the handler,
  // which works with time.
  base::test::SingleThreadTaskEnvironment environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  TrustedVaultConnection::DownloadSecurityDomainStateCallback state_cb;
  EXPECT_CALL(*connection(), DownloadSecurityDomainState)
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    TrustedVaultConnection::DownloadSecurityDomainStateCallback
                        callback) {
        state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  base::MockCallback<base::OnceCallback<void(bool)>> cb;
  // The callback should be invoked because GetIsRecoverabilityDegraded() is
  // called with the current primary account.
  EXPECT_CALL(cb, Run(true));
  backend()->GetIsRecoverabilityDegraded(kAccountInfo, security_domain_id(),
                                         cb.Get());
  ASSERT_FALSE(state_cb.is_null());
  std::move(state_cb).Run(SecurityDomainState{
      .recoverability_status = TrustedVaultRecoverabilityStatus::kDegraded});
  environment.FastForwardBy(base::Milliseconds(1));
}

TEST_F(
    StandaloneTrustedVaultBackendTest,
    ShouldDeferGetIsRecoverabilityDegradedCallbackUntilSetPrimaryAccountIsInvoked) {
  // TODO(crbug.com/40255601): looks like this test verifies scenario not
  // possible in prod anymore, remove it together with
  // |pending_get_is_recoverability_degraded_| logic.

  // The TaskEnvironment is needed because this test initializes the handler,
  // which works with time.
  base::test::SingleThreadTaskEnvironment environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  SetPrimaryAccountWithUnknownAuthError(MakeAccountInfoWithGaiaId("user1"));

  base::MockCallback<base::OnceCallback<void(bool)>> cb;
  // The callback should not be invoked because GetIsRecoverabilityDegraded()
  // and SetPrimaryAccount() are invoked with different accounts.
  EXPECT_CALL(cb, Run(_)).Times(0);
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user2");
  // This GetIsRecoverabilityDegraded() is corresponding to a late
  // SetPrimaryAccount(), in this case the callback should be deferred and
  // invoked when SetPrimaryAccount() is called.
  backend()->GetIsRecoverabilityDegraded(kAccountInfo, security_domain_id(),
                                         cb.Get());

  Mock::VerifyAndClearExpectations(&cb);

  TrustedVaultConnection::DownloadSecurityDomainStateCallback state_cb;
  EXPECT_CALL(*connection(), DownloadSecurityDomainState(
                                 Eq(kAccountInfo), Eq(security_domain_id()), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    TrustedVaultConnection::DownloadSecurityDomainStateCallback
                        callback) {
        state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  // The callback should be invoked on SetPrimaryAccount() since the last
  // GetIsRecoverabilityDegraded() was called with the same account.
  EXPECT_CALL(cb, Run(true));
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  ASSERT_FALSE(state_cb.is_null());
  std::move(state_cb).Run(SecurityDomainState{
      .recoverability_status = TrustedVaultRecoverabilityStatus::kDegraded});
  environment.FastForwardBy(base::Milliseconds(1));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldNotInvokeGetIsRecoverabilityDegradedCallback) {
  // TODO(crbug.com/40255601): looks like this test verifies scenario not
  // possible in prod anymore, remove it together with
  // |pending_get_is_recoverability_degraded_| logic.

  // The TaskEnvironment is needed because this test initializes the handler,
  // which works with time.
  base::test::SingleThreadTaskEnvironment environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  EXPECT_CALL(*connection(), DownloadSecurityDomainState).Times(0);
  base::MockCallback<base::OnceCallback<void(bool)>> cb;
  // The callback should not be invoked because GetIsRecoverabilityDegraded()
  // and SetPrimaryAccount() are invoked with different accounts.
  EXPECT_CALL(cb, Run(_)).Times(0);
  backend()->GetIsRecoverabilityDegraded(MakeAccountInfoWithGaiaId("user1"),
                                         security_domain_id(), cb.Get());

  SetPrimaryAccountWithUnknownAuthError(MakeAccountInfoWithGaiaId("user2"));
  environment.FastForwardBy(base::Milliseconds(1));
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldFetchEmptyKeys) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  // Callback should be called immediately.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback, Run(/*keys=*/IsEmpty()));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldReadAndFetchNonEmptyKeys) {
  const CoreAccountInfo kAccountInfo1 = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kAccountInfo2 = MakeAccountInfoWithGaiaId("user2");

  const std::vector<uint8_t> kKey1 = {0, 1, 2, 3, 4};
  const std::vector<uint8_t> kKey2 = {1, 2, 3, 4};
  const std::vector<uint8_t> kKey3 = {2, 3, 4};

  trusted_vault_pb::LocalDomainsData initial_data;
  trusted_vault_pb::UserDomainData* user_data1 = initial_data.add_user();
  trusted_vault_pb::UserDomainData* user_data2 = initial_data.add_user();
  user_data1->set_gaia_id(kAccountInfo1.gaia.ToString());
  user_data2->set_gaia_id(kAccountInfo2.gaia.ToString());
  trusted_vault_pb::DomainData* domain_data1 = user_data1->add_domain_data();
  domain_data1->set_domain_id(static_cast<int32_t>(security_domain_id()));
  domain_data1->add_vault_key()->set_key_material(kKey1.data(), kKey1.size());
  domain_data1->set_last_vault_key_version(1);
  trusted_vault_pb::DomainData* domain_data2 = user_data2->add_domain_data();
  domain_data2->set_domain_id(static_cast<int32_t>(security_domain_id()));
  domain_data2->add_vault_key()->set_key_material(kKey2.data(), kKey2.size());
  domain_data2->add_vault_key()->set_key_material(kKey3.data(), kKey3.size());
  domain_data2->set_last_vault_key_version(5);

  file_access()->SetStoredLocalDomainsData(initial_data);
  backend()->ReadDataFromDisk();

  // Keys should be fetched immediately for both accounts.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey1, 1))));
  backend()->FetchKeys(kAccountInfo1, security_domain_id(),
                       fetch_keys_callback.Get());
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey2, 4),
                                       TrustedVaultKeyAndVersion(kKey3, 5))));
  backend()->FetchKeys(kAccountInfo2, security_domain_id(),
                       fetch_keys_callback.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldFilterOutConstantKey) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user1");
  const std::vector<uint8_t> kKey = {1, 2, 3, 4};

  trusted_vault_pb::LocalDomainsData initial_data;
  trusted_vault_pb::UserDomainData* user_data = initial_data.add_user();
  user_data->set_gaia_id(kAccountInfo.gaia.ToString());
  trusted_vault_pb::DomainData* domain_data = user_data->add_domain_data();
  domain_data->set_domain_id(static_cast<int32_t>(security_domain_id()));
  domain_data->add_vault_key()->set_key_material(
      GetConstantTrustedVaultKey().data(), GetConstantTrustedVaultKey().size());
  domain_data->add_vault_key()->set_key_material(kKey.data(), kKey.size());
  domain_data->set_last_vault_key_version(101);

  file_access()->SetStoredLocalDomainsData(initial_data);
  backend()->ReadDataFromDisk();

  // Keys should be fetched immediately, constant key must be filtered out.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey, 101))));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldNotFilterOutConstantKeyIfNotFirst) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user1");
  const std::vector<uint8_t> kKey = {1, 2, 3, 4};

  trusted_vault_pb::LocalDomainsData initial_data;
  trusted_vault_pb::UserDomainData* user_data = initial_data.add_user();
  user_data->set_gaia_id(kAccountInfo.gaia.ToString());
  trusted_vault_pb::DomainData* domain_data = user_data->add_domain_data();
  domain_data->set_domain_id(static_cast<int32_t>(security_domain_id()));
  domain_data->add_vault_key()->set_key_material(kKey.data(), kKey.size());
  domain_data->add_vault_key()->set_key_material(
      GetConstantTrustedVaultKey().data(), GetConstantTrustedVaultKey().size());
  domain_data->set_last_vault_key_version(6);

  file_access()->SetStoredLocalDomainsData(initial_data);
  backend()->ReadDataFromDisk();

  // Only the first key (the one with the lowest epoch) can be a pre-enrollment
  // constant key, so a constant key at a later position must not be filtered
  // out.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(
                  TrustedVaultKeyAndVersion(kKey, 5),
                  TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(), 6))));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldStoreKeys) {
  const GaiaId kGaiaId1("user1");
  const GaiaId kGaiaId2("user2");
  const std::vector<uint8_t> kKey1 = {0, 1, 2, 3, 4};
  const std::vector<uint8_t> kKey2 = {1, 2, 3, 4};
  const std::vector<uint8_t> kKey3 = {2, 3, 4};
  const std::vector<uint8_t> kKey4 = {3, 4};

  const std::string store_keys_status_histogram =
      "TrustedVault.StoreKeysStatus." + security_domain_name_for_uma();

  {
    base::HistogramTester histogram_tester;
    EXPECT_CALL(*delegate(),
                NotifyVaultKeysChanged(security_domain_id(), Eq(std::nullopt)));
    backend()->StoreKeys(kGaiaId1, security_domain_id(), {kKey1},
                         /*last_key_version=*/7);
    EXPECT_CALL(*delegate(),
                NotifyVaultKeysChanged(
                    security_domain_id(),
                    Eq(TrustedVaultUserActionTriggerForUMA::kProfileMenu)));
    backend()->StoreKeys(kGaiaId2, security_domain_id(), {kKey2},
                         /*last_key_version=*/8,
                         TrustedVaultUserActionTriggerForUMA::kProfileMenu);
    Mock::VerifyAndClearExpectations(delegate());
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kNoPriorNonConstantKeys, 2);
  }

  // Storing the same keys again should clear the stale state without notifying
  // the delegate.
  ASSERT_TRUE(backend()->MarkLocalKeysAsStale(
      MakeAccountInfoWithGaiaId("user2"), security_domain_id()));
  ASSERT_TRUE(storage()->GetKeysMarkedAsStaleByConsumer(kGaiaId2,
                                                        security_domain_id()));
  {
    base::HistogramTester histogram_tester;
    EXPECT_CALL(*delegate(), NotifyVaultKeysChanged).Times(0);
    backend()->StoreKeys(kGaiaId2, security_domain_id(), {kKey2},
                         /*last_key_version=*/8,
                         TrustedVaultUserActionTriggerForUMA::kProfileMenu);
    Mock::VerifyAndClearExpectations(delegate());
    EXPECT_FALSE(storage()->GetKeysMarkedAsStaleByConsumer(
        kGaiaId2, security_domain_id()));
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kKeysUnchanged, 1);
  }

  // Keys for |kGaiaId2| overridden, so |kKey2| should be lost.
  {
    base::HistogramTester histogram_tester;
    EXPECT_CALL(*delegate(),
                NotifyVaultKeysChanged(
                    security_domain_id(),
                    Eq(TrustedVaultUserActionTriggerForUMA::kSettings)));
    backend()->StoreKeys(kGaiaId2, security_domain_id(), {kKey3, kKey4},
                         /*last_key_version=*/9,
                         TrustedVaultUserActionTriggerForUMA::kSettings);
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kDisjointKeys, 1);
  }

  // Read the content from storage.
  trusted_vault_pb::LocalDomainsData proto =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_THAT(proto.user_size(), Eq(2));
  EXPECT_THAT(storage()->GetVaultKeys(kGaiaId1, security_domain_id()),
              ElementsAre(kKey1));
  EXPECT_THAT(storage()->GetLastKeyVersion(kGaiaId1, security_domain_id()),
              Eq(7));
  EXPECT_THAT(storage()->GetVaultKeys(kGaiaId2, security_domain_id()),
              ElementsAre(kKey3, kKey4));
  EXPECT_THAT(storage()->GetLastKeyVersion(kGaiaId2, security_domain_id()),
              Eq(9));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldIgnoreStoreKeysWithEmptyGaiaId) {
  const std::vector<uint8_t> kKey = {0, 1, 2, 3, 4};

  EXPECT_CALL(*delegate(), NotifyVaultKeysChanged).Times(0);
  backend()->StoreKeys(GaiaId(), security_domain_id(), {kKey},
                       /*last_key_version=*/1);

  EXPECT_TRUE(storage()->GetVaultKeys(GaiaId(), security_domain_id()).empty());
  EXPECT_EQ(file_access()->GetStoredLocalDomainsData().user_size(), 0);
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldFetchPreviouslyStoredKeys) {
  const CoreAccountInfo kAccountInfo1 = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kAccountInfo2 = MakeAccountInfoWithGaiaId("user2");

  const std::vector<uint8_t> kKey1 = {0, 1, 2, 3, 4};
  const std::vector<uint8_t> kKey2 = {1, 2, 3, 4};
  const std::vector<uint8_t> kKey3 = {2, 3, 4};

  backend()->StoreKeys(kAccountInfo1.gaia, security_domain_id(), {kKey1},
                       /*last_key_version=*/1);
  backend()->StoreKeys(kAccountInfo2.gaia, security_domain_id(), {kKey2, kKey3},
                       /*last_key_version=*/3);

  // Reset the backend, which makes it re-read the data stored above.
  ResetBackend();

  // Keys should be fetched immediately for both accounts.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey1, 1))));
  backend()->FetchKeys(kAccountInfo1, security_domain_id(),
                       fetch_keys_callback.Get());
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey2, 2),
                                       TrustedVaultKeyAndVersion(kKey3, 3))));
  backend()->FetchKeys(kAccountInfo2, security_domain_id(),
                       fetch_keys_callback.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldFetchPreviouslyStoredKeysWithNullConnection) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");

  const std::vector<uint8_t> kKey = {0, 1, 2, 3, 4};

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kKey},
                       /*last_key_version=*/1);

  // Reset the backend without a connection, which makes it re-read the data
  // stored above.
  ResetBackend(/*connection=*/nullptr);

  // Keys should be fetched immediately.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey, 1))));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldDeleteNonPrimaryAccountKeys) {
  const CoreAccountInfo kAccountInfo1 = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kAccountInfo2 = MakeAccountInfoWithGaiaId("user2");

  const std::vector<uint8_t> kKey1 = {0, 1, 2, 3, 4};
  const std::vector<uint8_t> kKey2 = {1, 2, 3, 4};
  const std::vector<uint8_t> kKey3 = {2, 3, 4};

  backend()->StoreKeys(kAccountInfo1.gaia, security_domain_id(), {kKey1},
                       /*last_key_version=*/0);
  backend()->StoreKeys(kAccountInfo2.gaia, security_domain_id(), {kKey2, kKey3},
                       /*last_key_version=*/1);

  // Make sure that backend handles primary account changes prior
  // UpdateAccountsInCookieJarInfo() call.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo1);
  SetPrimaryAccountWithUnknownAuthError(/*primary_account=*/std::nullopt);

  // Keys should be removed immediately if account is not primary and not in
  // cookie jar.
  backend()->UpdateAccountsInCookieJarInfo(signin::AccountsInCookieJarInfo());

  // Keys should be removed from both in-memory and disk storages.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback, Run(/*keys=*/IsEmpty()));
  backend()->FetchKeys(kAccountInfo1, security_domain_id(),
                       fetch_keys_callback.Get());

  EXPECT_CALL(fetch_keys_callback, Run(/*keys=*/IsEmpty()));
  backend()->FetchKeys(kAccountInfo2, security_domain_id(),
                       fetch_keys_callback.Get());

  // Read the file from storage and verify that keys were removed.
  trusted_vault_pb::LocalDomainsData proto =
      file_access()->GetStoredLocalDomainsData();
  EXPECT_THAT(proto.user_size(), Eq(0));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldDeferPrimaryAccountKeysDeletion) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user1");
  const std::vector<uint8_t> kKey = {0, 1, 2, 3, 4};
  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kKey},
                       /*last_key_version=*/1);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // Keys should not be removed immediately.
  backend()->UpdateAccountsInCookieJarInfo(signin::AccountsInCookieJarInfo());
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey, 1))));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Reset primary account, keys should be deleted from both in-memory and disk
  // storage.
  SetPrimaryAccountWithUnknownAuthError(/*primary_account=*/std::nullopt);
  EXPECT_CALL(fetch_keys_callback, Run(/*keys=*/IsEmpty()));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Read the file from storage and verify that keys were removed.
  trusted_vault_pb::LocalDomainsData proto =
      file_access()->GetStoredLocalDomainsData();
  EXPECT_THAT(proto.user_size(), Eq(0));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldCompletePrimaryAccountKeysDeletionAfterRestart) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user1");
  const std::vector<uint8_t> kKey = {0, 1, 2, 3, 4};
  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kKey},
                       /*last_key_version=*/1);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // Keys should not be removed immediately.
  backend()->UpdateAccountsInCookieJarInfo(signin::AccountsInCookieJarInfo());
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(kKey, 1))));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Mimic browser restart and reset primary account. Don't use the default
  // connection, otherwise FetchKeys() below would perform a recovery factor
  // registration.
  ResetBackend(/*connection=*/nullptr);
  SetPrimaryAccountWithUnknownAuthError(/*primary_account=*/std::nullopt);

  EXPECT_CALL(fetch_keys_callback, Run(/*keys=*/IsEmpty()));
  backend()->SetPrimaryAccount(
      kAccountInfo,
      StandaloneTrustedVaultBackend::RefreshTokenErrorState::kUnknown);
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Read the file from storage and verify that keys were removed.
  trusted_vault_pb::LocalDomainsData proto =
      file_access()->GetStoredLocalDomainsData();
  EXPECT_THAT(proto.user_size(), Eq(0));
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldRegisterRecoveryFactors) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  // Setting the primary account will trigger recovery factor registration.
  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistrationState." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kAttemptingRegistrationWithNewKeyPair,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistered." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/false,
      /*expected_bucket_count=*/1);

  // Pretend that the registration completed successfully.
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, true);
  EXPECT_TRUE(GetOrCreateRecoveryFactor(kAccountInfo)
                  ->IsRegistered(security_domain_id()));
  histogram_tester.ExpectUniqueSample(
      /*name=*/"TrustedVault.RecoveryFactorRegistrationOutcome." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::kSuccess,
      /*expected_bucket_count=*/1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldHandleRecoveryFactorRegistrationNotAttempted) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  base::HistogramTester histogram_tester;
  base::MockCallback<base::OnceClosure> idle_callback;
  EXPECT_CALL(idle_callback, Run);
  backend()->WaitForIdleForTesting(idle_callback.Get());

  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kRegistrationNotAttempted, 0, false);

  // Outcome histogram should NOT be recorded for kRegistrationNotAttempted.
  histogram_tester.ExpectTotalCount(
      "TrustedVault.RecoveryFactorRegistrationOutcome." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*expected_count=*/0);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldHandleRecoveryFactorRegistrationCancelled) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  base::HistogramTester histogram_tester;
  base::MockCallback<base::OnceClosure> idle_callback;
  EXPECT_CALL(idle_callback, Run);
  backend()->WaitForIdleForTesting(idle_callback.Get());

  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kRegistrationCancelled, 0, false);

  // Outcome histogram should NOT be recorded for kRegistrationCancelled.
  histogram_tester.ExpectTotalCount(
      "TrustedVault.RecoveryFactorRegistrationOutcome." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*expected_count=*/0);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldClearDataAndAttemptRecoveryFactorRegistration) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<std::vector<uint8_t>> kInitialVaultKeys = {{1, 2, 3}};
  const int kInitialLastKeyVersion = 1;

  // Mimic fake recovery factor previously registered with some keys.
  StoreKeysAndMimicRecoveryFactorRegistration(
      kInitialVaultKeys, kInitialLastKeyVersion, kAccountInfo);

  // Set primary account to trigger immediate recovery factor registration
  // attempt upon reset.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // Clear data for |kAccountInfo|, keys should be removed and registration
  // attempt should be triggered.
  backend()->ClearLocalDataForAccount(kAccountInfo, security_domain_id());
  // Let the registration attempt fail, so the recovery attempt triggered below
  // returns with "not registered" immediately.
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kLocalDataObsolete,
          kInitialLastKeyVersion + 1, false);

  GetOrCreateRecoveryFactor(kAccountInfo)->ResetCallInfo();
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback, Run(/*keys=*/IsEmpty()));
  // Expect a recovery which fails because the fake recovery factor isn't
  // registered. This doesn't trigger a new registration attempt.
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  EXPECT_TRUE(
      GetOrCreateRecoveryFactor(kAccountInfo)->AttemptRecoveryWasCalled());
  EXPECT_FALSE(
      GetOrCreateRecoveryFactor(kAccountInfo)->MaybeRegisterWasCalled());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldClearLocalDataForDomainPreservingOtherDomainsAndRegisterFactor) {
  base::test::ScopedFeatureList scoped_feature_list(
      kTrustedVaultSharedRecoveryFactorsAndEncryption);

  const CoreAccountInfo kPrimaryAccount = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kOtherAccount = MakeAccountInfoWithGaiaId("user2");
  const std::vector<uint8_t> kSyncKey = {1, 2, 3};
  const std::vector<uint8_t> kPasskeysKey = {4, 5, 6};
  const std::vector<uint8_t> kOtherSyncKey = {7, 8, 9};
  constexpr int kSyncKeyVersion = 2;
  constexpr int kPasskeysKeyVersion = 5;
  constexpr int kServerConstantKeyVersion = 10;

  storage()->MutatePhysicalDeviceRecoveryFactorData(
      kPrimaryAccount.gaia, [](PhysicalDeviceRecoveryFactorData& data) {
        data.set_private_key_material("shared_device_private_key");
      });
  backend()->StoreKeys(kPrimaryAccount.gaia, SecurityDomainId::kChromeSync,
                       {kSyncKey}, kSyncKeyVersion);
  backend()->StoreKeys(kPrimaryAccount.gaia, SecurityDomainId::kPasskeys,
                       {kPasskeysKey}, kPasskeysKeyVersion);
  backend()->StoreKeys(kOtherAccount.gaia, SecurityDomainId::kChromeSync,
                       {kOtherSyncKey}, /*last_key_version=*/1);
  backend()->StoreKeys(kOtherAccount.gaia, SecurityDomainId::kPasskeys,
                       {kPasskeysKey}, kPasskeysKeyVersion);

  SetPrimaryAccountWithUnknownAuthError(kPrimaryAccount);
  FakeLocalRecoveryFactor* recovery_factor =
      GetOrCreateRecoveryFactor(kPrimaryAccount);
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, kSyncKeyVersion,
      /*had_local_keys=*/true, SecurityDomainId::kChromeSync);
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, kPasskeysKeyVersion,
      /*had_local_keys=*/true, SecurityDomainId::kPasskeys);
  recovery_factor->ResetCallInfo();

  EXPECT_CALL(*delegate(), NotifyVaultKeysChanged).Times(0);

  // Clearing a non-primary account's security domain clears only that domain
  // without triggering recovery factor registration for `kPrimaryAccount`.
  backend()->ClearLocalDataForAccount(kOtherAccount,
                                      SecurityDomainId::kChromeSync);
  EXPECT_THAT(storage()->GetVaultKeys(kOtherAccount.gaia,
                                      SecurityDomainId::kChromeSync),
              IsEmpty());
  EXPECT_THAT(
      storage()->GetVaultKeys(kOtherAccount.gaia, SecurityDomainId::kPasskeys),
      ElementsAre(kPasskeysKey));
  EXPECT_FALSE(recovery_factor->MaybeRegisterWasCalled());

  // Clearing `kChromeSync` for `kPrimaryAccount` preserves `kPasskeys` keys and
  // shared device key material while immediately triggering `MaybeRegister` for
  // `kChromeSync` only.
  backend()->ClearLocalDataForAccount(kPrimaryAccount,
                                      SecurityDomainId::kChromeSync);

  EXPECT_TRUE(
      recovery_factor->MaybeRegisterWasCalled(SecurityDomainId::kChromeSync));
  EXPECT_FALSE(
      recovery_factor->MaybeRegisterWasCalled(SecurityDomainId::kPasskeys));
  EXPECT_THAT(storage()->GetVaultKeys(kPrimaryAccount.gaia,
                                      SecurityDomainId::kChromeSync),
              IsEmpty());
  EXPECT_THAT(storage()->GetVaultKeys(kPrimaryAccount.gaia,
                                      SecurityDomainId::kPasskeys),
              ElementsAre(kPasskeysKey));
  EXPECT_EQ(storage()
                ->GetPhysicalDeviceRecoveryFactorData(kPrimaryAccount.gaia)
                .private_key_material(),
            "shared_device_private_key");
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      kPrimaryAccount.gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      kPrimaryAccount.gaia, SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice));

  // Completing pre-enrollment registration stores the constant key in
  // `kChromeSync` without touching `kPasskeys`.
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, kServerConstantKeyVersion,
      /*had_local_keys=*/false, SecurityDomainId::kChromeSync);
  EXPECT_THAT(storage()->GetVaultKeys(kPrimaryAccount.gaia,
                                      SecurityDomainId::kChromeSync),
              ElementsAre(GetConstantTrustedVaultKey()));
  EXPECT_THAT(storage()->GetVaultKeys(kPrimaryAccount.gaia,
                                      SecurityDomainId::kPasskeys),
              ElementsAre(kPasskeysKey));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldCancelRegistrationsAndResetRecoverabilityOnClear) {
  base::test::ScopedFeatureList scoped_feature_list{
      kTrustedVaultClearLocalStateOnReset};
  base::test::SingleThreadTaskEnvironment environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       /*last_key_version=*/1);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  FakeLocalRecoveryFactor* recovery_factor =
      GetOrCreateRecoveryFactor(kAccountInfo);
  ASSERT_TRUE(recovery_factor->HasOngoingRegistration(security_domain_id()));

  TrustedVaultConnection::DownloadSecurityDomainStateCallback state_cb;
  EXPECT_CALL(*connection(), DownloadSecurityDomainState(
                                 Eq(kAccountInfo), Eq(security_domain_id()), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    TrustedVaultConnection::DownloadSecurityDomainStateCallback
                        callback) {
        state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  backend()->GetIsRecoverabilityDegraded(kAccountInfo, security_domain_id(),
                                         base::DoNothing());
  ASSERT_FALSE(state_cb.is_null());
  std::move(state_cb).Run(SecurityDomainState{
      .recoverability_status = TrustedVaultRecoverabilityStatus::kDegraded});
  environment.FastForwardBy(base::Milliseconds(1));

  // Throttle subsequent registration attempts so `MaybeRegister()` returns
  // early after clearing, proving `ClearLocalDataForAccount()` cancels the
  // in-flight registration directly.
  ON_CALL(*connection(),
          AreRequestsThrottled(Eq(kAccountInfo), Eq(security_domain_id())))
      .WillByDefault(Return(true));
  EXPECT_CALL(*delegate(),
              NotifyRecoverabilityDegradedChanged(Eq(security_domain_id())));
  backend()->ClearLocalDataForAccount(kAccountInfo, security_domain_id());
  EXPECT_FALSE(recovery_factor->HasOngoingRegistration(security_domain_id()));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldResetDomainStateOnDisjointStoreKeys) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kTrustedVaultSharedRecoveryFactorsAndEncryption,
       kTrustedVaultClearLocalStateOnReset},
      {});
  base::test::SingleThreadTaskEnvironment environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  const CoreAccountInfo kPrimaryAccount = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kOtherAccount = MakeAccountInfoWithGaiaId("user2");
  const std::vector<uint8_t> kInitialSyncKey = {1, 2, 3};
  const std::vector<uint8_t> kResetSyncKey = {7, 8, 9};
  const std::vector<uint8_t> kPasskeysKey = {10, 11, 12};

  storage()->SetRecoveryFactorRegistered(
      kOtherAccount.gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice, true);
  backend()->StoreKeys(kOtherAccount.gaia, SecurityDomainId::kChromeSync,
                       {kInitialSyncKey}, /*last_key_version=*/1);

  backend()->StoreKeys(kPrimaryAccount.gaia, SecurityDomainId::kChromeSync,
                       {kInitialSyncKey}, /*last_key_version=*/1);
  backend()->StoreKeys(kPrimaryAccount.gaia, SecurityDomainId::kPasskeys,
                       {kPasskeysKey}, /*last_key_version=*/5);
  SetPrimaryAccountWithUnknownAuthError(kPrimaryAccount);
  FakeLocalRecoveryFactor* recovery_factor =
      GetOrCreateRecoveryFactor(kPrimaryAccount);
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, /*key_version=*/1,
      /*had_local_keys=*/true, SecurityDomainId::kChromeSync);
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, /*key_version=*/5,
      /*had_local_keys=*/true, SecurityDomainId::kPasskeys);
  ASSERT_TRUE(recovery_factor->IsRegistered(SecurityDomainId::kChromeSync));
  ASSERT_TRUE(recovery_factor->IsRegistered(SecurityDomainId::kPasskeys));

  TrustedVaultConnection::DownloadSecurityDomainStateCallback state_cb;
  EXPECT_CALL(*connection(),
              DownloadSecurityDomainState(Eq(kPrimaryAccount),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    TrustedVaultConnection::DownloadSecurityDomainStateCallback
                        callback) {
        state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  backend()->GetIsRecoverabilityDegraded(
      kPrimaryAccount, SecurityDomainId::kChromeSync, base::DoNothing());
  ASSERT_FALSE(state_cb.is_null());
  std::move(state_cb).Run(SecurityDomainState{
      .recoverability_status = TrustedVaultRecoverabilityStatus::kDegraded});
  environment.FastForwardBy(base::Milliseconds(1));

  // Disjoint keys for a non-primary account reset only that account's persisted
  // registration without affecting the primary account.
  EXPECT_CALL(*delegate(), NotifyRecoverabilityDegradedChanged).Times(0);
  backend()->StoreKeys(kOtherAccount.gaia, SecurityDomainId::kChromeSync,
                       {kResetSyncKey}, /*last_key_version=*/2);
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      kOtherAccount.gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_TRUE(recovery_factor->IsRegistered(SecurityDomainId::kChromeSync));
  Mock::VerifyAndClearExpectations(delegate());

  // Disjoint keys for the primary account clear persisted domain data and
  // reset degraded recoverability for that domain, store the new keys, trigger
  // re-registration, and leave other domains untouched.
  EXPECT_CALL(*delegate(), NotifyRecoverabilityDegradedChanged(
                               Eq(SecurityDomainId::kChromeSync)));
  recovery_factor->ResetCallInfo();
  backend()->StoreKeys(kPrimaryAccount.gaia, SecurityDomainId::kChromeSync,
                       {kResetSyncKey}, /*last_key_version=*/3);
  EXPECT_THAT(storage()->GetVaultKeys(kPrimaryAccount.gaia,
                                      SecurityDomainId::kChromeSync),
              ElementsAre(kResetSyncKey));
  EXPECT_EQ(storage()->GetLastKeyVersion(kPrimaryAccount.gaia,
                                         SecurityDomainId::kChromeSync),
            3);
  EXPECT_FALSE(recovery_factor->IsRegistered(SecurityDomainId::kChromeSync));
  EXPECT_TRUE(recovery_factor->IsRegistered(SecurityDomainId::kPasskeys));
  EXPECT_TRUE(
      recovery_factor->MaybeRegisterWasCalled(SecurityDomainId::kChromeSync));
  EXPECT_FALSE(
      recovery_factor->MaybeRegisterWasCalled(SecurityDomainId::kPasskeys));

  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, /*key_version=*/3,
      /*had_local_keys=*/true, SecurityDomainId::kChromeSync);
  EXPECT_TRUE(recovery_factor->IsRegistered(SecurityDomainId::kChromeSync));

  // Disjoint keys also cancel an in-flight registration directly even if
  // subsequent registration attempts are suppressed (e.g. throttled).
  backend()->StoreKeys(kPrimaryAccount.gaia, SecurityDomainId::kChromeSync,
                       {kInitialSyncKey}, /*last_key_version=*/4);
  ASSERT_TRUE(
      recovery_factor->HasOngoingRegistration(SecurityDomainId::kChromeSync));
  ON_CALL(*connection(),
          AreRequestsThrottled(Eq(kPrimaryAccount),
                               Eq(SecurityDomainId::kChromeSync)))
      .WillByDefault(Return(true));
  backend()->StoreKeys(kPrimaryAccount.gaia, SecurityDomainId::kChromeSync,
                       {kResetSyncKey}, /*last_key_version=*/5);
  EXPECT_FALSE(
      recovery_factor->HasOngoingRegistration(SecurityDomainId::kChromeSync));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldPreserveDomainStateOnOverlappingStoreKeysAndResetOnMismatch) {
  base::test::ScopedFeatureList scoped_feature_list{
      kTrustedVaultClearLocalStateOnReset};
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kKey1 = {1, 2, 3};
  const std::vector<uint8_t> kKey2 = {4, 5, 6};
  const std::vector<uint8_t> kKey3 = {7, 8, 9};
  const std::vector<uint8_t> kOtherKey = {10, 11, 12};

  // Start with constant-key pre-enrollment registration.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  FakeLocalRecoveryFactor* recovery_factor =
      GetOrCreateRecoveryFactor(kAccountInfo);
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, /*key_version=*/0,
      /*had_local_keys=*/false, security_domain_id());
  ASSERT_TRUE(recovery_factor->IsRegistered(security_domain_id()));

  const std::string store_keys_status_histogram =
      "TrustedVault.StoreKeysStatus." + security_domain_name_for_uma();

  // Upgrading from constant-key pre-enrollment, extending with overlapping
  // keys, and pruning older keys all preserve registration.
  {
    base::HistogramTester histogram_tester;
    backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(),
                         {GetConstantTrustedVaultKey(), kKey1},
                         /*last_key_version=*/1);
    EXPECT_TRUE(recovery_factor->IsRegistered(security_domain_id()));
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kNoPriorNonConstantKeys, 1);
  }

  {
    base::HistogramTester histogram_tester;
    backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(),
                         {GetConstantTrustedVaultKey(), kKey1, kKey2},
                         /*last_key_version=*/2);
    EXPECT_TRUE(recovery_factor->IsRegistered(security_domain_id()));
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kOverlappingKeys, 1);
  }

  {
    base::HistogramTester histogram_tester;
    backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(),
                         {kKey2, kKey3}, /*last_key_version=*/3);
    EXPECT_TRUE(recovery_factor->IsRegistered(security_domain_id()));
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kOverlappingKeys, 1);
  }

  // Mismatched earlier overlapping key resets registration.
  {
    base::HistogramTester histogram_tester;
    backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(),
                         {kOtherKey, kKey3}, /*last_key_version=*/3);
    EXPECT_FALSE(recovery_factor->IsRegistered(security_domain_id()));
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kDisjointKeys, 1);
  }

  // Same key bytes at a mismatched version also reset registration.
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, /*key_version=*/3,
      /*had_local_keys=*/true, security_domain_id());
  ASSERT_TRUE(recovery_factor->IsRegistered(security_domain_id()));
  {
    base::HistogramTester histogram_tester;
    backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kKey3},
                         /*last_key_version=*/4);
    EXPECT_FALSE(recovery_factor->IsRegistered(security_domain_id()));
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kDisjointKeys, 1);
  }

  // Sharing only the constant key is not treated as overlap and resets
  // registration.
  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(),
                       {GetConstantTrustedVaultKey(), kKey1},
                       /*last_key_version=*/1);
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, /*key_version=*/1,
      /*had_local_keys=*/true, security_domain_id());
  ASSERT_TRUE(recovery_factor->IsRegistered(security_domain_id()));
  {
    base::HistogramTester histogram_tester;
    backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(),
                         {GetConstantTrustedVaultKey(), kKey2},
                         /*last_key_version=*/1);
    EXPECT_FALSE(recovery_factor->IsRegistered(security_domain_id()));
    histogram_tester.ExpectUniqueSample(
        store_keys_status_histogram,
        TrustedVaultStoreKeysStatusForUMA::kDisjointKeys, 1);
  }
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldPreserveDomainStateOnVerifiedRecoveryWithPrunedKeys) {
  base::test::ScopedFeatureList scoped_feature_list{
      kTrustedVaultClearLocalStateOnReset};
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kOldKey = {1, 2, 3};
  const std::vector<uint8_t> kRotatedKey1 = {4, 5, 6};
  const std::vector<uint8_t> kRotatedKey2 = {7, 8, 9};

  StoreKeysAndMimicRecoveryFactorRegistration(
      {kOldKey}, /*last_vault_key_version=*/1, kAccountInfo);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  FakeLocalRecoveryFactor* recovery_factor =
      GetOrCreateRecoveryFactor(kAccountInfo);
  ASSERT_TRUE(recovery_factor->IsRegistered(security_domain_id()));

  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback> fetch_cb;
  backend()->FetchKeys(kAccountInfo, security_domain_id(), fetch_cb.Get());

  // Verified recovery returns `{kRotatedKey1, kRotatedKey2}` where the server
  // pruned `kOldKey`. Even though the key sets are disjoint, registration must
  // remain intact, and internal recovery does not emit external StoreKeys UMA.
  base::HistogramTester histogram_tester;
  EXPECT_CALL(fetch_cb,
              Run(ElementsAre(TrustedVaultKeyAndVersion(kRotatedKey1, 2),
                              TrustedVaultKeyAndVersion(kRotatedKey2, 3))));
  recovery_factor->ExpectAttemptRecoveryAndRunCallback(
      LocalRecoveryFactor::RecoveryStatus::kSuccess,
      {kRotatedKey1, kRotatedKey2}, /*last_vault_key_version=*/3,
      security_domain_id());

  EXPECT_TRUE(recovery_factor->IsRegistered(security_domain_id()));
  histogram_tester.ExpectTotalCount(
      "TrustedVault.StoreKeysStatus." + security_domain_name_for_uma(), 0);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldRetryRecoveryFactorRegistrationWhenAuthErrorResolved) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  base::HistogramTester histogram_tester;
  backend()->SetPrimaryAccount(
      kAccountInfo, StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                        kPersistentAuthError);
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kPersistentAccessTokenFetchError,
          kLastKeyVersion, true);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistrationState." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kAttemptingRegistrationWithNewKeyPair,
      /*expected_bucket_count=*/1);

  // When the auth error is resolved, the registration should be retried.
  base::HistogramTester histogram_tester2;
  backend()->SetPrimaryAccount(
      kAccountInfo, StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                        kNoPersistentAuthErrors);
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, true);

  // The second attempt should NOT have logged the histogram, following the
  // histogram's definition that it should be logged once.
  histogram_tester2.ExpectTotalCount(
      "TrustedVault.RecoveryFactorRegistrationState." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*expected_count=*/0);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldTryToRegisterRecoverFactorsEvenIfLocalKeysAreStale) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);
  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  EXPECT_TRUE(
      GetOrCreateRecoveryFactor(kAccountInfo)->MaybeRegisterWasCalled());
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistrationState." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kAttemptingRegistrationWithNewKeyPair,
      /*expected_bucket_count=*/1);
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldRecordLocalKeysAreStale) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  storage()->SetLastRegistrationReturnedLocalDataObsolete(
      kAccountInfo.gaia, security_domain_id(), true);

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistrationState." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kLocalKeysAreStale,
      /*expected_bucket_count=*/1);
}

TEST_F(
    StandaloneTrustedVaultBackendTest,
    ShouldRegisterRecoveryFactorsAlthoughPreviousAttemptFailedUponNewStoredKeys) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kInitialKeys = {1, 2, 3};
  const int kInitialKeysVersion = 5;
  const std::vector<uint8_t> kNewKeys = {1, 2, 3, 4};
  const int kNewKeysVersion = 6;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kInitialKeys},
                       kInitialKeysVersion);

  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kLocalDataObsolete,
          kInitialKeysVersion, true);

  // StoreKeys() should trigger a registration nevertheless.
  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kNewKeys},
                       kNewKeysVersion);
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kSuccess, kNewKeysVersion, true);
  EXPECT_TRUE(GetOrCreateRecoveryFactor(kAccountInfo)
                  ->IsRegistered(security_domain_id()));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldThrottleOnFailedRecoveryFactorRegistration) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  // Setting the primary account will trigger recovery factor registration.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // Mimic transient failure.
  EXPECT_CALL(*connection(),
              RecordFailedRequestForThrottling(_, security_domain_id()));
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kOtherError, 0, true);
  Mock::VerifyAndClearExpectations(connection());

  // Mimic a restart to trigger recovery factor registration attempt.
  base::HistogramTester histogram_tester;
  ResetBackend();
  EXPECT_CALL(*connection(), AreRequestsThrottled(_, security_domain_id()))
      .WillOnce(Return(true));
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  EXPECT_TRUE(
      GetOrCreateRecoveryFactor(kAccountInfo)->MaybeRegisterWasCalled());
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistrationState." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kThrottledClientSide,
      /*expected_bucket_count=*/1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldNotThrottleUponAccessTokenFetchingFailure) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  // Setting the primary account will trigger recovery factor registration.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  base::HistogramTester histogram_tester;
  // Mimic access token fetching failure. The expectation is that the backend
  // doesn't treat this as a failure for throttling.
  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling).Times(0);
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kTransientAccessTokenFetchError, 0,
          true);

  histogram_tester.ExpectUniqueSample(
      /*name=*/"TrustedVault.RecoveryFactorRegistrationOutcome." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::
          kTransientAccessTokenFetchError,
      /*expected_bucket_count=*/1);
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldNotThrottleUponNetworkError) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  // Setting the primary account will trigger recovery factor registration.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // Mimic network error. This should not throttle.
  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling).Times(0);
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kNetworkError, 0, true);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldRegisterAllLocalRecoveryFactors) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  SetNumLocalRecoveryFactors(2);
  ResetBackend();

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), {kVaultKey},
                       kLastKeyVersion);

  // Setting the primary account will trigger recovery factor registration.
  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  std::vector<FakeLocalRecoveryFactor*> recovery_factors =
      GetOrCreateRecoveryFactors(kAccountInfo);
  ASSERT_THAT(recovery_factors, SizeIs(2));

  // Pretend that the registration completed successfully for the first factor.
  recovery_factors[0]->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, true);
  EXPECT_TRUE(recovery_factors[0]->IsRegistered(security_domain_id()));
  histogram_tester.ExpectBucketCount(
      /*name=*/"TrustedVault.RecoveryFactorRegistrationOutcome." +
          GetRecoveryFactorTypeForUMA(recovery_factors[0]) + "." +
          security_domain_name_for_uma(),
      /*sample=*/TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::kSuccess,
      /*expected_count=*/1);

  // Pretend that the registration failed for the second factor.
  recovery_factors[1]->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kNetworkError, kLastKeyVersion, true);
  EXPECT_FALSE(recovery_factors[1]->IsRegistered(security_domain_id()));
  histogram_tester.ExpectBucketCount(
      /*name=*/"TrustedVault.RecoveryFactorRegistrationOutcome." +
          GetRecoveryFactorTypeForUMA(recovery_factors[1]) + "." +
          security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::kNetworkError,
      /*expected_count=*/1);
}

// Unless keys marked as stale, FetchKeys() should be completed immediately,
// without keys download attempt.
TEST_F(StandaloneTrustedVaultBackendTest, ShouldFetchKeysImmediately) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<std::vector<uint8_t>> kVaultKeys = {{1, 2, 3}};
  const int kLastKeyVersion = 1;

  // Make keys downloading theoretically possible.
  StoreKeysAndMimicRecoveryFactorRegistration(kVaultKeys, kLastKeyVersion,
                                              kAccountInfo);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  EXPECT_CALL(*connection(), DownloadNewKeys).Times(0);

  // Callback should be called immediately.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(
                  TrustedVaultKeyAndVersion(kVaultKeys[0], kLastKeyVersion))));
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());
}

// The server may clean up some stale keys eventually, client should clean them
// up as well to ensure that the state doesn't diverge. In particular, this may
// cause problems with registering authentication factors, since the server will
// reject request with stale keys.
TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldCleanUpOldKeysWhenDownloadingNew) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kInitialVaultKey = {1, 2, 3};
  const int kInitialLastKeyVersion = 1;

  StoreKeysAndMimicRecoveryFactorRegistration(
      {kInitialVaultKey}, kInitialLastKeyVersion, kAccountInfo);
  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // FetchKeys() should trigger keys downloading.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  const std::vector<uint8_t> kNewVaultKey = {2, 3, 5};

  // Note that |fetch_keys_callback| should not receive kInitialVaultKey.
  EXPECT_CALL(*delegate(),
              NotifyVaultKeysChanged(security_domain_id(), Eq(std::nullopt)));
  EXPECT_CALL(fetch_keys_callback,
              Run(ElementsAre(TrustedVaultKeyAndVersion(
                  kNewVaultKey, kInitialLastKeyVersion + 1))));

  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectAttemptRecoveryAndRunCallback(
          LocalRecoveryFactor::RecoveryStatus::kSuccess, {kNewVaultKey},
          kInitialLastKeyVersion + 1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldNotNotifyWhenNoNewKeysDownloaded) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kInitialVaultKey = {1, 2, 3};
  constexpr int kInitialLastKeyVersion = 1;

  StoreKeysAndMimicRecoveryFactorRegistration(
      {kInitialVaultKey}, kInitialLastKeyVersion, kAccountInfo);
  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  EXPECT_CALL(*delegate(), NotifyVaultKeysChanged).Times(0);
  EXPECT_CALL(fetch_keys_callback,
              Run(ElementsAre(TrustedVaultKeyAndVersion(
                  kInitialVaultKey, kInitialLastKeyVersion))));

  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectAttemptRecoveryAndRunCallback(
          LocalRecoveryFactor::RecoveryStatus::kNoNewKeys, {kInitialVaultKey},
          kInitialLastKeyVersion);
}

// Regression test for crbug.com/1500258: second FetchKeys() is triggered, while
// first is still ongoing (e.g. keys are being downloaded).
TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldDownloadKeysAndCompleteConcurrentFetches) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kInitialVaultKey = {1, 2, 3};
  const int kInitialLastKeyVersion = 1;

  StoreKeysAndMimicRecoveryFactorRegistration(
      {kInitialVaultKey}, kInitialLastKeyVersion, kAccountInfo);
  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // FetchKeys() should trigger keys downloading.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback1;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback1.Get());

  // Mimic second FetchKeys(), note that keys are not downloaded yet and first
  // fetch is not completed.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback2;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback2.Get());

  // Both fetches should be completed once keys are downloaded.
  std::vector<uint8_t> kNewVaultKey = {2, 3, 5};
  EXPECT_CALL(*delegate(),
              NotifyVaultKeysChanged(security_domain_id(), Eq(std::nullopt)));
  EXPECT_CALL(fetch_keys_callback1,
              Run(ElementsAre(TrustedVaultKeyAndVersion(kInitialVaultKey,
                                                        kInitialLastKeyVersion),
                              TrustedVaultKeyAndVersion(
                                  kNewVaultKey, kInitialLastKeyVersion + 1))));
  EXPECT_CALL(fetch_keys_callback2,
              Run(ElementsAre(TrustedVaultKeyAndVersion(kInitialVaultKey,
                                                        kInitialLastKeyVersion),
                              TrustedVaultKeyAndVersion(
                                  kNewVaultKey, kInitialLastKeyVersion + 1))));

  base::HistogramTester histogram_tester;
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectAttemptRecoveryAndRunCallback(
          LocalRecoveryFactor::RecoveryStatus::kSuccess,
          {kInitialVaultKey, kNewVaultKey}, kInitialLastKeyVersion + 1);

  // Recover keys status should be recorded for every fetch.
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoverKeysOutcome." + security_domain_name_for_uma(),
      /*sample=*/TrustedVaultRecoverKeysOutcomeForUMA::kSuccess,
      /*expected_bucket_count=*/2);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldNotMarkLocalKeysAsStaleWhenOnlyConstantKeyExists) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  constexpr int kServerConstantKeyVersion = 100;
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};

  // Empty storage cannot be marked as stale.
  EXPECT_FALSE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  EXPECT_FALSE(storage()->GetKeysMarkedAsStaleByConsumer(kAccountInfo.gaia,
                                                         security_domain_id()));

  // Silent recovery factor registration stores `GetConstantTrustedVaultKey()`.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kSuccess, kServerConstantKeyVersion,
          /*had_local_keys=*/false);
  ASSERT_THAT(storage()->GetVaultKeys(kAccountInfo.gaia, security_domain_id()),
              ElementsAre(GetConstantTrustedVaultKey()));

  // Constant-key-only storage must not be marked as stale.
  EXPECT_FALSE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  EXPECT_FALSE(storage()->GetKeysMarkedAsStaleByConsumer(kAccountInfo.gaia,
                                                         security_domain_id()));

  // Once a non-constant key is stored, `MarkLocalKeysAsStale()` marks keys
  // stale once and returns false if called again while already stale.
  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(),
                       {GetConstantTrustedVaultKey(), kVaultKey},
                       kServerConstantKeyVersion + 1);
  EXPECT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  EXPECT_TRUE(storage()->GetKeysMarkedAsStaleByConsumer(kAccountInfo.gaia,
                                                        security_domain_id()));
  EXPECT_FALSE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldDownloadKeysFromFirstRecoveryFactorFirst) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kInitialLastKeyVersion = 1;

  SetNumLocalRecoveryFactors(2u);
  ResetBackend();

  StoreKeysAndMimicRecoveryFactorRegistration(
      {kVaultKey}, kInitialLastKeyVersion, kAccountInfo);
  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // FetchKeys() should trigger keys downloading.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Fetch should be completed once keys are downloaded.
  const std::vector<uint8_t> kNewVaultKey = {2, 3, 5};
  EXPECT_CALL(*delegate(),
              NotifyVaultKeysChanged(security_domain_id(), Eq(std::nullopt)));
  EXPECT_CALL(fetch_keys_callback,
              Run(ElementsAre(
                  TrustedVaultKeyAndVersion(kVaultKey, kInitialLastKeyVersion),
                  TrustedVaultKeyAndVersion(kNewVaultKey,
                                            kInitialLastKeyVersion + 1))));

  std::vector<FakeLocalRecoveryFactor*> recovery_factors =
      GetOrCreateRecoveryFactors(kAccountInfo);
  ASSERT_THAT(recovery_factors, SizeIs(2));
  // First recovery factor should have been called to attempt recovery.
  recovery_factors[0]->ExpectAttemptRecoveryAndRunCallback(
      LocalRecoveryFactor::RecoveryStatus::kSuccess, {kVaultKey, kNewVaultKey},
      kInitialLastKeyVersion + 1);
  // Second recovery factor should not have been called.
  EXPECT_FALSE(recovery_factors[1]->AttemptRecoveryWasCalled());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldDownloadKeysFromSecondRecoveryFactorIfFirstFails) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kInitialLastKeyVersion = 1;

  SetNumLocalRecoveryFactors(2u);
  ResetBackend();

  StoreKeysAndMimicRecoveryFactorRegistration(
      {kVaultKey}, kInitialLastKeyVersion, kAccountInfo);
  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccountInfo, security_domain_id()));
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // FetchKeys() should trigger keys downloading.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Fetch should be completed once keys are downloaded.
  const std::vector<uint8_t> kNewVaultKey = {2, 3, 5};
  EXPECT_CALL(*delegate(),
              NotifyVaultKeysChanged(security_domain_id(), Eq(std::nullopt)));
  EXPECT_CALL(fetch_keys_callback,
              Run(ElementsAre(
                  TrustedVaultKeyAndVersion(kVaultKey, kInitialLastKeyVersion),
                  TrustedVaultKeyAndVersion(kNewVaultKey,
                                            kInitialLastKeyVersion + 1))));

  std::vector<FakeLocalRecoveryFactor*> recovery_factors =
      GetOrCreateRecoveryFactors(kAccountInfo);
  ASSERT_THAT(recovery_factors, SizeIs(2));
  // First recovery factor should have been called to attempt recovery. Let it
  // fail.
  recovery_factors[0]->ExpectAttemptRecoveryAndRunCallback(
      LocalRecoveryFactor::RecoveryStatus::kFailure, /*new_vault_keys=*/{},
      /*last_vault_key_version=*/0);
  // Second recovery factor should have been called.
  recovery_factors[1]->ExpectAttemptRecoveryAndRunCallback(
      LocalRecoveryFactor::RecoveryStatus::kSuccess, {kVaultKey, kNewVaultKey},
      kInitialLastKeyVersion + 1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldFailWithLastRecoveryFactorStatus) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const int kInitialLastKeyVersion = 1;

  SetNumLocalRecoveryFactors(2u);
  ResetBackend();

  StoreKeysAndMimicRecoveryFactorRegistration(
      {GetConstantTrustedVaultKey()}, kInitialLastKeyVersion, kAccountInfo);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // FetchKeys() should trigger keys downloading.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Fetch should be completed once last key downloading failed.
  EXPECT_CALL(*delegate(), NotifyVaultKeysChanged).Times(0);
  EXPECT_CALL(fetch_keys_callback, Run(IsEmpty()));

  base::HistogramTester histogram_tester;
  std::vector<FakeLocalRecoveryFactor*> recovery_factors =
      GetOrCreateRecoveryFactors(kAccountInfo);
  ASSERT_THAT(recovery_factors, SizeIs(2));
  // First recovery factor should have been called to attempt recovery. Let it
  // fail.
  recovery_factors[0]->ExpectAttemptRecoveryAndRunCallback(
      LocalRecoveryFactor::RecoveryStatus::kFailure, /*new_vault_keys=*/{},
      /*last_vault_key_version=*/0);
  // Second recovery factor should have been called. Let it also fail.
  recovery_factors[1]->ExpectAttemptRecoveryAndRunCallback(
      LocalRecoveryFactor::RecoveryStatus::kFailure, /*new_vault_keys=*/{},
      /*last_vault_key_version=*/0);
  // Status of the last recovery factor should be recorded.
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoverKeysOutcome." + security_domain_name_for_uma(),
      /*sample=*/TrustedVaultRecoverKeysOutcomeForUMA::kFailure,
      /*expected_bucket_count=*/1);
}

// Tests silent recovery factor registration (when no vault keys available yet).
// After successful registration, the client should be able to download keys.
TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldSilentlyRegisterRecoveryFactorsAndDownloadNewKeys) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const int kServerConstantKeyVersion = 100;

  // Setting the primary account will trigger recovery factor registration.
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // Pretend that the registration completed successfully.
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectMaybeRegisterAndRunCallback(
          TrustedVaultRegistrationStatus::kSuccess, kServerConstantKeyVersion,
          /*had_local_keys=*/false);

  // Now the fake recovery factor should be registered.
  EXPECT_TRUE(GetOrCreateRecoveryFactor(kAccountInfo)
                  ->IsRegistered(security_domain_id()));

  // FetchKeys() should trigger keys downloading. Note: unlike tests with
  // following regular key rotation, in this case MarkLocalKeysAsStale() isn't
  // called intentionally.
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback>
      fetch_keys_callback;
  backend()->FetchKeys(kAccountInfo, security_domain_id(),
                       fetch_keys_callback.Get());

  // Mimic successful key downloading, it should make fetch keys attempt
  // completed.
  const std::vector<std::vector<uint8_t>> kNewVaultKeys = {{1, 2, 3}};
  EXPECT_CALL(*delegate(),
              NotifyVaultKeysChanged(security_domain_id(), Eq(std::nullopt)));
  EXPECT_CALL(fetch_keys_callback,
              Run(/*keys=*/ElementsAre(TrustedVaultKeyAndVersion(
                  kNewVaultKeys[0], kServerConstantKeyVersion + 1))));
  GetOrCreateRecoveryFactor(kAccountInfo)
      ->ExpectAttemptRecoveryAndRunCallback(
          LocalRecoveryFactor::RecoveryStatus::kSuccess, kNewVaultKeys,
          kServerConstantKeyVersion + 1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldRecordMetricsIfAlreadyRegistered) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {1, 2, 3};
  const int kLastKeyVersion = 1;

  StoreKeysAndMimicRecoveryFactorRegistration({kVaultKey}, kLastKeyVersion,
                                              kAccountInfo);

  // Mimic restart to be able to test histogram recording.
  ResetBackend();

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  EXPECT_TRUE(
      GetOrCreateRecoveryFactor(kAccountInfo)->MaybeRegisterWasCalled());
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistrationState." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kAlreadyRegisteredV1,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFactorRegistered." +
          GetRecoveryFactorTypeForUMA(GetOrCreateRecoveryFactor(kAccountInfo)) +
          "." + security_domain_name_for_uma(),
      /*sample=*/true,
      /*expected_bucket_count=*/1);
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldAddTrustedRecoveryMethod) {
  const std::vector<std::vector<uint8_t>> kVaultKeys = {{1, 2}, {1, 2, 3}};
  const int kLastKeyVersion = 1;
  const std::vector<uint8_t> kPublicKey =
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes();
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const int kMethodTypeHint = 7;

  StoreKeysAndMimicRecoveryFactorRegistration(kVaultKeys, kLastKeyVersion,
                                              kAccountInfo);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      registration_callback;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(kAccountInfo), Eq(security_domain_id()),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions({kVaultKeys}, kLastKeyVersion)),
          PublicKeyWhenExportedEq(kPublicKey),
          Eq(AuthenticationFactorTypeAndRegistrationParams(
              UnspecifiedAuthenticationFactorType(kMethodTypeHint))),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&,
                    const SecureBoxPublicKey& public_key,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback;
  backend()->AddTrustedRecoveryMethod(kAccountInfo.gaia, security_domain_id(),
                                      kPublicKey, kMethodTypeHint,
                                      completion_callback.Get());

  // The operation should be in flight.
  ASSERT_FALSE(registration_callback.is_null());

  // Mimic successful completion of the request.
  EXPECT_CALL(completion_callback, Run(true));
  std::move(registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldIgnoreTrustedRecoveryMethodWithInvalidPublicKey) {
  const std::vector<std::vector<uint8_t>> kVaultKeys = {{1, 2, 3}};
  const int kLastKeyVersion = 0;
  const std::vector<uint8_t> kInvalidPublicKey = {1, 2, 3, 4};
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const int kMethodTypeHint = 7;

  ASSERT_THAT(SecureBoxPublicKey::CreateByImport(kInvalidPublicKey), IsNull());

  StoreKeysAndMimicRecoveryFactorRegistration(kVaultKeys, kLastKeyVersion,
                                              kAccountInfo);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);

  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback;
  EXPECT_CALL(completion_callback, Run(false));
  backend()->AddTrustedRecoveryMethod(kAccountInfo.gaia, security_domain_id(),
                                      kInvalidPublicKey, kMethodTypeHint,
                                      completion_callback.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldDeferTrustedRecoveryMethodUntilPrimaryAccount) {
  const std::vector<std::vector<uint8_t>> kVaultKeys = {{1, 2, 3}};
  const int kLastKeyVersion = 1;
  const std::vector<uint8_t> kPublicKey =
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes();
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const int kMethodTypeHint = 7;

  backend()->StoreKeys(kAccountInfo.gaia, security_domain_id(), kVaultKeys,
                       kLastKeyVersion);
  ASSERT_FALSE(backend()->HasPendingTrustedRecoveryMethodForTesting());

  // No request should be issued while there is no primary account.
  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  backend()->AddTrustedRecoveryMethod(kAccountInfo.gaia, security_domain_id(),
                                      kPublicKey, kMethodTypeHint,
                                      completion_callback.Get());
  EXPECT_TRUE(backend()->HasPendingTrustedRecoveryMethodForTesting());

  // Upon setting a primary account, RegisterAuthenticationFactor() should be
  // invoked.
  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      registration_callback;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(kAccountInfo), Eq(security_domain_id()),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions({kVaultKeys}, kLastKeyVersion)),
          PublicKeyWhenExportedEq(kPublicKey),
          Eq(AuthenticationFactorTypeAndRegistrationParams(
              UnspecifiedAuthenticationFactorType(kMethodTypeHint))),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&,
                    const SecureBoxPublicKey& public_key,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        registration_callback = std::move(callback);
        // Note: TrustedVaultConnection::Request doesn't support
        // cancellation, so these tests don't cover the contract that
        // caller should store Request object until it's completed or need
        // to be cancelled.
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);

  // The operation should be in flight.
  EXPECT_FALSE(backend()->HasPendingTrustedRecoveryMethodForTesting());
  ASSERT_FALSE(registration_callback.is_null());

  // Mimic successful completion of the request.
  EXPECT_CALL(completion_callback, Run(true));
  std::move(registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldDeferTrustedRecoveryMethodUntilPersistentAuthErrorFixed) {
  const std::vector<std::vector<uint8_t>> kVaultKeys = {{1, 2, 3}};
  const int kLastKeyVersion = 1;
  const std::vector<uint8_t> kPublicKey =
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes();
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const int kMethodTypeHint = 7;

  // Mimic fake recovery factor previously registered with some keys.
  StoreKeysAndMimicRecoveryFactorRegistration(kVaultKeys, kLastKeyVersion,
                                              kAccountInfo);

  // Mimic entering a persistent auth error.
  backend()->SetPrimaryAccount(
      kAccountInfo, StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                        kPersistentAuthError);

  // No request should be issued while there is a persistent auth error.
  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  backend()->AddTrustedRecoveryMethod(kAccountInfo.gaia, security_domain_id(),
                                      kPublicKey, kMethodTypeHint,
                                      completion_callback.Get());

  EXPECT_TRUE(backend()->HasPendingTrustedRecoveryMethodForTesting());

  // Upon resolving the auth error, the request should be issued.
  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      registration_callback;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(kAccountInfo), Eq(security_domain_id()),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions({kVaultKeys}, kLastKeyVersion)),
          PublicKeyWhenExportedEq(kPublicKey),
          Eq(AuthenticationFactorTypeAndRegistrationParams(
              UnspecifiedAuthenticationFactorType(kMethodTypeHint))),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&,
                    const SecureBoxPublicKey& public_key,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        registration_callback = std::move(callback);
        // Note: TrustedVaultConnection::Request doesn't support
        // cancellation, so these tests don't cover the contract that
        // caller should store Request object until it's completed or need
        // to be cancelled.
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  backend()->SetPrimaryAccount(
      kAccountInfo, StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                        kNoPersistentAuthErrors);

  // The operation should be in flight.
  EXPECT_FALSE(backend()->HasPendingTrustedRecoveryMethodForTesting());
  ASSERT_FALSE(registration_callback.is_null());

  // Mimic successful completion of the request.
  EXPECT_CALL(completion_callback, Run(true));
  std::move(registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldDropPendingTrustedRecoveryMethodWhenGaiaIdChanges) {
  const std::vector<std::vector<uint8_t>> kVaultKeys1 = {{1, 2, 3}};
  const std::vector<std::vector<uint8_t>> kVaultKeys2 = {{4, 5, 6}};
  const int kLastKeyVersion = 1;
  const std::vector<uint8_t> kPublicKey1 =
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes();
  const std::vector<uint8_t> kPublicKey2 =
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes();
  const CoreAccountInfo kAccountInfo1 = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kAccountInfo2 = MakeAccountInfoWithGaiaId("user2");
  const int kMethodTypeHint = 7;

  backend()->StoreKeys(kAccountInfo1.gaia, security_domain_id(), kVaultKeys1,
                       kLastKeyVersion);
  backend()->StoreKeys(kAccountInfo2.gaia, security_domain_id(), kVaultKeys2,
                       kLastKeyVersion);
  ASSERT_FALSE(backend()->HasPendingTrustedRecoveryMethodForTesting());

  // Add a pending recovery method for `kAccountInfo1`, then another for
  // `kAccountInfo2` while there is no primary account.
  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback1;
  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback2;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  EXPECT_CALL(completion_callback1, Run(_)).Times(0);
  backend()->AddTrustedRecoveryMethod(kAccountInfo1.gaia, security_domain_id(),
                                      kPublicKey1, kMethodTypeHint,
                                      completion_callback1.Get());
  EXPECT_TRUE(backend()->HasPendingTrustedRecoveryMethodForTesting());

  backend()->AddTrustedRecoveryMethod(kAccountInfo2.gaia, security_domain_id(),
                                      kPublicKey2, kMethodTypeHint,
                                      completion_callback2.Get());
  EXPECT_TRUE(backend()->HasPendingTrustedRecoveryMethodForTesting());

  // Setting `kAccountInfo2` as the primary account should register its recovery
  // method.
  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      registration_callback;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(kAccountInfo2), Eq(security_domain_id()),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions({kVaultKeys2}, kLastKeyVersion)),
          PublicKeyWhenExportedEq(kPublicKey2),
          Eq(AuthenticationFactorTypeAndRegistrationParams(
              UnspecifiedAuthenticationFactorType(kMethodTypeHint))),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&,
                    const SecureBoxPublicKey& public_key,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo2);

  EXPECT_FALSE(backend()->HasPendingTrustedRecoveryMethodForTesting());
  ASSERT_FALSE(registration_callback.is_null());

  EXPECT_CALL(completion_callback2, Run(true));
  std::move(registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);

  // Switching to `kAccountInfo1` should not register its previously dropped
  // recovery method.
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldSupportSharedRecoveryFactorsAndEncryptionFeatureFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kTrustedVaultSharedRecoveryFactorsAndEncryption);

  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const std::vector<uint8_t> kVaultKey = {10, 20, 30};
  const int kLastKeyVersion = 1;

  backend()->StoreKeys(kAccountInfo.gaia, SecurityDomainId::kPasskeys,
                       {kVaultKey}, kLastKeyVersion);
  backend()->SetPrimaryAccount(
      kAccountInfo, StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                        kNoPersistentAuthErrors);

  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback> cb;
  EXPECT_CALL(cb, Run(testing::ElementsAre(
                      TrustedVaultKeyAndVersion(kVaultKey, kLastKeyVersion))));
  backend()->FetchKeys(kAccountInfo, SecurityDomainId::kPasskeys, cb.Get());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldCallEnrollmentHandlerInCanEnroll) {
  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  MockEnrollmentHandler* handler =
      GetEnrollmentHandler(SecurityDomainId::kChromeSync);
  ASSERT_THAT(handler, NotNull());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*handler, CanEnroll)
      .WillOnce(base::test::RunOnceCallback<0>(
          true, TrustedVaultCanEnrollOutcomeForUMA::kEligible));
  base::MockCallback<base::OnceCallback<void(bool)>> cb1;
  EXPECT_CALL(cb1, Run(true));
  backend()->CanEnroll(kAccountInfo, SecurityDomainId::kChromeSync, cb1.Get());

  EXPECT_CALL(*handler, CanEnroll)
      .WillOnce(base::test::RunOnceCallback<0>(
          false, TrustedVaultCanEnrollOutcomeForUMA::kNoEligibleGaiaPassword));
  base::MockCallback<base::OnceCallback<void(bool)>> cb2;
  EXPECT_CALL(cb2, Run(false));
  backend()->CanEnroll(kAccountInfo, SecurityDomainId::kChromeSync, cb2.Get());

  histogram_tester.ExpectTotalCount("TrustedVault.CanEnrollOutcome.ChromeSync",
                                    2);
  histogram_tester.ExpectBucketCount(
      "TrustedVault.CanEnrollOutcome.ChromeSync",
      TrustedVaultCanEnrollOutcomeForUMA::kEligible, 1);
  histogram_tester.ExpectBucketCount(
      "TrustedVault.CanEnrollOutcome.ChromeSync",
      TrustedVaultCanEnrollOutcomeForUMA::kNoEligibleGaiaPassword, 1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnFalseIfCanEnrollPreconditionsNotMet) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kTrustedVaultSharedRecoveryFactorsAndEncryption);

  const CoreAccountInfo kPrimaryAccount = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kOtherAccount = MakeAccountInfoWithGaiaId("user2");

  // No primary account set yet.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<bool> future;
    backend()->CanEnroll(kPrimaryAccount, SecurityDomainId::kChromeSync,
                         future.GetCallback());
    EXPECT_FALSE(future.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.CanEnrollOutcome.ChromeSync",
        TrustedVaultCanEnrollOutcomeForUMA::kNoPrimaryAccount,
        /*expected_bucket_count=*/1);
  }

  SetPrimaryAccountWithUnknownAuthError(kPrimaryAccount);

  // Called for non-primary account.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<bool> future;
    backend()->CanEnroll(kOtherAccount, SecurityDomainId::kChromeSync,
                         future.GetCallback());
    EXPECT_FALSE(future.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.CanEnrollOutcome.ChromeSync",
        TrustedVaultCanEnrollOutcomeForUMA::kNoPrimaryAccount,
        /*expected_bucket_count=*/1);
  }

  // Called for unsupported security domain (`kPasskeys`).
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<bool> future;
    backend()->CanEnroll(kPrimaryAccount, SecurityDomainId::kPasskeys,
                         future.GetCallback());
    EXPECT_FALSE(future.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.CanEnrollOutcome.HwProtected",
        TrustedVaultCanEnrollOutcomeForUMA::kUnsupportedSecurityDomain,
        /*expected_bucket_count=*/1);
  }

  // Persistent auth error present.
  backend()->SetPrimaryAccount(
      kPrimaryAccount, StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                           kPersistentAuthError);
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<bool> future;
    backend()->CanEnroll(kPrimaryAccount, SecurityDomainId::kChromeSync,
                         future.GetCallback());
    EXPECT_FALSE(future.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.CanEnrollOutcome.ChromeSync",
        TrustedVaultCanEnrollOutcomeForUMA::kPersistentAuthError,
        /*expected_bucket_count=*/1);
  }

  // Connection disabled.
  ResetBackend(/*connection=*/nullptr);
  SetPrimaryAccountWithUnknownAuthError(kPrimaryAccount);
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<bool> future;
    backend()->CanEnroll(kPrimaryAccount, SecurityDomainId::kChromeSync,
                         future.GetCallback());
    EXPECT_FALSE(future.Get());
    histogram_tester.ExpectTotalCount(
        "TrustedVault.CanEnrollOutcome.ChromeSync", 0);
  }
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldAbortCanEnrollOnPrimaryAccountChange) {
  const CoreAccountInfo kAccountInfo1 = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kAccountInfo2 = MakeAccountInfoWithGaiaId("user2");

  SetPrimaryAccountWithUnknownAuthError(kAccountInfo1);
  ASSERT_THAT(GetEnrollmentHandler(SecurityDomainId::kChromeSync), NotNull());
  base::WeakPtr<MockEnrollmentHandler> handler1 =
      GetEnrollmentHandler(SecurityDomainId::kChromeSync)->GetWeakPtr();

  base::HistogramTester histogram_tester;
  EnrollmentHandler::CanEnrollCallback handler_cb;
  EXPECT_CALL(*handler1, CanEnroll).WillOnce(MoveArg<0>(&handler_cb));
  base::MockCallback<base::OnceCallback<void(bool)>> cb;
  EXPECT_CALL(cb, Run).Times(0);
  backend()->CanEnroll(kAccountInfo1, SecurityDomainId::kChromeSync, cb.Get());

  SetPrimaryAccountWithUnknownAuthError(kAccountInfo2);
  EXPECT_THAT(handler1, IsNull());
  // Even if a callback already posted before the primary account change runs
  // afterwards, it must be dropped.
  std::move(handler_cb)
      .Run(true, TrustedVaultCanEnrollOutcomeForUMA::kEligible);
  histogram_tester.ExpectTotalCount("TrustedVault.CanEnrollOutcome.ChromeSync",
                                    0);
}

TEST_F(StandaloneTrustedVaultBackendTest, ShouldCallEnrollmentHandlerInEnroll) {
  base::test::SingleThreadTaskEnvironment environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  const CoreAccountInfo kAccountInfo = MakeAccountInfoWithGaiaId("user");
  const int kConstantKeyVersion = 5;
  const int kNewKeyVersion = 6;
  const std::vector<uint8_t> kRotatedKey = {1, 2, 3, 4};

  StoreKeysAndMimicRecoveryFactorRegistration(
      {GetConstantTrustedVaultKey()}, kConstantKeyVersion, kAccountInfo);
  SetPrimaryAccountWithUnknownAuthError(kAccountInfo);
  MockEnrollmentHandler* handler =
      GetEnrollmentHandler(SecurityDomainId::kChromeSync);
  ASSERT_THAT(handler, NotNull());

  // Start the degraded recoverability scheduler so that
  // HintDegradedRecoverabilityChanged() records its reason histogram.
  TrustedVaultConnection::DownloadSecurityDomainStateCallback initial_state_cb;
  EXPECT_CALL(*connection(),
              DownloadSecurityDomainState(Eq(kAccountInfo), _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    TrustedVaultConnection::DownloadSecurityDomainStateCallback
                        callback) {
        initial_state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  backend()->GetIsRecoverabilityDegraded(
      kAccountInfo, SecurityDomainId::kChromeSync, base::DoNothing());
  ASSERT_FALSE(initial_state_cb.is_null());
  std::move(initial_state_cb)
      .Run(
          SecurityDomainState{.recoverability_status =
                                  TrustedVaultRecoverabilityStatus::kDegraded});
  environment.FastForwardBy(base::Milliseconds(1));

  base::HistogramTester histogram_tester;

  EXPECT_CALL(*handler, Enroll)
      .WillOnce(base::test::RunOnceCallback<0>(
          kRotatedKey, kNewKeyVersion,
          TrustedVaultEnrollOutcomeForUMA::kSuccess));
  TrustedVaultConnection::DownloadSecurityDomainStateCallback hint_state_cb;
  EXPECT_CALL(*connection(),
              DownloadSecurityDomainState(Eq(kAccountInfo), _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    TrustedVaultConnection::DownloadSecurityDomainStateCallback
                        callback) {
        hint_state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  EXPECT_CALL(*delegate(),
              NotifyVaultKeysChanged(
                  Eq(SecurityDomainId::kChromeSync),
                  Eq(std::optional<TrustedVaultUserActionTriggerForUMA>())));

  base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> enroll_cb;
  EXPECT_CALL(enroll_cb, Run(Eq(kRotatedKey), kNewKeyVersion));
  backend()->Enroll(kAccountInfo, SecurityDomainId::kChromeSync,
                    enroll_cb.Get());
  ASSERT_FALSE(hint_state_cb.is_null());
  std::move(hint_state_cb)
      .Run(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded});
  environment.FastForwardBy(base::Milliseconds(1));

  histogram_tester.ExpectUniqueSample("TrustedVault.EnrollOutcome.ChromeSync",
                                      TrustedVaultEnrollOutcomeForUMA::kSuccess,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.TrustedVaultHintDegradedRecoverabilityChangedReason."
      "ChromeSync",
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::kEnrolled,
      /*expected_bucket_count=*/1);

  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback> fetch_cb;
  EXPECT_CALL(
      fetch_cb,
      Run(ElementsAre(TrustedVaultKeyAndVersion(kRotatedKey, kNewKeyVersion))));
  backend()->FetchKeys(kAccountInfo, SecurityDomainId::kChromeSync,
                       fetch_cb.Get());
  EXPECT_THAT(
      storage()->GetVaultKeys(kAccountInfo.gaia, SecurityDomainId::kChromeSync),
      ElementsAre(GetConstantTrustedVaultKey(), kRotatedKey));
  EXPECT_EQ(storage()->GetLastKeyVersion(kAccountInfo.gaia,
                                         SecurityDomainId::kChromeSync),
            kNewKeyVersion);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldFailEnrollWhenPreconditionsNotMetOrHandlerFails) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kTrustedVaultSharedRecoveryFactorsAndEncryption);

  const CoreAccountInfo kPrimaryAccount = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kOtherAccount = MakeAccountInfoWithGaiaId("user2");
  const int kConstantKeyVersion = 5;

  // No primary account set yet.
  {
    base::HistogramTester histogram_tester;
    base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> cb;
    EXPECT_CALL(cb, Run(IsEmpty(), -1));
    backend()->Enroll(kPrimaryAccount, SecurityDomainId::kChromeSync, cb.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.EnrollOutcome.ChromeSync",
        TrustedVaultEnrollOutcomeForUMA::kNoPrimaryAccount,
        /*expected_bucket_count=*/1);
  }

  StoreKeysAndMimicRecoveryFactorRegistration(
      {GetConstantTrustedVaultKey()}, kConstantKeyVersion, kPrimaryAccount);
  SetPrimaryAccountWithUnknownAuthError(kPrimaryAccount);
  EXPECT_CALL(*delegate(), NotifyVaultKeysChanged).Times(0);

  // Non-primary account.
  {
    base::HistogramTester histogram_tester;
    base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> cb;
    EXPECT_CALL(cb, Run(IsEmpty(), -1));
    backend()->Enroll(kOtherAccount, SecurityDomainId::kChromeSync, cb.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.EnrollOutcome.ChromeSync",
        TrustedVaultEnrollOutcomeForUMA::kNoPrimaryAccount,
        /*expected_bucket_count=*/1);
  }

  // Unsupported security domain (`kPasskeys`).
  {
    base::HistogramTester histogram_tester;
    base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> cb;
    EXPECT_CALL(cb, Run(IsEmpty(), -1));
    backend()->Enroll(kPrimaryAccount, SecurityDomainId::kPasskeys, cb.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.EnrollOutcome.HwProtected",
        TrustedVaultEnrollOutcomeForUMA::kUnsupportedSecurityDomain,
        /*expected_bucket_count=*/1);
  }

  // Persistent auth error present.
  backend()->SetPrimaryAccount(
      kPrimaryAccount, StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                           kPersistentAuthError);
  {
    base::HistogramTester histogram_tester;
    base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> cb;
    EXPECT_CALL(cb, Run(IsEmpty(), -1));
    backend()->Enroll(kPrimaryAccount, SecurityDomainId::kChromeSync, cb.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.EnrollOutcome.ChromeSync",
        TrustedVaultEnrollOutcomeForUMA::kPersistentAuthError,
        /*expected_bucket_count=*/1);
  }

  // Enrollment handler reports failure.
  SetPrimaryAccountWithUnknownAuthError(kPrimaryAccount);
  ASSERT_THAT(GetEnrollmentHandler(SecurityDomainId::kChromeSync), NotNull());
  EXPECT_CALL(*GetEnrollmentHandler(SecurityDomainId::kChromeSync), Enroll)
      .WillOnce(base::test::RunOnceCallback<0>(
          std::vector<uint8_t>(), -1,
          TrustedVaultEnrollOutcomeForUMA::kKeyRotationFailed));
  {
    base::HistogramTester histogram_tester;
    base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> cb;
    EXPECT_CALL(cb, Run(IsEmpty(), -1));
    backend()->Enroll(kPrimaryAccount, SecurityDomainId::kChromeSync, cb.Get());
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.EnrollOutcome.ChromeSync",
        TrustedVaultEnrollOutcomeForUMA::kKeyRotationFailed,
        /*expected_bucket_count=*/1);
  }
  EXPECT_THAT(storage()->GetVaultKeys(kPrimaryAccount.gaia,
                                      SecurityDomainId::kChromeSync),
              ElementsAre(GetConstantTrustedVaultKey()));
  EXPECT_EQ(storage()->GetLastKeyVersion(kPrimaryAccount.gaia,
                                         SecurityDomainId::kChromeSync),
            kConstantKeyVersion);

  // Connection disabled.
  ResetBackend(/*connection=*/nullptr);
  SetPrimaryAccountWithUnknownAuthError(kPrimaryAccount);
  {
    base::HistogramTester histogram_tester;
    base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> cb;
    EXPECT_CALL(cb, Run(IsEmpty(), -1));
    backend()->Enroll(kPrimaryAccount, SecurityDomainId::kChromeSync, cb.Get());
    histogram_tester.ExpectTotalCount("TrustedVault.EnrollOutcome.ChromeSync",
                                      0);
  }
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldAbortEnrollOnPrimaryAccountChange) {
  const CoreAccountInfo kAccountInfo1 = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kAccountInfo2 = MakeAccountInfoWithGaiaId("user2");

  SetPrimaryAccountWithUnknownAuthError(kAccountInfo1);
  ASSERT_THAT(GetEnrollmentHandler(SecurityDomainId::kChromeSync), NotNull());
  base::WeakPtr<MockEnrollmentHandler> handler1 =
      GetEnrollmentHandler(SecurityDomainId::kChromeSync)->GetWeakPtr();

  base::HistogramTester histogram_tester;
  EnrollmentHandler::EnrollCallback handler_cb;
  EXPECT_CALL(*handler1, Enroll).WillOnce(MoveArg<0>(&handler_cb));
  base::MockCallback<StandaloneTrustedVaultBackend::EnrollCallback> enroll_cb;
  EXPECT_CALL(enroll_cb, Run).Times(0);
  backend()->Enroll(kAccountInfo1, SecurityDomainId::kChromeSync,
                    enroll_cb.Get());

  SetPrimaryAccountWithUnknownAuthError(kAccountInfo2);
  EXPECT_THAT(handler1, IsNull());
  // Even if a callback already posted before the primary account change runs
  // afterwards, it must be dropped.
  std::move(handler_cb)
      .Run(/*new_shared_key=*/{1, 2, 3, 4},
           /*new_key_version=*/1, TrustedVaultEnrollOutcomeForUMA::kSuccess);
  EXPECT_THAT(storage()->GetVaultKeys(kAccountInfo2.gaia,
                                      SecurityDomainId::kChromeSync),
              IsEmpty());
  histogram_tester.ExpectTotalCount("TrustedVault.EnrollOutcome.ChromeSync", 0);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnStorageUnavailableWithoutConnection) {
  const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user");
  file_access()->SetStoredLocalDomainsData(
      MakeLocalDataWithCachedGpmPin(account));
  ResetBackend(/*connection=*/nullptr);
  SetPrimaryAccountWithUnknownAuthError(account);

  EXPECT_EQ(
      backend()->GetCachedGpmPinState(account),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kStorageUnavailable));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnNotPrimaryAccountWhenNoPrimaryAccountSet) {
  const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user1");
  file_access()->SetStoredLocalDomainsData(
      MakeLocalDataWithCachedGpmPin(account));
  backend()->ReadDataFromDisk();

  EXPECT_EQ(
      backend()->GetCachedGpmPinState(account),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kNotPrimaryAccount));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnNotPrimaryAccountForEmptyAccount) {
  const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user1");
  SetPrimaryAccountWithUnknownAuthError(account);

  EXPECT_EQ(
      backend()->GetCachedGpmPinState(CoreAccountInfo()),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kNotPrimaryAccount));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnNulloptForPrimaryAccountWithoutCachedGpmPin) {
  const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user1");
  backend()->ReadDataFromDisk();
  SetPrimaryAccountWithUnknownAuthError(account);

  TrustedVaultGpmPinClient::GetCachedPinStateResult result =
      backend()->GetCachedGpmPinState(account);

  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->has_value());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnNotPrimaryAccountForNonPrimaryAccount) {
  const CoreAccountInfo kPrimary = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo kOther = MakeAccountInfoWithGaiaId("user2");
  file_access()->SetStoredLocalDomainsData(
      MakeLocalDataWithCachedGpmPin(kOther));
  backend()->ReadDataFromDisk();
  SetPrimaryAccountWithUnknownAuthError(kPrimary);

  EXPECT_EQ(
      backend()->GetCachedGpmPinState(kOther),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kNotPrimaryAccount));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnCachedGpmPinStateForPrimaryAccount) {
  const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user1");
  file_access()->SetStoredLocalDomainsData(
      MakeLocalDataWithCachedGpmPin(account));
  backend()->ReadDataFromDisk();
  SetPrimaryAccountWithUnknownAuthError(account);

  TrustedVaultGpmPinClient::GetCachedPinStateResult result =
      backend()->GetCachedGpmPinState(account);

  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->has_value());
  EXPECT_EQ(std::string_view((*result)->hashed_pin.scrypt_hash.secure_value()),
            std::string(HashedGpmPin::kScryptHashSize, 'p'));
  EXPECT_EQ((*result)->hashed_pin.hash_difficulty, 16384);
  EXPECT_EQ((*result)->hashed_pin.pin_form, GpmPinForm::kSixDigits);
  EXPECT_EQ((*result)->failed_attempts, 1);
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnNotPrimaryAccountAfterPrimaryAccountCleared) {
  const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user1");
  file_access()->SetStoredLocalDomainsData(
      MakeLocalDataWithCachedGpmPin(account));
  backend()->ReadDataFromDisk();
  SetPrimaryAccountWithUnknownAuthError(account);

  SetPrimaryAccountWithUnknownAuthError(std::nullopt);

  EXPECT_EQ(
      backend()->GetCachedGpmPinState(account),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kNotPrimaryAccount));
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnNulloptAfterSwitchingPrimaryAccountToAccountWithoutPin) {
  const CoreAccountInfo account_a = MakeAccountInfoWithGaiaId("user1");
  const CoreAccountInfo account_b = MakeAccountInfoWithGaiaId("user2");
  file_access()->SetStoredLocalDomainsData(
      MakeLocalDataWithCachedGpmPin(account_a));
  backend()->ReadDataFromDisk();
  SetPrimaryAccountWithUnknownAuthError(account_a);
  {
    TrustedVaultGpmPinClient::GetCachedPinStateResult result =
        backend()->GetCachedGpmPinState(account_a);
    ASSERT_TRUE(result.has_value());
    ASSERT_TRUE(result->has_value());
  }

  SetPrimaryAccountWithUnknownAuthError(account_b);

  TrustedVaultGpmPinClient::GetCachedPinStateResult result =
      backend()->GetCachedGpmPinState(account_b);
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->has_value());
}

TEST_F(StandaloneTrustedVaultBackendTest,
       ShouldReturnStorageUnavailableWhenUsingLegacyStorage) {
  const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user1");
  auto legacy_backend = StandaloneTrustedVaultBackend::CreateForTesting(
      std::make_unique<LegacyStandaloneTrustedVaultStorageAdapter>(
          LegacyStandaloneTrustedVaultStorage::CreateForTesting(
              std::make_unique<LegacyFakeFileAccess>())),
      std::make_unique<testing::NiceMock<MockDelegate>>(),
      std::make_unique<
          testing::NiceMock<MockTrustedVaultThrottlingConnection>>(),
      std::make_unique<TestLocalRecoveryFactorsFactory>(1),
      std::make_unique<TestEnrollmentHandlerFactory>());
  legacy_backend->ReadDataFromDisk();
  legacy_backend->SetPrimaryAccount(
      account, StandaloneTrustedVaultBackend::RefreshTokenErrorState::kUnknown);

  EXPECT_EQ(
      legacy_backend->GetCachedGpmPinState(account),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kStorageUnavailable));
}

class StandaloneTrustedVaultBackendGpmPinClearTest
    : public StandaloneTrustedVaultBackendTest,
      public testing::WithParamInterface<bool> {
 protected:
  StandaloneTrustedVaultBackendGpmPinClearTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{kTrustedVaultSharedRecoveryFactorsAndEncryption, true},
         {kTrustedVaultClearLocalStateOnReset, GetParam()}});
  }

  CoreAccountInfo SeedAccountWithCachedGpmPinAndKeys() {
    const CoreAccountInfo account = MakeAccountInfoWithGaiaId("user");
    file_access()->SetStoredLocalDomainsData(
        MakeLocalDataWithCachedGpmPin(account));
    backend()->ReadDataFromDisk();
    SetPrimaryAccountWithUnknownAuthError(account);
    backend()->StoreKeys(account.gaia, SecurityDomainId::kChromeSync,
                         {{1, 2, 3}}, /*last_key_version=*/1);
    backend()->StoreKeys(account.gaia, SecurityDomainId::kPasskeys, {{4, 5, 6}},
                         /*last_key_version=*/1);
    return account;
  }

  bool HasCachedGpmPin(const CoreAccountInfo& account) {
    TrustedVaultGpmPinClient::GetCachedPinStateResult result =
        backend()->GetCachedGpmPinState(account);
    EXPECT_TRUE(result.has_value());
    return result.has_value() && result->has_value();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(StandaloneTrustedVaultBackendGpmPinClearTest,
       ShouldPreserveCachedGpmPinStateOnOverlappingPasskeysRotation) {
  const CoreAccountInfo kAccount = SeedAccountWithCachedGpmPinAndKeys();

  backend()->StoreKeys(kAccount.gaia, SecurityDomainId::kPasskeys,
                       {{4, 5, 6}, {7, 8, 9}}, /*last_key_version=*/2);

  EXPECT_TRUE(HasCachedGpmPin(kAccount));
}

TEST_P(StandaloneTrustedVaultBackendGpmPinClearTest,
       ShouldPreserveCachedGpmPinStateOnChromeSyncReset) {
  const CoreAccountInfo kAccount = SeedAccountWithCachedGpmPinAndKeys();

  backend()->StoreKeys(kAccount.gaia, SecurityDomainId::kChromeSync,
                       {{7, 8, 9}}, /*last_key_version=*/1);

  EXPECT_TRUE(HasCachedGpmPin(kAccount));
}

TEST_P(StandaloneTrustedVaultBackendGpmPinClearTest,
       ShouldPreserveCachedGpmPinStateOnClearChromeSyncLocalData) {
  const CoreAccountInfo kAccount = SeedAccountWithCachedGpmPinAndKeys();

  backend()->ClearLocalDataForAccount(kAccount, SecurityDomainId::kChromeSync);

  EXPECT_TRUE(HasCachedGpmPin(kAccount));
}

TEST_P(StandaloneTrustedVaultBackendGpmPinClearTest,
       ShouldClearCachedGpmPinStateOnClearPasskeysLocalData) {
  const CoreAccountInfo kAccount = SeedAccountWithCachedGpmPinAndKeys();
  const int writes_before = file_access()->write_count();

  backend()->ClearLocalDataForAccount(kAccount, SecurityDomainId::kPasskeys);

  EXPECT_EQ(file_access()->write_count(), writes_before + 1);
  EXPECT_FALSE(HasCachedGpmPin(kAccount));
}

TEST_P(StandaloneTrustedVaultBackendGpmPinClearTest,
       ShouldClearCachedGpmPinStateOnDisjointPasskeysReset) {
  const CoreAccountInfo kAccount = SeedAccountWithCachedGpmPinAndKeys();
  ASSERT_TRUE(HasCachedGpmPin(kAccount));
  storage()->SetRecoveryFactorRegistered(
      kAccount.gaia, SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice, /*registered=*/true);
  const int writes_before = file_access()->write_count();

  backend()->StoreKeys(kAccount.gaia, SecurityDomainId::kPasskeys,
                       {{10, 11, 12}}, /*last_key_version=*/1);

  EXPECT_EQ(file_access()->write_count(), writes_before + 1);
  EXPECT_FALSE(HasCachedGpmPin(kAccount));
  EXPECT_EQ(storage()->IsRecoveryFactorRegistered(
                kAccount.gaia, SecurityDomainId::kPasskeys,
                LocalRecoveryFactorType::kPhysicalDevice),
            !GetParam());
}

TEST_P(StandaloneTrustedVaultBackendGpmPinClearTest,
       ShouldPreserveCachedGpmPinStateOnPasskeysRecoveryWithPrunedKeys) {
  const CoreAccountInfo kAccount = SeedAccountWithCachedGpmPinAndKeys();
  FakeLocalRecoveryFactor* recovery_factor =
      GetOrCreateRecoveryFactor(kAccount);
  recovery_factor->ExpectMaybeRegisterAndRunCallback(
      TrustedVaultRegistrationStatus::kSuccess, /*key_version=*/1,
      /*had_local_keys=*/true, SecurityDomainId::kPasskeys);
  ASSERT_TRUE(recovery_factor->IsRegistered(SecurityDomainId::kPasskeys));

  ASSERT_TRUE(
      backend()->MarkLocalKeysAsStale(kAccount, SecurityDomainId::kPasskeys));
  base::MockCallback<StandaloneTrustedVaultBackend::FetchKeysCallback> fetch_cb;
  backend()->FetchKeys(kAccount, SecurityDomainId::kPasskeys, fetch_cb.Get());

  const std::vector<uint8_t> kRotatedKey = {10, 11, 12};
  EXPECT_CALL(fetch_cb,
              Run(ElementsAre(TrustedVaultKeyAndVersion(kRotatedKey, 2))));
  recovery_factor->ExpectAttemptRecoveryAndRunCallback(
      LocalRecoveryFactor::RecoveryStatus::kSuccess, {kRotatedKey},
      /*last_vault_key_version=*/2, SecurityDomainId::kPasskeys);

  EXPECT_TRUE(HasCachedGpmPin(kAccount));
}

TEST_P(StandaloneTrustedVaultBackendGpmPinClearTest,
       ShouldPreserveCachedGpmPinStateOnInitialPasskeysStoreKeys) {
  const CoreAccountInfo kAccount = MakeAccountInfoWithGaiaId("user");
  file_access()->SetStoredLocalDomainsData(
      MakeLocalDataWithCachedGpmPin(kAccount));
  backend()->ReadDataFromDisk();
  SetPrimaryAccountWithUnknownAuthError(kAccount);
  ASSERT_TRUE(HasCachedGpmPin(kAccount));

  backend()->StoreKeys(kAccount.gaia, SecurityDomainId::kPasskeys, {{4, 5, 6}},
                       /*last_key_version=*/1);

  EXPECT_TRUE(HasCachedGpmPin(kAccount));
}

INSTANTIATE_TEST_SUITE_P(,
                         StandaloneTrustedVaultBackendGpmPinClearTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ClearLocalStateOnResetEnabled"
                                             : "ClearLocalStateOnResetDisabled";
                         });
}  // namespace

}  // namespace trusted_vault
