// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_LOCAL_DOMAINS_STORAGE_H_
#define COMPONENTS_TRUSTED_VAULT_LOCAL_DOMAINS_STORAGE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "base/memory/scoped_refptr.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "crypto/process_bound_string.h"
#include "google_apis/gaia/gaia_id.h"

namespace os_crypt_async {
class Encryptor;
}  // namespace os_crypt_async

namespace trusted_vault {

struct GpmPinState;
struct ProductKeyAndVersion;

// Multi-domain storage engine implementing StandaloneTrustedVaultStorage backed
// by `local_domains_data.proto`.
//
// Empty `GaiaId` entries are dropped on `ReadDataFromDisk()`, ignored on
// reads, clears (including `SetProductKeys()` with empty keys), and cleanup
// with an empty `primary_account_gaia_id`, and rejected with a `CHECK` on
// mutating writes.
class LocalDomainsStorage : public StandaloneTrustedVaultStorage {
 public:
  // Interface for actual file access. Can be swapped with a fake for tests.
  class StorageFileAccess {
   public:
    StorageFileAccess() = default;
    StorageFileAccess(const StorageFileAccess&) = delete;
    StorageFileAccess& operator=(const StorageFileAccess&) = delete;
    virtual ~StorageFileAccess() = default;

    // Reads and returns the local domains data from disk. If no file exists on
    // disk, migrates data from the legacy storage file if present; otherwise
    // returns an empty `LocalDomainsData`.
    virtual trusted_vault_pb::LocalDomainsData ReadFromDisk() = 0;

    // Writes `data` to disk.
    virtual void WriteToDisk(
        const trusted_vault_pb::LocalDomainsData& data) = 0;
  };

  // Creates an instance of `LocalDomainsStorage` that reads and writes
  // encrypted data inside `base_dir` using `encryptor`. `ReadDataFromDisk()`
  // must be called before using the returned object.
  static std::unique_ptr<LocalDomainsStorage> Create(
      const base::FilePath& base_dir,
      scoped_refptr<const os_crypt_async::Encryptor> encryptor);

  // Creates an instance of `LocalDomainsStorage` with a custom
  // `StorageFileAccess` implementation. Only used for testing.
  static std::unique_ptr<LocalDomainsStorage> CreateForTesting(
      std::unique_ptr<StorageFileAccess> file_access);

  LocalDomainsStorage(const LocalDomainsStorage&) = delete;
  LocalDomainsStorage& operator=(const LocalDomainsStorage&) = delete;
  ~LocalDomainsStorage() override;

  // StandaloneTrustedVaultStorage implementation:
  void ReadDataFromDisk() override;
  void BatchMutateStorage(base::FunctionRef<void()> mutator) override;
  void ClearDomainDataForUser(const GaiaId& gaia_id,
                              SecurityDomainId domain) override;
  void ClearDataForUnknownUsersOrMarkForDeletion(
      const base::flat_set<GaiaId>& known_gaia_ids,
      const std::optional<GaiaId>& primary_account_gaia_id) override;
  void ClearDataForUsersMarkedForDeletion(
      const std::optional<GaiaId>& primary_account_gaia_id) override;

  // PhysicalDeviceStorage implementation:
  PhysicalDeviceRecoveryFactorData GetPhysicalDeviceRecoveryFactorData(
      const GaiaId& gaia_id) const override;
  void MutatePhysicalDeviceRecoveryFactorData(
      const GaiaId& gaia_id,
      base::FunctionRef<void(PhysicalDeviceRecoveryFactorData&)> mutator)
      override;

  // RecoveryFactorRegistrationStorage implementation:
  bool IsRecoveryFactorRegistered(
      const GaiaId& gaia_id,
      SecurityDomainId domain,
      LocalRecoveryFactorType factor_type) const override;
  void SetRecoveryFactorRegistered(const GaiaId& gaia_id,
                                   SecurityDomainId domain,
                                   LocalRecoveryFactorType factor_type,
                                   bool registered) override;
  bool GetLastRegistrationReturnedLocalDataObsolete(
      const GaiaId& gaia_id,
      SecurityDomainId domain) const override;
  void SetLastRegistrationReturnedLocalDataObsolete(const GaiaId& gaia_id,
                                                    SecurityDomainId domain,
                                                    bool obsolete) override;

  // KeyStorage implementation:
  std::vector<std::vector<uint8_t>> GetVaultKeys(
      const GaiaId& gaia_id,
      SecurityDomainId domain) const override;
  int GetLastKeyVersion(const GaiaId& gaia_id,
                        SecurityDomainId domain) const override;
  void SetVaultKeys(const GaiaId& gaia_id,
                    SecurityDomainId domain,
                    const std::vector<std::vector<uint8_t>>& keys,
                    int last_key_version) override;
  bool GetKeysMarkedAsStaleByConsumer(const GaiaId& gaia_id,
                                      SecurityDomainId domain) const override;
  void SetKeysMarkedAsStaleByConsumer(const GaiaId& gaia_id,
                                      SecurityDomainId domain,
                                      bool keys_marked_as_stale) override;
  bool HasNonConstantKey(const GaiaId& gaia_id,
                         SecurityDomainId domain) const override;

  // ProductKeyStorage implementation:
  std::vector<ProductKeyAndVersion> GetProductKeys(
      const GaiaId& gaia_id,
      SecurityDomainId domain,
      std::string_view product_name) const override;
  void SetProductKeys(const GaiaId& gaia_id,
                      SecurityDomainId domain,
                      std::string_view product_name,
                      const std::vector<ProductKeyAndVersion>& keys) override;

  // ConnectionThrottlingStorage implementation:
  int64_t GetLastFailedRequestMillis(const GaiaId& gaia_id,
                                     SecurityDomainId domain) const override;
  void SetLastFailedRequestMillis(const GaiaId& gaia_id,
                                  SecurityDomainId domain,
                                  int64_t last_failed_request_millis) override;

  // DegradedRecoverabilityStorage implementation:
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
  GetDegradedRecoverabilityState(const GaiaId& gaia_id,
                                 SecurityDomainId domain) const override;
  void SetDegradedRecoverabilityState(
      const GaiaId& gaia_id,
      SecurityDomainId domain,
      const trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState&
          state) override;

  // GpmPinStorage implementation:
  ReadResult GetGpmPinState(const GaiaId& gaia_id) const override;
  void SetGpmPinState(const GaiaId& gaia_id, const GpmPinState& state) override;
  void ClearGpmPinState(const GaiaId& gaia_id) override;

 private:
  struct ProductKeyEntry {
    int version = 0;
    crypto::ProcessBoundString key_material;
  };

  explicit LocalDomainsStorage(std::unique_ptr<StorageFileAccess> file_access);

  trusted_vault_pb::UserDomainData* FindUser(const GaiaId& gaia_id);
  const trusted_vault_pb::UserDomainData* FindUser(const GaiaId& gaia_id) const;
  trusted_vault_pb::UserDomainData* GetOrCreateUser(const GaiaId& gaia_id);

  trusted_vault_pb::DomainData* FindDomainData(
      trusted_vault_pb::UserDomainData* user,
      SecurityDomainId domain);
  const trusted_vault_pb::DomainData* FindDomainData(
      const trusted_vault_pb::UserDomainData* user,
      SecurityDomainId domain) const;
  trusted_vault_pb::DomainData* GetOrCreateDomainData(
      trusted_vault_pb::UserDomainData* user,
      SecurityDomainId domain);

  // Removes users matching `predicate` from `data_`, `vault_keys_`,
  // `product_keys_`, `physical_device_private_keys_`, and
  // `gpm_pin_scrypt_hashes_` without writing to disk. Returns true if at least
  // one user was removed.
  bool RemoveUsersInMemory(
      base::FunctionRef<bool(const trusted_vault_pb::UserDomainData&)>
          predicate);
  void RemoveUsers(
      base::FunctionRef<bool(const trusted_vault_pb::UserDomainData&)>
          predicate);
  void MutateUser(
      const GaiaId& gaia_id,
      base::FunctionRef<void(trusted_vault_pb::UserDomainData&)> mutator);
  void MutateDomain(
      const GaiaId& gaia_id,
      SecurityDomainId domain,
      base::FunctionRef<void(trusted_vault_pb::DomainData&)> mutator);

  void WriteToDisk();

  std::unique_ptr<StorageFileAccess> file_access_;
  // Nullopt until `ReadDataFromDisk()` has been called.
  std::optional<trusted_vault_pb::LocalDomainsData> data_;
  // Plaintext keys and GPM PIN scrypt hashes are not kept in `data_`. Instead,
  // they are protected at rest in memory using `crypto::ProcessBoundString`.
  std::map<std::pair<GaiaId, SecurityDomainId>,
           std::vector<crypto::ProcessBoundString>>
      vault_keys_;
  std::map<std::pair<GaiaId, SecurityDomainId>,
           std::map<std::string, std::vector<ProductKeyEntry>, std::less<>>>
      product_keys_;
  std::map<GaiaId, crypto::ProcessBoundString> physical_device_private_keys_;
  std::map<GaiaId, crypto::ProcessBoundString> gpm_pin_scrypt_hashes_;
  int write_batch_depth_ = 0;
  bool has_pending_write_ = false;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_LOCAL_DOMAINS_STORAGE_H_
