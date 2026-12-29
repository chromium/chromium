// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_backend.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/stl_util.h"
#include "base/strings/strcat.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/trusted_vault/chrome_sync_enrollment_handler.h"
#include "components/trusted_vault/domain_state_handler_impl.h"
#include "components/trusted_vault/enrollment_handler.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/gpm_pin_recovery_factor.h"
#include "components/trusted_vault/gpm_pin_recovery_factor_impl.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/physical_device_recovery_factor.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/proto_time_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_throttling_connection_impl.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"

#if BUILDFLAG(IS_MAC)
#include "components/trusted_vault/icloud_keychain_recovery_factor.h"
#endif

namespace trusted_vault {

namespace {

base::flat_set<SecurityDomainId> GetSupportedSecurityDomainIdValues() {
  if (base::FeatureList::IsEnabled(
          kTrustedVaultSharedRecoveryFactorsAndEncryption)) {
    return base::flat_set<SecurityDomainId>(kAllSecurityDomainIdValues.begin(),
                                            kAllSecurityDomainIdValues.end());
  }
  return base::flat_set<SecurityDomainId>(
      kSupportedSecurityDomainIdValues.begin(),
      kSupportedSecurityDomainIdValues.end());
}

// Note that it returns false upon transition from kUnknown to
// kNoPersistentAuthErrors.
bool PersistentAuthErrorWasResolved(
    StandaloneTrustedVaultBackend::RefreshTokenErrorState
        previous_refresh_token_error_state,
    StandaloneTrustedVaultBackend::RefreshTokenErrorState
        current_refresh_token_error_state) {
  return previous_refresh_token_error_state ==
             StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                 kPersistentAuthError &&
         current_refresh_token_error_state ==
             StandaloneTrustedVaultBackend::RefreshTokenErrorState::
                 kNoPersistentAuthErrors;
}

// Returns true if the suffix of `previous_keys` overlaps the prefix of
// `new_keys` with matching keys and versions (allowing older keys to be pruned
// from the front of `new_keys`, while requiring at least the last previous key
// to appear at the same version in `new_keys` and all earlier overlapping
// entries to match).
bool DoVaultKeysOverlap(
    base::span<const TrustedVaultKeyAndVersion> previous_keys,
    base::span<const TrustedVaultKeyAndVersion> new_keys) {
  if (previous_keys.empty() || new_keys.empty() ||
      previous_keys.back().key == GetConstantTrustedVaultKey()) {
    return false;
  }
  const auto match_it = std::ranges::find(new_keys, previous_keys.back());
  if (match_it == new_keys.end()) {
    return false;
  }
  const size_t match_index = static_cast<size_t>(match_it - new_keys.begin());
  const size_t overlap_len = std::min(previous_keys.size(), match_index + 1);
  return std::ranges::equal(
      previous_keys.last(overlap_len),
      new_keys.subspan(match_index + 1 - overlap_len, overlap_len));
}

TrustedVaultRecoverKeysOutcomeForUMA
GetRecoverKeysOutcomeForUMAFromRecoveryStatus(
    LocalRecoveryFactor::RecoveryStatus recovery_status) {
  switch (recovery_status) {
    case LocalRecoveryFactor::RecoveryStatus::kSuccess:
      return TrustedVaultRecoverKeysOutcomeForUMA::kSuccess;
    case LocalRecoveryFactor::RecoveryStatus::kNoNewKeys:
      return TrustedVaultRecoverKeysOutcomeForUMA::kNoNewKeys;
    case LocalRecoveryFactor::RecoveryStatus::kFailure:
    // TODO(b/587291121): Record a dedicated kSecurityDomainReset outcome.
    case LocalRecoveryFactor::RecoveryStatus::kSecurityDomainReset:
      return TrustedVaultRecoverKeysOutcomeForUMA::kFailure;
  }

  NOTREACHED();
}

TrustedVaultRecoveryFactorRegistrationOutcomeForUMA
GetRecoveryFactorRegistrationOutcomeForUMAFromResponse(
    TrustedVaultRegistrationStatus response_status) {
  switch (response_status) {
    case TrustedVaultRegistrationStatus::kRegistrationNotAttempted:
    case TrustedVaultRegistrationStatus::kRegistrationCancelled:
      NOTREACHED();
    case TrustedVaultRegistrationStatus::kSuccess:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::kSuccess;
    case TrustedVaultRegistrationStatus::kAlreadyRegistered:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::
          kAlreadyRegistered;
    case TrustedVaultRegistrationStatus::kLocalDataObsolete:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::
          kLocalDataObsolete;
    case TrustedVaultRegistrationStatus::kTransientAccessTokenFetchError:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::
          kTransientAccessTokenFetchError;
    case TrustedVaultRegistrationStatus::kPersistentAccessTokenFetchError:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::
          kPersistentAccessTokenFetchError;
    case TrustedVaultRegistrationStatus::
        kPrimaryAccountChangeAccessTokenFetchError:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::
          kPrimaryAccountChangeAccessTokenFetchError;
    case TrustedVaultRegistrationStatus::kNetworkError:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::kNetworkError;
    case TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::
          kSecurityDomainCreationNotAllowed;
    case TrustedVaultRegistrationStatus::kOtherError:
      return TrustedVaultRecoveryFactorRegistrationOutcomeForUMA::kOtherError;
  }
  NOTREACHED();
}

class LocalRecoveryFactorsFactoryImpl
    : public StandaloneTrustedVaultBackend::LocalRecoveryFactorsFactory {
 public:
#if BUILDFLAG(IS_MAC)
  explicit LocalRecoveryFactorsFactoryImpl(
      const std::string& icloud_keychain_access_group_prefix)
      : icloud_keychain_access_group_prefix_(
            icloud_keychain_access_group_prefix) {}
#else
  LocalRecoveryFactorsFactoryImpl() = default;
#endif
  LocalRecoveryFactorsFactoryImpl(const LocalRecoveryFactorsFactoryImpl&) =
      delete;
  ~LocalRecoveryFactorsFactoryImpl() override = default;

  LocalRecoveryFactorsFactoryImpl& operator=(
      const LocalRecoveryFactorsFactoryImpl&) = delete;

  std::vector<std::unique_ptr<LocalRecoveryFactor>> CreateLocalRecoveryFactors(
      StandaloneTrustedVaultStorage* storage,
      TrustedVaultThrottlingConnection* connection,
      const CoreAccountInfo& primary_account) override {
    std::vector<std::unique_ptr<LocalRecoveryFactor>> local_recovery_factors;
    local_recovery_factors.emplace_back(
        std::make_unique<PhysicalDeviceRecoveryFactor>(
            /*storage=*/storage, /*registration_storage=*/storage,
            /*key_storage=*/storage, connection, primary_account));
#if BUILDFLAG(IS_MAC)
    // Note: The iCloud Keychain recovery factor needs to come after the
    // physical device recovery factor.
    // Retrieval attempts are performed in order, and since retrieving using the
    // iCloud Keychain is significantly more heavy weight than from the physical
    // device recovery factor, we want to make sure that the latter is attempted
    // first.
    local_recovery_factors.emplace_back(
        std::make_unique<ICloudKeychainRecoveryFactor>(
            icloud_keychain_access_group_prefix_,
            /*registration_storage=*/storage, /*key_storage=*/storage,
            connection, primary_account));
#endif

    return local_recovery_factors;
  }

 private:
#if BUILDFLAG(IS_MAC)
  const std::string icloud_keychain_access_group_prefix_;
#endif
};

class EnrollmentHandlerFactoryImpl
    : public StandaloneTrustedVaultBackend::EnrollmentHandlerFactory {
 public:
  EnrollmentHandlerFactoryImpl() = default;
  EnrollmentHandlerFactoryImpl(const EnrollmentHandlerFactoryImpl&) = delete;
  EnrollmentHandlerFactoryImpl& operator=(const EnrollmentHandlerFactoryImpl&) =
      delete;
  ~EnrollmentHandlerFactoryImpl() override = default;

  // StandaloneTrustedVaultBackend::EnrollmentHandlerFactory:
  std::unique_ptr<EnrollmentHandler> CreateEnrollmentHandler(
      SecurityDomainId security_domain,
      const CoreAccountInfo& primary_account,
      KeyStorage* storage,
      TrustedVaultConnection* connection) override {
    switch (security_domain) {
      case SecurityDomainId::kChromeSync:
        return std::make_unique<ChromeSyncEnrollmentHandler>(
            primary_account, storage, connection);
      case SecurityDomainId::kPasskeys:
        return nullptr;
    }
    NOTREACHED();
  }
};

}  // namespace

StandaloneTrustedVaultBackend::PendingTrustedRecoveryMethod::
    PendingTrustedRecoveryMethod() = default;

StandaloneTrustedVaultBackend::PendingTrustedRecoveryMethod::
    PendingTrustedRecoveryMethod(PendingTrustedRecoveryMethod&&) = default;

StandaloneTrustedVaultBackend::PendingTrustedRecoveryMethod&
StandaloneTrustedVaultBackend::PendingTrustedRecoveryMethod::operator=(
    PendingTrustedRecoveryMethod&&) = default;

StandaloneTrustedVaultBackend::PendingTrustedRecoveryMethod::
    ~PendingTrustedRecoveryMethod() = default;

StandaloneTrustedVaultBackend::PendingGetIsRecoverabilityDegraded::
    PendingGetIsRecoverabilityDegraded() = default;

StandaloneTrustedVaultBackend::PendingGetIsRecoverabilityDegraded::
    PendingGetIsRecoverabilityDegraded(PendingGetIsRecoverabilityDegraded&&) =
        default;

StandaloneTrustedVaultBackend::PendingGetIsRecoverabilityDegraded&
StandaloneTrustedVaultBackend::PendingGetIsRecoverabilityDegraded::operator=(
    PendingGetIsRecoverabilityDegraded&&) = default;

StandaloneTrustedVaultBackend::PendingGetIsRecoverabilityDegraded::
    ~PendingGetIsRecoverabilityDegraded() = default;

StandaloneTrustedVaultBackend::OngoingFetchKeys::OngoingFetchKeys() = default;

StandaloneTrustedVaultBackend::OngoingFetchKeys::OngoingFetchKeys(
    OngoingFetchKeys&&) = default;

StandaloneTrustedVaultBackend::OngoingFetchKeys&
StandaloneTrustedVaultBackend::OngoingFetchKeys::operator=(OngoingFetchKeys&&) =
    default;

StandaloneTrustedVaultBackend::OngoingFetchKeys::~OngoingFetchKeys() = default;

StandaloneTrustedVaultBackend::StandaloneTrustedVaultBackend(
#if BUILDFLAG(IS_MAC)
    const std::string& icloud_keychain_access_group_prefix,
#endif
    std::unique_ptr<StandaloneTrustedVaultStorage> storage,
    std::unique_ptr<Delegate> delegate,
    std::unique_ptr<TrustedVaultConnection> connection)
    : storage_(std::move(storage)),
      delegate_(std::move(delegate)),
      connection_(connection
                      ? std::make_unique<TrustedVaultThrottlingConnectionImpl>(
                            std::move(connection),
                            storage_.get())
                      : nullptr),
#if BUILDFLAG(IS_MAC)
      local_recovery_factors_factory_(
          std::make_unique<LocalRecoveryFactorsFactoryImpl>(
              icloud_keychain_access_group_prefix)),
#else
      local_recovery_factors_factory_(
          std::make_unique<LocalRecoveryFactorsFactoryImpl>()),
#endif
      enrollment_handler_factory_(
          std::make_unique<EnrollmentHandlerFactoryImpl>()) {
}

StandaloneTrustedVaultBackend::StandaloneTrustedVaultBackend(
    std::unique_ptr<StandaloneTrustedVaultStorage> storage,
    std::unique_ptr<Delegate> delegate,
    std::unique_ptr<TrustedVaultThrottlingConnection> connection,
    std::unique_ptr<LocalRecoveryFactorsFactory> local_recovery_factors_factory,
    std::unique_ptr<EnrollmentHandlerFactory> enrollment_handler_factory)
    : storage_(std::move(storage)),
      delegate_(std::move(delegate)),
      connection_(std::move(connection)),
      local_recovery_factors_factory_(
          std::move(local_recovery_factors_factory)),
      enrollment_handler_factory_(std::move(enrollment_handler_factory)) {}

StandaloneTrustedVaultBackend::~StandaloneTrustedVaultBackend() = default;

// static
std::unique_ptr<StandaloneTrustedVaultBackend>
StandaloneTrustedVaultBackend::CreateForTesting(
    std::unique_ptr<StandaloneTrustedVaultStorage> storage,
    std::unique_ptr<StandaloneTrustedVaultBackend::Delegate> delegate,
    std::unique_ptr<TrustedVaultThrottlingConnection> connection,
    std::unique_ptr<LocalRecoveryFactorsFactory> local_recovery_factors_factory,
    std::unique_ptr<EnrollmentHandlerFactory> enrollment_handler_factory) {
  return base::WrapUnique(new StandaloneTrustedVaultBackend(
      std::move(storage), std::move(delegate), std::move(connection),
      std::move(local_recovery_factors_factory),
      std::move(enrollment_handler_factory)));
}

void StandaloneTrustedVaultBackend::OnDegradedRecoverabilityChanged(
    SecurityDomainId security_domain) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  delegate_->NotifyRecoverabilityDegradedChanged(security_domain);
}

void StandaloneTrustedVaultBackend::ReadDataFromDisk() {
  storage_->ReadDataFromDisk();
}

void StandaloneTrustedVaultBackend::FetchKeys(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    FetchKeysCallback callback) {
  DCHECK(!callback.is_null());
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));

  if (storage_->HasNonConstantKey(account_info.gaia, security_domain) &&
      !storage_->GetKeysMarkedAsStaleByConsumer(account_info.gaia,
                                                security_domain)) {
    // There are locally available keys, which weren't marked as stale. Keys
    // download attempt is not needed.
    FulfillFetchKeys(account_info.gaia, security_domain, std::move(callback),
                     /*status_for_uma=*/std::nullopt);
    return;
  }
  if (!connection_) {
    // Keys downloading is disabled.
    FulfillFetchKeys(account_info.gaia, security_domain, std::move(callback),
                     /*status_for_uma=*/std::nullopt);
    return;
  }
  if (!primary_account_.has_value() ||
      primary_account_->gaia != account_info.gaia) {
    // Keys download attempt is not possible because there is no primary
    // account.
    FulfillFetchKeys(account_info.gaia, security_domain, std::move(callback),
                     TrustedVaultRecoverKeysOutcomeForUMA::kNoPrimaryAccount);
    return;
  }
  auto it = ongoing_fetch_keys_.find(security_domain);
  if (it != ongoing_fetch_keys_.end()) {
    // Keys downloading is only supported for primary account, thus gaia_id
    // should be the same for |ongoing_fetch_keys_| and |account_info|.
    CHECK_EQ(it->second.gaia_id, primary_account_->gaia);
    CHECK_EQ(it->second.gaia_id, account_info.gaia);
    // Download keys request is in progress already, |callback| will be invoked
    // upon its completion.
    it->second.callbacks.emplace_back(std::move(callback));
    return;
  }

  OngoingFetchKeys ongoing_fetch;
  ongoing_fetch.gaia_id = account_info.gaia;
  ongoing_fetch.callbacks.emplace_back(std::move(callback));
  ongoing_fetch_keys_[security_domain] = std::move(ongoing_fetch);

  // |connection_| and |primary_account_| are checked to be present above, so
  // |local_recovery_factors| can't be empty.
  CHECK(!local_recovery_factors_.empty());
  AttemptRecoveryFactor(security_domain, 0);
}

void StandaloneTrustedVaultBackend::AttemptRecoveryFactor(
    SecurityDomainId security_domain,
    size_t local_recovery_factor) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  CHECK(local_recovery_factor >= 0 &&
        local_recovery_factor < local_recovery_factors_.size());
  local_recovery_factors_[local_recovery_factor]->AttemptRecovery(
      security_domain,
      base::BindOnce(&StandaloneTrustedVaultBackend::OnKeysRecovered,
                     primary_account_weak_ptr_factory_.GetWeakPtr(),
                     local_recovery_factor));
}

void StandaloneTrustedVaultBackend::StoreKeys(
    const GaiaId& gaia_id,
    SecurityDomainId security_domain,
    const std::vector<std::vector<uint8_t>>& keys,
    int last_key_version,
    std::optional<TrustedVaultUserActionTriggerForUMA> trigger) {
  if (gaia_id.empty()) {
    return;
  }
  StoreKeysInternal(gaia_id, security_domain, keys, last_key_version, trigger,
                    KeyUpdateOrigin::kExternal);
}

void StandaloneTrustedVaultBackend::StoreKeysInternal(
    const GaiaId& gaia_id,
    SecurityDomainId security_domain,
    const std::vector<std::vector<uint8_t>>& keys,
    int last_key_version,
    std::optional<TrustedVaultUserActionTriggerForUMA> trigger,
    KeyUpdateOrigin key_update_origin) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  // Setters will create a user vault if it doesn't exist yet.

  const bool keys_changed =
      keys != storage_->GetVaultKeys(gaia_id, security_domain);
  const bool disjoint_external_keys =
      key_update_origin == KeyUpdateOrigin::kExternal &&
      IsDisjointExternalStoreKeys(gaia_id, security_domain, keys,
                                  last_key_version);
  const bool reset_domain_state =
      disjoint_external_keys &&
      base::FeatureList::IsEnabled(kTrustedVaultClearLocalStateOnReset);
  const bool clear_gpm_pin_state =
      disjoint_external_keys && security_domain == SecurityDomainId::kPasskeys;

  storage_->BatchMutateStorage([&] {
    if (reset_domain_state) {
      // Clear all domain-scoped recovery state (registrations, throttling,
      // cached degraded recoverability, and local-data-obsolete flag) while
      // preserving shared user-level state and other security domains.
      storage_->ClearDomainDataForUser(gaia_id, security_domain);
    } else {
      // Having retrieved (or downloaded) new keys indicates that information
      // about past registration attempts (and probably failures) may no longer
      // be relevant.
      storage_->SetLastRegistrationReturnedLocalDataObsolete(
          gaia_id, security_domain, false);
    }
    if (clear_gpm_pin_state) {
      // GPM PIN is registered in the passkeys security domain; resetting
      // passkeys invalidates any locally cached GPM PIN state even when
      // `kTrustedVaultClearLocalStateOnReset` is disabled.
      storage_->ClearGpmPinState(gaia_id);
    }
    storage_->SetVaultKeys(gaia_id, security_domain, keys, last_key_version);
    storage_->SetKeysMarkedAsStaleByConsumer(gaia_id, security_domain, false);
  });
  if (primary_account_.has_value() && primary_account_->gaia == gaia_id &&
      reset_domain_state) {
    CancelOngoingRegistrations(security_domain);
    ResetDomainStateHandler(security_domain);
  }
  if (keys_changed) {
    delegate_->NotifyVaultKeysChanged(security_domain, trigger);
  }

  MaybeRegisterLocalRecoveryFactors(security_domain);
}

bool StandaloneTrustedVaultBackend::IsDisjointExternalStoreKeys(
    const GaiaId& gaia_id,
    SecurityDomainId security_domain,
    const std::vector<std::vector<uint8_t>>& new_keys,
    int new_last_key_version) const {
  if (!storage_->HasNonConstantKey(gaia_id, security_domain)) {
    RecordTrustedVaultStoreKeysStatus(
        security_domain,
        TrustedVaultStoreKeysStatusForUMA::kNoPriorNonConstantKeys);
    return false;
  }

  const std::vector<std::vector<uint8_t>> previous_keys =
      storage_->GetVaultKeys(gaia_id, security_domain);
  const int previous_last_key_version =
      storage_->GetLastKeyVersion(gaia_id, security_domain);
  if (new_keys == previous_keys &&
      new_last_key_version == previous_last_key_version) {
    RecordTrustedVaultStoreKeysStatus(
        security_domain, TrustedVaultStoreKeysStatusForUMA::kKeysUnchanged);
    return false;
  }

  if (DoVaultKeysOverlap(
          GetTrustedVaultKeysWithVersions(previous_keys,
                                          previous_last_key_version),
          GetTrustedVaultKeysWithVersions(new_keys, new_last_key_version))) {
    RecordTrustedVaultStoreKeysStatus(
        security_domain, TrustedVaultStoreKeysStatusForUMA::kOverlappingKeys);
    return false;
  }

  RecordTrustedVaultStoreKeysStatus(
      security_domain, TrustedVaultStoreKeysStatusForUMA::kDisjointKeys);
  return true;
}

void StandaloneTrustedVaultBackend::SetPrimaryAccount(
    const std::optional<CoreAccountInfo>& primary_account,
    RefreshTokenErrorState refresh_token_error_state) {
  const RefreshTokenErrorState previous_refresh_token_error_state =
      refresh_token_error_state_;
  refresh_token_error_state_ = refresh_token_error_state;

  if (primary_account == primary_account_) {
    // Still need to complete deferred deletion, e.g. if primary account was
    // cleared before browser shutdown but not handled here.
    RemoveNonPrimaryAccountKeysIfMarkedForDeletion();

    // A persistent auth error could have just been resolved.
    if (PersistentAuthErrorWasResolved(previous_refresh_token_error_state,
                                       refresh_token_error_state_)) {
      MaybeProcessPendingTrustedRecoveryMethods();
      MaybeRegisterLocalRecoveryFactorsForAllDomains();

      for (const auto& [domain, handler] : domain_state_handlers_) {
        handler->HintDegradedRecoverabilityChanged(
            TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::
                kPersistentAuthErrorResolved);
      }
    }

    return;
  }

  primary_account_ = primary_account;
  primary_account_weak_ptr_factory_.InvalidateWeakPtrs();
  domain_state_handlers_.clear();
  ongoing_add_recovery_method_requests_.clear();
  // This aborts all ongoing recoveries / registrations.
  local_recovery_factors_.clear();
  gpm_pin_recovery_factor_.reset();
  ongoing_registration_attempts_.clear();
  enrollment_handlers_.clear();
  RemoveNonPrimaryAccountKeysIfMarkedForDeletion();
  // Make sure to call pending callbacks, now that ongoing recoveries were
  // aborted.
  FulfillAllOngoingFetchKeys(TrustedVaultRecoverKeysOutcomeForUMA::kAborted);

  if (!primary_account_.has_value()) {
    NotifyIdleForTestingIfNecessary();
    return;
  }

  if (connection_) {
    // `storage_` and `connection_` outlive `local_recovery_factors_` and
    // `gpm_pin_recovery_factor_`, so passing raw pointers is ok.
    local_recovery_factors_ =
        local_recovery_factors_factory_->CreateLocalRecoveryFactors(
            storage_.get(), connection_.get(), *primary_account_);
    gpm_pin_recovery_factor_ = std::make_unique<GpmPinRecoveryFactorImpl>(
        *primary_account_, /*pin_storage=*/storage_.get(),
        /*key_storage=*/storage_.get(), connection_.get(),
        /*recovery_key_store_connection=*/nullptr);

    for (SecurityDomainId domain : GetSupportedSecurityDomainIdValues()) {
      domain_state_handlers_[domain] = std::make_unique<DomainStateHandlerImpl>(
          connection_.get(), /*delegate=*/this,
          /*degraded_recoverability_storage=*/storage_.get(),
          /*key_storage=*/storage_.get(), primary_account_.value(), domain);
      enrollment_handlers_[domain] =
          enrollment_handler_factory_->CreateEnrollmentHandler(
              domain, *primary_account_, storage_.get(), connection_.get());
    }
  }

  // Process pending get recoverability degraded requests if they belong to
  // primary account.
  // TODO(crbug.com/40255601): |pending_get_is_recoverability_degraded_| should
  // be redundant now. GetRecoverabilityIsDegraded() should be called after
  // SetPrimaryAccount(). This logic is similar to FetchKeys() reporting
  // kNoPrimaryAccount, once there is data confirming that this bucked is not
  // recorded, it should be safe to remove.
  std::vector<PendingGetIsRecoverabilityDegraded> pending_degraded =
      std::exchange(pending_get_is_recoverability_degraded_, {});
  for (auto& pending : pending_degraded) {
    if (pending.account_info == *primary_account_) {
      auto it = domain_state_handlers_.find(pending.security_domain);
      if (it != domain_state_handlers_.end()) {
        it->second->GetIsRecoverabilityDegraded(
            std::move(pending.completion_callback));
      } else {
        std::move(pending.completion_callback).Run(false);
      }
    }
  }

  MaybeRegisterLocalRecoveryFactorsForAllDomains();
  MaybeProcessPendingTrustedRecoveryMethods();
  NotifyIdleForTestingIfNecessary();
}

void StandaloneTrustedVaultBackend::UpdateAccountsInCookieJarInfo(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info) {
  base::flat_set<GaiaId> known_gaia_ids;
  for (const gaia::ListedAccount& account :
       accounts_in_cookie_jar_info.GetAllAccounts()) {
    known_gaia_ids.insert(account.gaia_id);
  }
  storage_->ClearDataForUnknownUsersOrMarkForDeletion(
      known_gaia_ids,
      primary_account_ ? std::optional(primary_account_->gaia) : std::nullopt);
}

bool StandaloneTrustedVaultBackend::MarkLocalKeysAsStale(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  if (!storage_->HasNonConstantKey(account_info.gaia, security_domain) ||
      storage_->GetKeysMarkedAsStaleByConsumer(account_info.gaia,
                                               security_domain)) {
    // No non-constant keys available for `account_info` or they are already
    // marked as stale.
    return false;
  }

  storage_->SetKeysMarkedAsStaleByConsumer(account_info.gaia, security_domain,
                                           true);
  return true;
}

void StandaloneTrustedVaultBackend::GetIsRecoverabilityDegraded(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    base::OnceCallback<void(bool)> cb) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  if (account_info == primary_account_) {
    auto it = domain_state_handlers_.find(security_domain);
    if (it != domain_state_handlers_.end()) {
      it->second->GetIsRecoverabilityDegraded(std::move(cb));
    } else {
      std::move(cb).Run(false);
    }
    return;
  }
  PendingGetIsRecoverabilityDegraded pending;
  pending.account_info = account_info;
  pending.security_domain = security_domain;
  pending.completion_callback = std::move(cb);
  pending_get_is_recoverability_degraded_.push_back(std::move(pending));
}

void StandaloneTrustedVaultBackend::AddTrustedRecoveryMethod(
    const GaiaId& gaia_id,
    SecurityDomainId security_domain,
    const std::vector<uint8_t>& public_key,
    int method_type_hint,
    base::OnceCallback<void(bool)> cb) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  if (public_key.empty()) {
    std::move(cb).Run(false);
    return;
  }

  if (!primary_account_.has_value() ||
      refresh_token_error_state_ ==
          RefreshTokenErrorState::kPersistentAuthError) {
    // Clear any pending requests for other accounts.
    // TODO: Consider invoking `completion_callback` instead of silently
    // dropping pending recovery methods.
    std::erase_if(pending_trusted_recovery_methods_,
                  [&gaia_id](const PendingTrustedRecoveryMethod& pending) {
                    return pending.gaia_id != gaia_id;
                  });

    // Defer until SetPrimaryAccount() gets called and there are no persistent
    // auth errors. Note that the latter is important, because this method can
    // be called while the auth error is being resolved and there is no order
    // guarantee.
    PendingTrustedRecoveryMethod pending;
    pending.gaia_id = gaia_id;
    pending.security_domain = security_domain;
    pending.public_key = public_key;
    pending.method_type_hint = method_type_hint;
    pending.completion_callback = std::move(cb);
    pending_trusted_recovery_methods_.push_back(std::move(pending));
    return;
  }
  CHECK(pending_trusted_recovery_methods_.empty());

  if (primary_account_->gaia != gaia_id) {
    std::move(cb).Run(false);
    return;
  }

  const std::vector<std::vector<uint8_t>> vault_keys =
      storage_->GetVaultKeys(gaia_id, security_domain);
  const int last_key_version =
      storage_->GetLastKeyVersion(gaia_id, security_domain);

  if (vault_keys.empty()) {
    // Can't add recovery method while there are no local keys.
    std::move(cb).Run(false);
    return;
  }

  std::unique_ptr<SecureBoxPublicKey> imported_public_key =
      SecureBoxPublicKey::CreateByImport(public_key);
  if (!imported_public_key) {
    // Invalid public key.
    std::move(cb).Run(false);
    return;
  }

  last_added_recovery_method_public_key_for_testing_ = public_key;

  if (!connection_) {
    // Feature disabled.
    std::move(cb).Run(false);
    return;
  }

  ongoing_add_recovery_method_requests_[security_domain] =
      connection_->RegisterAuthenticationFactor(
          *primary_account_, security_domain,
          GetTrustedVaultKeysWithVersions(vault_keys, last_key_version),
          *imported_public_key,
          UnspecifiedAuthenticationFactorType(method_type_hint),
          base::BindOnce(
              &StandaloneTrustedVaultBackend::OnTrustedRecoveryMethodAdded,
              primary_account_weak_ptr_factory_.GetWeakPtr(), security_domain,
              std::move(cb)));
}

void StandaloneTrustedVaultBackend::IsEnrolled(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    IsEnrolledCallback cb) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  // TODO(crbug.com/597707930): Implement enrollment status checking.
  std::move(cb).Run(false, TrustedVaultClient::Staleness::kUnknown);
}

void StandaloneTrustedVaultBackend::CanEnroll(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    base::OnceCallback<void(bool)> cb) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  if (!connection_) {
    // Feature disabled.
    std::move(cb).Run(false);
    return;
  }
  if (!primary_account_.has_value() ||
      primary_account_->gaia != account_info.gaia) {
    RecordTrustedVaultCanEnrollOutcome(
        security_domain, TrustedVaultCanEnrollOutcomeForUMA::kNoPrimaryAccount);
    std::move(cb).Run(false);
    return;
  }
  auto it = enrollment_handlers_.find(security_domain);
  CHECK(it != enrollment_handlers_.end());
  if (!it->second) {
    RecordTrustedVaultCanEnrollOutcome(
        security_domain,
        TrustedVaultCanEnrollOutcomeForUMA::kUnsupportedSecurityDomain);
    std::move(cb).Run(false);
    return;
  }
  if (refresh_token_error_state_ ==
      RefreshTokenErrorState::kPersistentAuthError) {
    RecordTrustedVaultCanEnrollOutcome(
        security_domain,
        TrustedVaultCanEnrollOutcomeForUMA::kPersistentAuthError);
    std::move(cb).Run(false);
    return;
  }
  it->second->CanEnroll(
      base::BindOnce(&StandaloneTrustedVaultBackend::OnCanEnrollCompleted,
                     primary_account_weak_ptr_factory_.GetWeakPtr(),
                     security_domain, std::move(cb)));
}

void StandaloneTrustedVaultBackend::OnCanEnrollCompleted(
    SecurityDomainId security_domain,
    base::OnceCallback<void(bool)> cb,
    bool can_enroll,
    TrustedVaultCanEnrollOutcomeForUMA outcome) {
  CHECK(primary_account_.has_value());
  RecordTrustedVaultCanEnrollOutcome(security_domain, outcome);
  std::move(cb).Run(can_enroll);
}

void StandaloneTrustedVaultBackend::Enroll(const CoreAccountInfo& account_info,
                                           SecurityDomainId security_domain,
                                           EnrollCallback cb) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  if (!connection_) {
    // Feature disabled.
    std::move(cb).Run(std::vector<uint8_t>(), -1);
    return;
  }
  if (!primary_account_.has_value() ||
      primary_account_->gaia != account_info.gaia) {
    RecordTrustedVaultEnrollOutcome(
        security_domain, TrustedVaultEnrollOutcomeForUMA::kNoPrimaryAccount);
    std::move(cb).Run(std::vector<uint8_t>(), -1);
    return;
  }
  auto it = enrollment_handlers_.find(security_domain);
  CHECK(it != enrollment_handlers_.end());
  if (!it->second) {
    RecordTrustedVaultEnrollOutcome(
        security_domain,
        TrustedVaultEnrollOutcomeForUMA::kUnsupportedSecurityDomain);
    std::move(cb).Run(std::vector<uint8_t>(), -1);
    return;
  }
  if (refresh_token_error_state_ ==
      RefreshTokenErrorState::kPersistentAuthError) {
    RecordTrustedVaultEnrollOutcome(
        security_domain, TrustedVaultEnrollOutcomeForUMA::kPersistentAuthError);
    std::move(cb).Run(std::vector<uint8_t>(), -1);
    return;
  }
  it->second->Enroll(
      base::BindOnce(&StandaloneTrustedVaultBackend::OnEnrolled,
                     primary_account_weak_ptr_factory_.GetWeakPtr(),
                     security_domain, std::move(cb)));
}

void StandaloneTrustedVaultBackend::OnEnrolled(
    SecurityDomainId security_domain,
    EnrollCallback cb,
    const std::vector<uint8_t>& new_shared_key,
    int new_key_version,
    TrustedVaultEnrollOutcomeForUMA outcome) {
  CHECK(primary_account_.has_value());
  RecordTrustedVaultEnrollOutcome(security_domain, outcome);
  if (!new_shared_key.empty()) {
    std::vector<std::vector<uint8_t>> keys =
        storage_->GetVaultKeys(primary_account_->gaia, security_domain);
    keys.push_back(new_shared_key);
    StoreKeys(primary_account_->gaia, security_domain, keys, new_key_version);

    auto it = domain_state_handlers_.find(security_domain);
    if (it != domain_state_handlers_.end()) {
      it->second->HintDegradedRecoverabilityChanged(
          TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::kEnrolled);
    }
  }
  std::move(cb).Run(new_shared_key, new_key_version);
}

void StandaloneTrustedVaultBackend::ClearLocalDataForAccount(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  storage_->BatchMutateStorage([&] {
    storage_->ClearDomainDataForUser(account_info.gaia, security_domain);
    if (security_domain == SecurityDomainId::kPasskeys) {
      storage_->ClearGpmPinState(account_info.gaia);
    }
  });

  // This codepath is invoked as part of sync reset. While sync reset can cause
  // resetting the primary account, this is not the case for ChromeOS and Butter
  // mode. Trigger recovery factor registration immediately for the primary
  // account as it can succeed in these cases.
  if (primary_account_.has_value() &&
      primary_account_->gaia == account_info.gaia) {
    if (base::FeatureList::IsEnabled(kTrustedVaultClearLocalStateOnReset)) {
      CancelOngoingRegistrations(security_domain);
      ResetDomainStateHandler(security_domain);
    }
    MaybeRegisterLocalRecoveryFactors(security_domain);
  }
  NotifyIdleForTestingIfNecessary();
}

TrustedVaultGpmPinClient::GetCachedPinStateResult
StandaloneTrustedVaultBackend::GetCachedGpmPinState(
    const CoreAccountInfo& account_info) const {
  if (account_info.gaia.empty() || !primary_account_.has_value() ||
      primary_account_->gaia != account_info.gaia) {
    return base::unexpected(
        TrustedVaultGpmPinClient::CachedPinStateError::kNotPrimaryAccount);
  }
  if (!gpm_pin_recovery_factor_) {
    return base::unexpected(
        TrustedVaultGpmPinClient::CachedPinStateError::kStorageUnavailable);
  }
  return gpm_pin_recovery_factor_->GetCachedPinState().transform_error(
      [](GpmPinStorage::Error error) {
        switch (error) {
          case GpmPinStorage::Error::kStorageUnavailable:
            return TrustedVaultGpmPinClient::CachedPinStateError::
                kStorageUnavailable;
        }
        NOTREACHED();
      });
}

void StandaloneTrustedVaultBackend::CancelOngoingRegistrations(
    SecurityDomainId security_domain) {
  for (auto& factor : local_recovery_factors_) {
    factor->CancelOngoingRegistrations(security_domain);
  }
}

void StandaloneTrustedVaultBackend::ResetDomainStateHandler(
    SecurityDomainId security_domain) {
  auto handler_it = domain_state_handlers_.find(security_domain);
  if (handler_it != domain_state_handlers_.end()) {
    handler_it->second->Reset();
  }
}

std::optional<CoreAccountInfo>
StandaloneTrustedVaultBackend::GetPrimaryAccountForTesting() const {
  return primary_account_;
}

std::vector<uint8_t>
StandaloneTrustedVaultBackend::GetLastAddedRecoveryMethodPublicKeyForTesting()
    const {
  return last_added_recovery_method_public_key_for_testing_;
}

bool StandaloneTrustedVaultBackend::HasPendingTrustedRecoveryMethodForTesting()
    const {
  return !pending_trusted_recovery_methods_.empty();
}

void StandaloneTrustedVaultBackend::MaybeRegisterLocalRecoveryFactors(
    SecurityDomainId security_domain) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  // TODO(crbug.com/40255601): in case of transient failure this function is
  // likely to be not called until the browser restart; implement retry logic.

  const bool should_record_metrics =
      !recovery_factor_registration_state_recorded_to_uma_.contains(
          security_domain);
  for (auto& factor : local_recovery_factors_) {
    const LocalRecoveryFactorType factor_type = factor->GetRecoveryFactorType();
    ongoing_registration_attempts_[{security_domain, factor_type}]++;
    const std::optional<TrustedVaultRecoveryFactorRegistrationStateForUMA>
        registration_state = factor->MaybeRegister(
            security_domain,
            base::BindOnce(
                &StandaloneTrustedVaultBackend::OnRecoveryFactorRegistered,
                primary_account_weak_ptr_factory_.GetWeakPtr(), factor_type));

    if (registration_state.has_value() && should_record_metrics) {
      recovery_factor_registration_state_recorded_to_uma_.insert(
          security_domain);
      base::UmaHistogramBoolean(
          base::StrCat({"TrustedVault.RecoveryFactorRegistered.",
                        GetLocalRecoveryFactorNameForUma(factor_type), ".",
                        GetSecurityDomainNameForUma(security_domain)}),
          factor->IsRegistered(security_domain));
      RecordTrustedVaultRecoveryFactorRegistrationState(
          factor_type, security_domain, *registration_state);
    }
  }
}

void StandaloneTrustedVaultBackend::
    MaybeRegisterLocalRecoveryFactorsForAllDomains() {
  for (SecurityDomainId domain : GetSupportedSecurityDomainIdValues()) {
    MaybeRegisterLocalRecoveryFactors(domain);
  }
}

void StandaloneTrustedVaultBackend::
    MaybeProcessPendingTrustedRecoveryMethods() {
  if (!primary_account_.has_value() ||
      refresh_token_error_state_ ==
          RefreshTokenErrorState::kPersistentAuthError ||
      pending_trusted_recovery_methods_.empty() ||
      // Note: all gaia_id's in pending_trusted_recovery_methods_ are guaranteed
      // to be equal, see AddTrustedRecoveryMethod().
      pending_trusted_recovery_methods_[0].gaia_id != primary_account_->gaia) {
    return;
  }

  std::vector<PendingTrustedRecoveryMethod> methods =
      std::exchange(pending_trusted_recovery_methods_, {});
  for (auto& recovery_method : methods) {
    CHECK_EQ(recovery_method.gaia_id, primary_account_->gaia);
    AddTrustedRecoveryMethod(
        recovery_method.gaia_id, recovery_method.security_domain,
        recovery_method.public_key, recovery_method.method_type_hint,
        std::move(recovery_method.completion_callback));
  }

  CHECK(pending_trusted_recovery_methods_.empty());
}

void StandaloneTrustedVaultBackend::OnRecoveryFactorRegistered(
    LocalRecoveryFactorType local_recovery_factor_type,
    SecurityDomainId security_domain,
    TrustedVaultRegistrationStatus status,
    int key_version,
    bool had_local_keys) {
  CHECK(primary_account_.has_value());
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));

  auto it = ongoing_registration_attempts_.find(
      {security_domain, local_recovery_factor_type});
  CHECK(it != ongoing_registration_attempts_.end());
  CHECK_GT(it->second, 0);
  if (--it->second == 0) {
    ongoing_registration_attempts_.erase(it);
  }

  if (status == TrustedVaultRegistrationStatus::kRegistrationNotAttempted ||
      status == TrustedVaultRegistrationStatus::kRegistrationCancelled) {
    NotifyIdleForTestingIfNecessary();
    return;
  }

  RecordTrustedVaultRecoveryFactorRegistrationOutcome(
      local_recovery_factor_type, security_domain,
      GetRecoveryFactorRegistrationOutcomeForUMAFromResponse(status));

  switch (status) {
    case TrustedVaultRegistrationStatus::kRegistrationNotAttempted:
    case TrustedVaultRegistrationStatus::kRegistrationCancelled:
      NOTREACHED();
    case TrustedVaultRegistrationStatus::kSuccess:
    case TrustedVaultRegistrationStatus::kAlreadyRegistered:
      if (!had_local_keys &&
          SupportsConstantKeyPreEnrollment(security_domain)) {
        // Recover factor registration was triggered while no local non-constant
        // keys were available. Detected server-side key should be stored upon
        // successful completion (or if recovery factor was already registered,
        // e.g. previous response wasn't handled properly), but absence of
        // keys (non-constant or constant) still needs to be checked before that
        // - there might be StoreKeys() call during handling the request.
        if (storage_->GetVaultKeys(primary_account_->gaia, security_domain)
                .empty()) {
          storage_->SetVaultKeys(primary_account_->gaia, security_domain,
                                 {GetConstantTrustedVaultKey()}, key_version);
        }
      }
      break;
    case TrustedVaultRegistrationStatus::kLocalDataObsolete:
    case TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed:
      // Local recovery factors remember these failures until fresh keys are
      // stored, so there is no need for throttling.
      break;
    case TrustedVaultRegistrationStatus::kTransientAccessTokenFetchError:
    case TrustedVaultRegistrationStatus::kPersistentAccessTokenFetchError:
    case TrustedVaultRegistrationStatus::
        kPrimaryAccountChangeAccessTokenFetchError:
    case TrustedVaultRegistrationStatus::kNetworkError:
      // Request wasn't sent to the server, so there is no need for throttling.
      break;
    case TrustedVaultRegistrationStatus::kOtherError:
      connection_->RecordFailedRequestForThrottling(*primary_account_,
                                                    security_domain);
      break;
  }
  NotifyIdleForTestingIfNecessary();
}

void StandaloneTrustedVaultBackend::OnKeysRecovered(
    size_t current_local_recovery_factor,
    SecurityDomainId security_domain,
    LocalRecoveryFactor::RecoveryStatus recovery_status,
    const std::vector<std::vector<uint8_t>>& downloaded_vault_keys,
    int last_vault_key_version) {
  CHECK(primary_account_.has_value());
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  // This method should be called only as a result of fetching keys attributed
  // to current |ongoing_fetch_keys_|.
  auto it = ongoing_fetch_keys_.find(security_domain);
  CHECK(it != ongoing_fetch_keys_.end());
  CHECK_EQ(it->second.gaia_id, primary_account_->gaia);

  bool should_attempt_next_recovery_factor = true;
  switch (recovery_status) {
    case LocalRecoveryFactor::RecoveryStatus::kSuccess: {
      // |downloaded_vault_keys| doesn't necessary have all keys known to the
      // backend, because some old keys may have been deleted from the server
      // already. Not preserving old keys is acceptable and desired here, since
      // the opposite can make some operations (such as registering
      // authentication factors) impossible. Preserve local recovery factor
      // registrations even if the server pruned all previously known keys, as
      // this recovery factor just verified domain continuity.
      StoreKeysInternal(primary_account_->gaia, security_domain,
                        downloaded_vault_keys, last_vault_key_version,
                        /*trigger=*/std::nullopt, KeyUpdateOrigin::kRecovery);
      should_attempt_next_recovery_factor = false;
      break;
    }
    case LocalRecoveryFactor::RecoveryStatus::kNoNewKeys: {
      // Persist the keys even though there are no new ones, since some old keys
      // could be removed from the server.
      StoreKeysInternal(primary_account_->gaia, security_domain,
                        downloaded_vault_keys, last_vault_key_version,
                        /*trigger=*/std::nullopt, KeyUpdateOrigin::kRecovery);
      // The server state for different recovery factors is guaranteed to be the
      // same (i.e. they'd return the same keys). So there's no point in trying
      // other recovery factors in this case.
      should_attempt_next_recovery_factor = false;
      break;
    }
    case LocalRecoveryFactor::RecoveryStatus::kFailure:
    // TODO(b/587291121): Clear local domain state and continue to remaining
    // recovery factors on confirmed reset.
    case LocalRecoveryFactor::RecoveryStatus::kSecurityDomainReset:
      break;
  }

  if (should_attempt_next_recovery_factor) {
    const size_t next_local_recovery_factor = current_local_recovery_factor + 1;
    if (next_local_recovery_factor < local_recovery_factors_.size()) {
      AttemptRecoveryFactor(security_domain, next_local_recovery_factor);
      return;
    }
  }

  // We don't want to attempt the next recovery factor, or we ran out of local
  // recovery factors to try. Give up with the status from the last recovery
  // factor.
  FulfillOngoingFetchKeys(
      security_domain,
      GetRecoverKeysOutcomeForUMAFromRecoveryStatus(recovery_status));
}

void StandaloneTrustedVaultBackend::OnTrustedRecoveryMethodAdded(
    SecurityDomainId security_domain,
    base::OnceCallback<void(bool)> cb,
    TrustedVaultRegistrationStatus status,
    int unused_epoch) {
  CHECK(primary_account_.has_value());
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  ongoing_add_recovery_method_requests_.erase(security_domain);

  switch (status) {
    case TrustedVaultRegistrationStatus::kRegistrationNotAttempted:
    case TrustedVaultRegistrationStatus::kRegistrationCancelled:
      // Those states are never reported by
      // TrustedVaultConnection::RegisterAuthenticationFactor.
      NOTREACHED();
    case TrustedVaultRegistrationStatus::kSuccess:
    case TrustedVaultRegistrationStatus::kAlreadyRegistered:
      std::move(cb).Run(true);
      break;
    case TrustedVaultRegistrationStatus::kLocalDataObsolete:
    case TrustedVaultRegistrationStatus::kTransientAccessTokenFetchError:
    case TrustedVaultRegistrationStatus::kPersistentAccessTokenFetchError:
    case TrustedVaultRegistrationStatus::
        kPrimaryAccountChangeAccessTokenFetchError:
    case TrustedVaultRegistrationStatus::kNetworkError:
    case TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed:
    case TrustedVaultRegistrationStatus::kOtherError:
      std::move(cb).Run(false);
      break;
  }

  auto it = domain_state_handlers_.find(security_domain);
  if (it != domain_state_handlers_.end()) {
    it->second->HintDegradedRecoverabilityChanged(
        TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::
            kRecoveryMethodAdded);
  }
  NotifyIdleForTestingIfNecessary();
}

void StandaloneTrustedVaultBackend::FulfillOngoingFetchKeys(
    SecurityDomainId security_domain,
    std::optional<TrustedVaultRecoverKeysOutcomeForUMA> status_for_uma) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  auto it = ongoing_fetch_keys_.find(security_domain);
  if (it == ongoing_fetch_keys_.end()) {
    return;
  }

  // Invoking callbacks may in theory cause side effects (like changing
  // |ongoing_fetch_keys_|), making a local copy to avoid them.
  OngoingFetchKeys ongoing_fetch_keys = std::move(it->second);
  ongoing_fetch_keys_.erase(it);

  for (auto& callback : ongoing_fetch_keys.callbacks) {
    FulfillFetchKeys(ongoing_fetch_keys.gaia_id, security_domain,
                     std::move(callback), status_for_uma);
  }
}

void StandaloneTrustedVaultBackend::FulfillAllOngoingFetchKeys(
    std::optional<TrustedVaultRecoverKeysOutcomeForUMA> status_for_uma) {
  auto ongoing_fetch_keys_map = std::move(ongoing_fetch_keys_);
  ongoing_fetch_keys_.clear();

  for (auto& [security_domain, ongoing_fetch] : ongoing_fetch_keys_map) {
    for (auto& callback : ongoing_fetch.callbacks) {
      FulfillFetchKeys(ongoing_fetch.gaia_id, security_domain,
                       std::move(callback), status_for_uma);
    }
  }
}

void StandaloneTrustedVaultBackend::FulfillFetchKeys(
    const GaiaId& gaia_id,
    SecurityDomainId security_domain,
    FetchKeysCallback callback,
    std::optional<TrustedVaultRecoverKeysOutcomeForUMA> status_for_uma) {
  CHECK(GetSupportedSecurityDomainIdValues().contains(security_domain));
  if (status_for_uma.has_value()) {
    RecordTrustedVaultRecoverKeysOutcome(security_domain, *status_for_uma);
  }

  std::vector<std::vector<uint8_t>> vault_keys =
      storage_->GetVaultKeys(gaia_id, security_domain);
  if (!vault_keys.empty() &&
      vault_keys.front() == GetConstantTrustedVaultKey()) {
    vault_keys.erase(vault_keys.begin());
  }
  const int last_key_version =
      storage_->GetLastKeyVersion(gaia_id, security_domain);

  std::move(callback).Run(
      GetTrustedVaultKeysWithVersions(vault_keys, last_key_version));
  NotifyIdleForTestingIfNecessary();
}

void StandaloneTrustedVaultBackend::
    RemoveNonPrimaryAccountKeysIfMarkedForDeletion() {
  storage_->ClearDataForUsersMarkedForDeletion(
      primary_account_ ? std::optional(primary_account_->gaia) : std::nullopt);
}

void StandaloneTrustedVaultBackend::WaitForIdleForTesting(
    base::OnceClosure cb) {
  idle_callbacks_for_testing_.push_back(std::move(cb));
  NotifyIdleForTestingIfNecessary();
}

void StandaloneTrustedVaultBackend::NotifyIdleForTestingIfNecessary() {
  if (idle_callbacks_for_testing_.empty()) {
    return;
  }

  if (!ongoing_fetch_keys_.empty() || !ongoing_registration_attempts_.empty() ||
      !ongoing_add_recovery_method_requests_.empty() ||
      !pending_trusted_recovery_methods_.empty() ||
      !pending_get_is_recoverability_degraded_.empty()) {
    return;
  }

  std::vector<base::OnceClosure> callbacks =
      std::exchange(idle_callbacks_for_testing_, {});
  for (auto& cb : callbacks) {
    std::move(cb).Run();
  }
}

}  // namespace trusted_vault
