// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/local_domains_storage.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/function_ref.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/trusted_vault/gpm_pin_data_serialization.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/legacy_standalone_trusted_vault_storage.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/product_key_and_version.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "crypto/process_bound_string.h"
#include "crypto/secure_util.h"
#include "google_apis/gaia/gaia_auth_util.h"

namespace trusted_vault {

namespace {

constexpr base::FilePath::CharType kLocalDomainsFileName[] =
    FILE_PATH_LITERAL("local_domains_data.pb");

constexpr int kCurrentLocalDomainsDataVersion = 1;

void SecureZeroSensitiveLocalDomainsData(
    trusted_vault_pb::LocalDomainsData& data) {
  for (trusted_vault_pb::UserDomainData& user : *data.mutable_user()) {
    if (user.has_physical_device_data() &&
        user.physical_device_data().has_private_key_material()) {
      crypto::SecureZeroBuffer(
          base::as_writable_byte_span(*user.mutable_physical_device_data()
                                           ->mutable_private_key_material()));
      user.mutable_physical_device_data()->clear_private_key_material();
    }
    if (user.has_gpm_pin_data() && user.gpm_pin_data().has_scrypt_hash()) {
      crypto::SecureZeroBuffer(base::as_writable_byte_span(
          *user.mutable_gpm_pin_data()->mutable_scrypt_hash()));
      user.mutable_gpm_pin_data()->clear_scrypt_hash();
    }
    for (trusted_vault_pb::DomainData& domain_data :
         *user.mutable_domain_data()) {
      for (trusted_vault_pb::LocalTrustedVaultKey& key :
           *domain_data.mutable_vault_key()) {
        crypto::SecureZeroBuffer(
            base::as_writable_byte_span(*key.mutable_key_material()));
      }
      domain_data.clear_vault_key();
      for (trusted_vault_pb::LocalProductKeys& product_keys :
           *domain_data.mutable_product_keys()) {
        for (trusted_vault_pb::LocalProductKey& key :
             *product_keys.mutable_key()) {
          crypto::SecureZeroBuffer(
              base::as_writable_byte_span(*key.mutable_key_material()));
        }
        product_keys.clear_key();
      }
      domain_data.clear_product_keys();
    }
  }
}

crypto::ProcessBoundString MakeProcessBoundKey(base::span<const uint8_t> key) {
  // Construct directly instead of `AssignBytesToProtoString()` to avoid leaving
  // an unzeroed SSO temporary behind.
  std::string key_str(key.begin(), key.end());
  crypto::ProcessBoundString process_bound_key(key_str);
  crypto::SecureZeroBuffer(base::as_writable_byte_span(key_str));
  return process_bound_key;
}

bool WriteLocalDomainsDataToDiskImpl(
    const trusted_vault_pb::LocalDomainsData& data,
    const base::FilePath& file_path,
    const os_crypt_async::Encryptor& encryptor) {
  std::string encrypted_content;
  if (!encryptor.EncryptString(data.SerializeAsString(), &encrypted_content)) {
    RecordTrustedVaultFileWriteSuccess(false);
    RecordTrustedVaultFileWriteStatus(
        TrustedVaultFileWriteStatusForUMA::kEncryptionFailed);
    return false;
  }

  const bool success = base::ImportantFileWriter::WriteFileAtomically(
      file_path, encrypted_content, "TrustedVault");
  RecordTrustedVaultFileWriteSuccess(success);
  RecordTrustedVaultFileWriteStatus(
      success ? TrustedVaultFileWriteStatusForUMA::kSuccess
              : TrustedVaultFileWriteStatusForUMA::kFileWriteFailed);
  return success;
}

std::pair<trusted_vault_pb::LocalDomainsData, TrustedVaultFileReadStatusForUMA>
ReadLocalDomainsDataFromDiskImpl(const base::FilePath& file_path,
                                 const os_crypt_async::Encryptor& encryptor) {
  trusted_vault_pb::LocalDomainsData data_proto;
  std::string ciphertext;
  if (!base::ReadFileToString(file_path, &ciphertext)) {
    return {trusted_vault_pb::LocalDomainsData(),
            TrustedVaultFileReadStatusForUMA::kFileReadFailed};
  }

  std::string decrypted_content;
  os_crypt_async::Encryptor::DecryptFlags decrypt_flags;
  if (!encryptor.DecryptString(ciphertext, &decrypted_content,
                               &decrypt_flags)) {
    return {trusted_vault_pb::LocalDomainsData(),
            TrustedVaultFileReadStatusForUMA::kDecryptionFailed};
  }

  if (!data_proto.ParseFromString(decrypted_content)) {
    return {trusted_vault_pb::LocalDomainsData(),
            TrustedVaultFileReadStatusForUMA::kDataProtoDeserializationFailed};
  }

  if (data_proto.data_version() != kCurrentLocalDomainsDataVersion) {
    return {trusted_vault_pb::LocalDomainsData(),
            TrustedVaultFileReadStatusForUMA::kUnsupportedVersion};
  }

  if (decrypt_flags.should_reencrypt) {
    WriteLocalDomainsDataToDiskImpl(data_proto, file_path, encryptor);
  }
  return {std::move(data_proto), TrustedVaultFileReadStatusForUMA::kSuccess};
}

// Default file access implementation for `LocalDomainsStorage`.
// Responsible for reading/writing `local_domains_data.pb` encrypted with
// `OSCryptAsync` and migrating legacy `trusted_vault.pb` data when
// `local_domains_data.pb` does not yet exist.
class DefaultStorageFileAccess : public LocalDomainsStorage::StorageFileAccess {
 public:
  DefaultStorageFileAccess(
      const base::FilePath& base_dir,
      scoped_refptr<const os_crypt_async::Encryptor> encryptor)
      : base_dir_(base_dir),
        local_domains_file_path_(base_dir.Append(kLocalDomainsFileName)),
        encryptor_(std::move(encryptor)) {
    CHECK(encryptor_);
  }
  DefaultStorageFileAccess(const DefaultStorageFileAccess&) = delete;
  DefaultStorageFileAccess& operator=(const DefaultStorageFileAccess&) = delete;
  ~DefaultStorageFileAccess() override = default;

  trusted_vault_pb::LocalDomainsData ReadFromDisk() override {
    if (!base::PathExists(local_domains_file_path_)) {
      RecordTrustedVaultFileReadStatus(
          TrustedVaultFileReadStatusForUMA::kNotFound);
      return MigrateLegacyDataIfNeeded();
    }

    auto [data, read_status] =
        ReadLocalDomainsDataFromDiskImpl(local_domains_file_path_, *encryptor_);
    RecordTrustedVaultFileReadStatus(read_status);
    if (data.data_version() != kCurrentLocalDomainsDataVersion) {
      data.Clear();
      data.set_data_version(kCurrentLocalDomainsDataVersion);
    }
    return data;
  }

  void WriteToDisk(const trusted_vault_pb::LocalDomainsData& data) override {
    WriteLocalDomainsDataToDiskImpl(data, local_domains_file_path_,
                                    *encryptor_);
  }

 private:
  // Attempts to migrate legacy trusted vault data to the new format.
  // Note: Only data for `kChromeSync` was ever written in production, so that's
  // the only supported legacy data.
  trusted_vault_pb::LocalDomainsData MigrateLegacyDataIfNeeded() {
    trusted_vault_pb::LocalDomainsData migrated_data;
    migrated_data.set_data_version(kCurrentLocalDomainsDataVersion);

    if (!base::PathExists(
            LegacyStandaloneTrustedVaultStorage::GetBackendFilePath(
                base_dir_, SecurityDomainId::kChromeSync))) {
      WriteMigratedData(
          migrated_data,
          TrustedVaultLocalDomainsMigrationStatusForUMA::kNoLegacyFile);
      return migrated_data;
    }

    std::optional<trusted_vault_pb::LocalTrustedVault> legacy_data =
        LegacyStandaloneTrustedVaultStorage::ReadDataForMigration(
            base_dir_, SecurityDomainId::kChromeSync);
    if (!legacy_data.has_value()) {
      WriteMigratedData(
          migrated_data,
          TrustedVaultLocalDomainsMigrationStatusForUMA::kLegacyFileReadFailed);
      return migrated_data;
    }

    if (legacy_data->user_size() == 0) {
      WriteMigratedData(
          migrated_data,
          TrustedVaultLocalDomainsMigrationStatusForUMA::kLegacyFileEmpty);
      return migrated_data;
    }

    for (const trusted_vault_pb::LocalTrustedVaultPerUser& legacy_user :
         legacy_data->user()) {
      trusted_vault_pb::UserDomainData* new_user = migrated_data.add_user();
      new_user->set_gaia_id(legacy_user.gaia_id());
      new_user->set_should_delete_keys_when_non_primary(
          legacy_user.should_delete_keys_when_non_primary());

      if (legacy_user.has_local_device_registration_info()) {
        const auto& legacy_device =
            legacy_user.local_device_registration_info();
        if (legacy_device.has_private_key_material()) {
          new_user->mutable_physical_device_data()->set_private_key_material(
              legacy_device.private_key_material());
        }
      }

      // ChromeSync DomainData:
      trusted_vault_pb::DomainData* sync_domain = new_user->add_domain_data();
      sync_domain->set_domain_id(
          static_cast<int32_t>(SecurityDomainId::kChromeSync));
      sync_domain->set_last_vault_key_version(
          legacy_user.last_vault_key_version());
      sync_domain->set_keys_marked_as_stale_by_consumer(
          legacy_user.keys_marked_as_stale_by_consumer());
      if (legacy_user.has_last_failed_request_millis_since_unix_epoch()) {
        sync_domain->set_last_failed_request_millis_since_unix_epoch(
            legacy_user.last_failed_request_millis_since_unix_epoch());
      }
      if (legacy_user.has_degraded_recoverability_state()) {
        *sync_domain->mutable_degraded_recoverability_state() =
            legacy_user.degraded_recoverability_state();
      }
      for (const trusted_vault_pb::LocalTrustedVaultKey& key :
           legacy_user.vault_key()) {
        *sync_domain->add_vault_key() = key;
      }

      if (legacy_user.has_last_registration_returned_local_data_obsolete()) {
        sync_domain->set_last_registration_returned_local_data_obsolete(
            legacy_user.last_registration_returned_local_data_obsolete());
      }

      if (legacy_user.has_local_device_registration_info()) {
        const auto& legacy_device =
            legacy_user.local_device_registration_info();
        trusted_vault_pb::RecoveryFactorRegistrationInfo* factor_info =
            sync_domain->add_recovery_factor_registration_info();
        factor_info->set_factor_type(
            static_cast<int32_t>(LocalRecoveryFactorType::kPhysicalDevice));
        factor_info->set_registered(legacy_device.device_registered());
      }

#if BUILDFLAG(IS_MAC)
      if (legacy_user.has_icloud_keychain_registration_info()) {
        const auto& legacy_icloud =
            legacy_user.icloud_keychain_registration_info();
        trusted_vault_pb::RecoveryFactorRegistrationInfo* factor_info =
            sync_domain->add_recovery_factor_registration_info();
        factor_info->set_factor_type(
            static_cast<int32_t>(LocalRecoveryFactorType::kICloudKeychain));
        factor_info->set_registered(legacy_icloud.registered());
      }
#endif
    }

    WriteMigratedData(migrated_data,
                      TrustedVaultLocalDomainsMigrationStatusForUMA::kMigrated);
    return migrated_data;
  }

  void WriteMigratedData(
      const trusted_vault_pb::LocalDomainsData& migrated_data,
      TrustedVaultLocalDomainsMigrationStatusForUMA migration_status) {
    const bool write_success = WriteLocalDomainsDataToDiskImpl(
        migrated_data, local_domains_file_path_, *encryptor_);
    RecordTrustedVaultLocalDomainsMigrationStatus(
        write_success ? migration_status
                      : TrustedVaultLocalDomainsMigrationStatusForUMA::
                            kNewFileWriteFailed);
  }

  const base::FilePath base_dir_;
  const base::FilePath local_domains_file_path_;
  const scoped_refptr<const os_crypt_async::Encryptor> encryptor_;
};

}  // namespace

// static
std::unique_ptr<LocalDomainsStorage> LocalDomainsStorage::Create(
    const base::FilePath& base_dir,
    scoped_refptr<const os_crypt_async::Encryptor> encryptor) {
  return base::WrapUnique(
      new LocalDomainsStorage(std::make_unique<DefaultStorageFileAccess>(
          base_dir, std::move(encryptor))));
}

// static
std::unique_ptr<LocalDomainsStorage> LocalDomainsStorage::CreateForTesting(
    std::unique_ptr<StorageFileAccess> file_access) {
  return base::WrapUnique(new LocalDomainsStorage(std::move(file_access)));
}

LocalDomainsStorage::LocalDomainsStorage(
    std::unique_ptr<StorageFileAccess> file_access)
    : file_access_(std::move(file_access)) {
  CHECK(file_access_);
}

LocalDomainsStorage::~LocalDomainsStorage() = default;

void LocalDomainsStorage::ReadDataFromDisk() {
  CHECK_EQ(write_batch_depth_, 0);
  data_ = file_access_->ReadFromDisk();
  vault_keys_.clear();
  product_keys_.clear();
  physical_device_private_keys_.clear();
  gpm_pin_scrypt_hashes_.clear();
  for (const trusted_vault_pb::UserDomainData& user : data_->user()) {
    const GaiaId gaia_id(user.gaia_id());
    if (gaia_id.empty()) {
      continue;
    }
    if (user.has_physical_device_data() &&
        user.physical_device_data().has_private_key_material()) {
      physical_device_private_keys_.emplace(
          gaia_id, user.physical_device_data().private_key_material());
    }
    if (user.has_gpm_pin_data() && user.gpm_pin_data().has_scrypt_hash()) {
      gpm_pin_scrypt_hashes_.emplace(gaia_id,
                                     user.gpm_pin_data().scrypt_hash());
    }
    for (const trusted_vault_pb::DomainData& domain_data : user.domain_data()) {
      const SecurityDomainId domain =
          static_cast<SecurityDomainId>(domain_data.domain_id());
      vault_keys_[{gaia_id, domain}] = base::ToVector(
          domain_data.vault_key(),
          [](const trusted_vault_pb::LocalTrustedVaultKey& key) {
            return crypto::ProcessBoundString(key.key_material());
          });
      for (const trusted_vault_pb::LocalProductKeys& product_keys_proto :
           domain_data.product_keys()) {
        if (product_keys_proto.product_name().empty()) {
          continue;
        }
        std::vector<ProductKeyEntry> entries;
        entries.reserve(product_keys_proto.key_size());
        for (const trusted_vault_pb::LocalProductKey& key :
             product_keys_proto.key()) {
          if (key.version() <= 0 || key.key_material().empty()) {
            continue;
          }
          entries.push_back(ProductKeyEntry{
              .version = key.version(),
              .key_material = crypto::ProcessBoundString(key.key_material()),
          });
        }
        if (entries.empty()) {
          continue;
        }
        std::ranges::stable_sort(entries, {}, &ProductKeyEntry::version);
        auto duplicate_range =
            std::ranges::unique(entries, {}, &ProductKeyEntry::version);
        entries.erase(duplicate_range.begin(), duplicate_range.end());
        product_keys_[{gaia_id, domain}].insert_or_assign(
            product_keys_proto.product_name(), std::move(entries));
      }
    }
  }
  SecureZeroSensitiveLocalDomainsData(*data_);
  google::protobuf::erase_if(*data_->mutable_user(),
                             [](const trusted_vault_pb::UserDomainData& user) {
                               return user.gaia_id().empty();
                             });
}

void LocalDomainsStorage::BatchMutateStorage(
    base::FunctionRef<void()> mutator) {
  ++write_batch_depth_;
  mutator();
  --write_batch_depth_;
  if (write_batch_depth_ == 0 && has_pending_write_) {
    has_pending_write_ = false;
    WriteToDisk();
  }
}

void LocalDomainsStorage::WriteToDisk() {
  if (write_batch_depth_ > 0) {
    has_pending_write_ = true;
    return;
  }
  CHECK(data_.has_value());
  CHECK(std::ranges::all_of(vault_keys_, [this](const auto& entry) {
    const auto& [gaia_id, domain] = entry.first;
    return FindDomainData(FindUser(gaia_id), domain) != nullptr;
  }));
  CHECK(std::ranges::all_of(product_keys_, [this](const auto& entry) {
    const auto& [gaia_id, domain] = entry.first;
    return FindDomainData(FindUser(gaia_id), domain) != nullptr;
  }));
  CHECK(std::ranges::all_of(
      physical_device_private_keys_,
      [this](const auto& entry) { return FindUser(entry.first) != nullptr; }));
  CHECK(std::ranges::all_of(gpm_pin_scrypt_hashes_, [this](const auto& entry) {
    return FindUser(entry.first) != nullptr;
  }));
  trusted_vault_pb::LocalDomainsData data_copy = *data_;
  for (trusted_vault_pb::UserDomainData& user : *data_copy.mutable_user()) {
    const GaiaId gaia_id(user.gaia_id());
    if (const auto key_it = physical_device_private_keys_.find(gaia_id);
        key_it != physical_device_private_keys_.end()) {
      crypto::SecureString decrypted = key_it->second.secure_value();
      user.mutable_physical_device_data()->set_private_key_material(
          decrypted.data(), decrypted.size());
    }
    if (const auto pin_hash_it = gpm_pin_scrypt_hashes_.find(gaia_id);
        pin_hash_it != gpm_pin_scrypt_hashes_.end()) {
      crypto::SecureString decrypted = pin_hash_it->second.secure_value();
      user.mutable_gpm_pin_data()->set_scrypt_hash(decrypted.data(),
                                                   decrypted.size());
    }
    for (trusted_vault_pb::DomainData& domain_data :
         *user.mutable_domain_data()) {
      const SecurityDomainId domain =
          static_cast<SecurityDomainId>(domain_data.domain_id());
      if (const auto it = vault_keys_.find({gaia_id, domain});
          it != vault_keys_.end()) {
        for (const crypto::ProcessBoundString& key : it->second) {
          crypto::SecureString decrypted = key.secure_value();
          domain_data.add_vault_key()->set_key_material(decrypted.data(),
                                                        decrypted.size());
        }
      }
      if (const auto product_keys_it = product_keys_.find({gaia_id, domain});
          product_keys_it != product_keys_.end()) {
        for (const auto& [product_name, entries] : product_keys_it->second) {
          trusted_vault_pb::LocalProductKeys* product_keys_proto =
              domain_data.add_product_keys();
          product_keys_proto->set_product_name(product_name);
          for (const ProductKeyEntry& entry : entries) {
            trusted_vault_pb::LocalProductKey* key_proto =
                product_keys_proto->add_key();
            key_proto->set_version(entry.version);
            crypto::SecureString decrypted = entry.key_material.secure_value();
            key_proto->set_key_material(decrypted.data(), decrypted.size());
          }
        }
      }
    }
  }
  file_access_->WriteToDisk(data_copy);
  SecureZeroSensitiveLocalDomainsData(data_copy);
}

trusted_vault_pb::UserDomainData* LocalDomainsStorage::FindUser(
    const GaiaId& gaia_id) {
  CHECK(data_.has_value());
  if (gaia_id.empty()) {
    return nullptr;
  }
  for (auto& user : *data_->mutable_user()) {
    if (user.gaia_id() == gaia_id.ToString()) {
      return &user;
    }
  }
  return nullptr;
}

const trusted_vault_pb::UserDomainData* LocalDomainsStorage::FindUser(
    const GaiaId& gaia_id) const {
  CHECK(data_.has_value());
  if (gaia_id.empty()) {
    return nullptr;
  }
  for (const trusted_vault_pb::UserDomainData& user : data_->user()) {
    if (user.gaia_id() == gaia_id.ToString()) {
      return &user;
    }
  }
  return nullptr;
}

trusted_vault_pb::UserDomainData* LocalDomainsStorage::GetOrCreateUser(
    const GaiaId& gaia_id) {
  CHECK(!gaia_id.empty());
  trusted_vault_pb::UserDomainData* user = FindUser(gaia_id);
  if (!user) {
    user = data_->add_user();
    user->set_gaia_id(gaia_id.ToString());
  }
  return user;
}

trusted_vault_pb::DomainData* LocalDomainsStorage::FindDomainData(
    trusted_vault_pb::UserDomainData* user,
    SecurityDomainId domain) {
  if (!user) {
    return nullptr;
  }
  const int32_t domain_id = static_cast<int32_t>(domain);
  for (auto& domain_data : *user->mutable_domain_data()) {
    if (domain_data.domain_id() == domain_id) {
      return &domain_data;
    }
  }
  return nullptr;
}

const trusted_vault_pb::DomainData* LocalDomainsStorage::FindDomainData(
    const trusted_vault_pb::UserDomainData* user,
    SecurityDomainId domain) const {
  if (!user) {
    return nullptr;
  }
  const int32_t domain_id = static_cast<int32_t>(domain);
  for (const trusted_vault_pb::DomainData& domain_data : user->domain_data()) {
    if (domain_data.domain_id() == domain_id) {
      return &domain_data;
    }
  }
  return nullptr;
}

trusted_vault_pb::DomainData* LocalDomainsStorage::GetOrCreateDomainData(
    trusted_vault_pb::UserDomainData* user,
    SecurityDomainId domain) {
  CHECK(user);
  trusted_vault_pb::DomainData* domain_data = FindDomainData(user, domain);
  if (!domain_data) {
    domain_data = user->add_domain_data();
    domain_data->set_domain_id(static_cast<int32_t>(domain));
  }
  return domain_data;
}

bool LocalDomainsStorage::RemoveUsersInMemory(
    base::FunctionRef<bool(const trusted_vault_pb::UserDomainData&)>
        predicate) {
  CHECK(data_.has_value());
  if (google::protobuf::erase_if(*data_->mutable_user(), predicate) == 0) {
    return false;
  }
  std::erase_if(vault_keys_, [&](const auto& entry) {
    return FindUser(entry.first.first) == nullptr;
  });
  std::erase_if(product_keys_, [&](const auto& entry) {
    return FindUser(entry.first.first) == nullptr;
  });
  std::erase_if(physical_device_private_keys_, [&](const auto& entry) {
    return FindUser(entry.first) == nullptr;
  });
  std::erase_if(gpm_pin_scrypt_hashes_, [&](const auto& entry) {
    return FindUser(entry.first) == nullptr;
  });
  return true;
}

void LocalDomainsStorage::RemoveUsers(
    base::FunctionRef<bool(const trusted_vault_pb::UserDomainData&)>
        predicate) {
  if (RemoveUsersInMemory(predicate)) {
    WriteToDisk();
  }
}

void LocalDomainsStorage::MutateUser(
    const GaiaId& gaia_id,
    base::FunctionRef<void(trusted_vault_pb::UserDomainData&)> mutator) {
  trusted_vault_pb::UserDomainData* user = GetOrCreateUser(gaia_id);
  mutator(*user);
  WriteToDisk();
}

void LocalDomainsStorage::MutateDomain(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    base::FunctionRef<void(trusted_vault_pb::DomainData&)> mutator) {
  trusted_vault_pb::UserDomainData* user = GetOrCreateUser(gaia_id);
  trusted_vault_pb::DomainData* domain_data =
      GetOrCreateDomainData(user, domain);
  mutator(*domain_data);
  WriteToDisk();
}

void LocalDomainsStorage::ClearDomainDataForUser(const GaiaId& gaia_id,
                                                 SecurityDomainId domain) {
  CHECK(data_.has_value());
  trusted_vault_pb::UserDomainData* user = FindUser(gaia_id);
  if (!user) {
    return;
  }
  const int32_t domain_id = static_cast<int32_t>(domain);
  const size_t removed_domains = google::protobuf::erase_if(
      *user->mutable_domain_data(),
      [domain_id](const trusted_vault_pb::DomainData& domain_data) {
        return domain_data.domain_id() == domain_id;
      });
  const size_t removed_keys = vault_keys_.erase({gaia_id, domain});
  const size_t removed_product_keys = product_keys_.erase({gaia_id, domain});
  if (removed_domains > 0 || removed_keys > 0 || removed_product_keys > 0) {
    WriteToDisk();
  }
}

void LocalDomainsStorage::ClearDataForUnknownUsersOrMarkForDeletion(
    const base::flat_set<GaiaId>& known_gaia_ids,
    const std::optional<GaiaId>& primary_account_gaia_id) {
  CHECK(data_.has_value());
  bool should_write_data = false;
  if (primary_account_gaia_id.has_value() &&
      !primary_account_gaia_id->empty() &&
      !known_gaia_ids.contains(*primary_account_gaia_id)) {
    trusted_vault_pb::UserDomainData* user =
        GetOrCreateUser(*primary_account_gaia_id);
    if (!user->should_delete_keys_when_non_primary()) {
      user->set_should_delete_keys_when_non_primary(true);
      should_write_data = true;
    }
  }

  const bool users_removed =
      RemoveUsersInMemory([&](const trusted_vault_pb::UserDomainData& user) {
        const GaiaId gaia_id(user.gaia_id());
        return gaia_id != primary_account_gaia_id &&
               !known_gaia_ids.contains(gaia_id);
      });

  if (should_write_data || users_removed) {
    WriteToDisk();
  }
}

void LocalDomainsStorage::ClearDataForUsersMarkedForDeletion(
    const std::optional<GaiaId>& primary_account_gaia_id) {
  RemoveUsers([&](const trusted_vault_pb::UserDomainData& user) {
    return user.should_delete_keys_when_non_primary() &&
           (!primary_account_gaia_id.has_value() ||
            *primary_account_gaia_id != GaiaId(user.gaia_id()));
  });
}

PhysicalDeviceRecoveryFactorData
LocalDomainsStorage::GetPhysicalDeviceRecoveryFactorData(
    const GaiaId& gaia_id) const {
  CHECK(data_.has_value());
  const trusted_vault_pb::UserDomainData* user = FindUser(gaia_id);
  if (!user) {
    return PhysicalDeviceRecoveryFactorData();
  }
  PhysicalDeviceRecoveryFactorData result = user->physical_device_data();
  const auto it = physical_device_private_keys_.find(gaia_id);
  if (it != physical_device_private_keys_.end()) {
    crypto::SecureString key_material = it->second.secure_value();
    result.set_private_key_material(key_material.data(), key_material.size());
  }
  return result;
}

void LocalDomainsStorage::MutatePhysicalDeviceRecoveryFactorData(
    const GaiaId& gaia_id,
    base::FunctionRef<void(PhysicalDeviceRecoveryFactorData&)> mutator) {
  PhysicalDeviceRecoveryFactorData factor_data =
      GetPhysicalDeviceRecoveryFactorData(gaia_id);
  mutator(factor_data);

  if (factor_data.has_private_key_material()) {
    physical_device_private_keys_.insert_or_assign(
        gaia_id,
        crypto::ProcessBoundString(factor_data.private_key_material()));
    crypto::SecureZeroBuffer(base::as_writable_byte_span(
        *factor_data.mutable_private_key_material()));
    factor_data.clear_private_key_material();
  } else {
    physical_device_private_keys_.erase(gaia_id);
  }

  MutateUser(gaia_id, [&](trusted_vault_pb::UserDomainData& user) {
    *user.mutable_physical_device_data() = factor_data;
  });
}

bool LocalDomainsStorage::IsRecoveryFactorRegistered(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    LocalRecoveryFactorType factor_type) const {
  const auto* user = FindUser(gaia_id);
  const auto* domain_data = FindDomainData(user, domain);
  if (!domain_data) {
    return false;
  }
  const int32_t type_val = static_cast<int32_t>(factor_type);
  for (const auto& factor : domain_data->recovery_factor_registration_info()) {
    if (factor.factor_type() == type_val) {
      return factor.registered();
    }
  }
  return false;
}

void LocalDomainsStorage::SetRecoveryFactorRegistered(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    LocalRecoveryFactorType factor_type,
    bool registered) {
  MutateDomain(gaia_id, domain, [&](trusted_vault_pb::DomainData& domain_data) {
    const int32_t type_val = static_cast<int32_t>(factor_type);
    trusted_vault_pb::RecoveryFactorRegistrationInfo* factor_info = nullptr;
    for (auto& info :
         *domain_data.mutable_recovery_factor_registration_info()) {
      if (info.factor_type() == type_val) {
        factor_info = &info;
        break;
      }
    }
    if (!factor_info) {
      factor_info = domain_data.add_recovery_factor_registration_info();
      factor_info->set_factor_type(type_val);
    }
    factor_info->set_registered(registered);
  });
}

bool LocalDomainsStorage::GetLastRegistrationReturnedLocalDataObsolete(
    const GaiaId& gaia_id,
    SecurityDomainId domain) const {
  const auto* user = FindUser(gaia_id);
  if (!user) {
    return false;
  }
  const auto* domain_data = FindDomainData(user, domain);
  return domain_data &&
         domain_data->last_registration_returned_local_data_obsolete();
}

void LocalDomainsStorage::SetLastRegistrationReturnedLocalDataObsolete(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    bool obsolete) {
  MutateDomain(gaia_id, domain,
               [obsolete](trusted_vault_pb::DomainData& domain_data) {
                 domain_data.set_last_registration_returned_local_data_obsolete(
                     obsolete);
               });
}

std::vector<std::vector<uint8_t>> LocalDomainsStorage::GetVaultKeys(
    const GaiaId& gaia_id,
    SecurityDomainId domain) const {
  CHECK(data_.has_value());
  const auto it = vault_keys_.find({gaia_id, domain});
  if (it == vault_keys_.end()) {
    return {};
  }
  return base::ToVector(it->second, [](const crypto::ProcessBoundString& key) {
    return ProtoStringToBytes(key.secure_value());
  });
}

int LocalDomainsStorage::GetLastKeyVersion(const GaiaId& gaia_id,
                                           SecurityDomainId domain) const {
  const auto* user = FindUser(gaia_id);
  const auto* domain_data = FindDomainData(user, domain);
  return domain_data ? domain_data->last_vault_key_version() : 0;
}

void LocalDomainsStorage::SetVaultKeys(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    const std::vector<std::vector<uint8_t>>& keys,
    int last_key_version) {
  CHECK(data_.has_value());
  vault_keys_[{gaia_id, domain}] = base::ToVector(
      keys,
      [](const std::vector<uint8_t>& key) { return MakeProcessBoundKey(key); });
  MutateDomain(gaia_id, domain, [&](trusted_vault_pb::DomainData& domain_data) {
    domain_data.set_last_vault_key_version(last_key_version);
    domain_data.clear_vault_key();
  });
}

bool LocalDomainsStorage::GetKeysMarkedAsStaleByConsumer(
    const GaiaId& gaia_id,
    SecurityDomainId domain) const {
  const auto* user = FindUser(gaia_id);
  const auto* domain_data = FindDomainData(user, domain);
  return domain_data && domain_data->keys_marked_as_stale_by_consumer();
}

void LocalDomainsStorage::SetKeysMarkedAsStaleByConsumer(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    bool keys_marked_as_stale) {
  MutateDomain(
      gaia_id, domain,
      [keys_marked_as_stale](trusted_vault_pb::DomainData& domain_data) {
        domain_data.set_keys_marked_as_stale_by_consumer(keys_marked_as_stale);
      });
}

bool LocalDomainsStorage::HasNonConstantKey(const GaiaId& gaia_id,
                                            SecurityDomainId domain) const {
  CHECK(data_.has_value());
  const auto it = vault_keys_.find({gaia_id, domain});
  if (it == vault_keys_.end()) {
    return false;
  }
  const std::vector<uint8_t> constant_key = GetConstantTrustedVaultKey();
  return std::ranges::any_of(
      it->second, [&constant_key](const crypto::ProcessBoundString& key) {
        const crypto::SecureString decrypted_key = key.secure_value();
        return base::as_byte_span(decrypted_key) != base::span(constant_key);
      });
}

std::vector<ProductKeyAndVersion> LocalDomainsStorage::GetProductKeys(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    std::string_view product_name) const {
  CHECK(data_.has_value());
  const auto domain_it = product_keys_.find({gaia_id, domain});
  if (domain_it == product_keys_.end()) {
    return {};
  }
  const auto product_it = domain_it->second.find(product_name);
  if (product_it == domain_it->second.end()) {
    return {};
  }
  return base::ToVector(product_it->second, [](const ProductKeyEntry& entry) {
    return ProductKeyAndVersion(
        ProtoStringToBytes(entry.key_material.secure_value()), entry.version);
  });
}

void LocalDomainsStorage::SetProductKeys(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    std::string_view product_name,
    const std::vector<ProductKeyAndVersion>& keys) {
  CHECK(data_.has_value());
  CHECK(!product_name.empty());
  if (keys.empty()) {
    auto domain_it = product_keys_.find({gaia_id, domain});
    if (domain_it == product_keys_.end()) {
      return;
    }
    auto product_it = domain_it->second.find(product_name);
    if (product_it == domain_it->second.end()) {
      return;
    }
    domain_it->second.erase(product_it);
    if (domain_it->second.empty()) {
      product_keys_.erase(domain_it);
    }
    // `DomainData` already exists by invariant and `data_` does not hold
    // `product_keys` in memory, so persist directly without `MutateDomain()`.
    WriteToDisk();
    return;
  }

  std::vector<ProductKeyEntry> entries;
  entries.reserve(keys.size());
  for (const ProductKeyAndVersion& key_and_version : keys) {
    CHECK_GT(key_and_version.version, 0);
    CHECK(!key_and_version.key.empty());
    entries.push_back(ProductKeyEntry{
        .version = key_and_version.version,
        .key_material = MakeProcessBoundKey(key_and_version.key),
    });
  }
  std::ranges::sort(entries, {}, &ProductKeyEntry::version);
  CHECK(std::ranges::adjacent_find(entries, {}, &ProductKeyEntry::version) ==
        entries.end());
  product_keys_[{gaia_id, domain}].insert_or_assign(std::string(product_name),
                                                    std::move(entries));
  // Ensure `DomainData` exists in `data_` so `WriteToDisk()` serializes the
  // `product_keys_` entry for this domain.
  GetOrCreateDomainData(GetOrCreateUser(gaia_id), domain);
  WriteToDisk();
}

int64_t LocalDomainsStorage::GetLastFailedRequestMillis(
    const GaiaId& gaia_id,
    SecurityDomainId domain) const {
  const auto* user = FindUser(gaia_id);
  const auto* domain_data = FindDomainData(user, domain);
  if (!domain_data ||
      !domain_data->has_last_failed_request_millis_since_unix_epoch()) {
    return 0;
  }
  return domain_data->last_failed_request_millis_since_unix_epoch();
}

void LocalDomainsStorage::SetLastFailedRequestMillis(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    int64_t last_failed_request_millis) {
  MutateDomain(
      gaia_id, domain,
      [last_failed_request_millis](trusted_vault_pb::DomainData& domain_data) {
        domain_data.set_last_failed_request_millis_since_unix_epoch(
            last_failed_request_millis);
      });
}

trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
LocalDomainsStorage::GetDegradedRecoverabilityState(
    const GaiaId& gaia_id,
    SecurityDomainId domain) const {
  const auto* user = FindUser(gaia_id);
  const auto* domain_data = FindDomainData(user, domain);
  if (!domain_data || !domain_data->has_degraded_recoverability_state()) {
    return trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState();
  }
  return domain_data->degraded_recoverability_state();
}

void LocalDomainsStorage::SetDegradedRecoverabilityState(
    const GaiaId& gaia_id,
    SecurityDomainId domain,
    const trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState&
        state) {
  MutateDomain(gaia_id, domain,
               [&state](trusted_vault_pb::DomainData& domain_data) {
                 *domain_data.mutable_degraded_recoverability_state() = state;
               });
}

GpmPinStorage::ReadResult LocalDomainsStorage::GetGpmPinState(
    const GaiaId& gaia_id) const {
  const trusted_vault_pb::UserDomainData* user = FindUser(gaia_id);
  if (!user || !user->has_gpm_pin_data()) {
    return std::nullopt;
  }
  const auto hash_it = gpm_pin_scrypt_hashes_.find(gaia_id);
  if (hash_it == gpm_pin_scrypt_hashes_.end()) {
    return std::nullopt;
  }
  return ParseGpmPinDataFromProto(user->gpm_pin_data(), hash_it->second);
}

void LocalDomainsStorage::SetGpmPinState(const GaiaId& gaia_id,
                                         const GpmPinState& state) {
  trusted_vault_pb::GpmPinData pin_data = SerializeGpmPinStateToProto(state);
  MutateUser(gaia_id, [&](trusted_vault_pb::UserDomainData& user) {
    *user.mutable_gpm_pin_data() = std::move(pin_data);
    gpm_pin_scrypt_hashes_.insert_or_assign(gaia_id,
                                            state.hashed_pin.scrypt_hash);
  });
}

void LocalDomainsStorage::ClearGpmPinState(const GaiaId& gaia_id) {
  CHECK(data_.has_value());
  trusted_vault_pb::UserDomainData* user = FindUser(gaia_id);
  const bool had_pin_data = user && user->has_gpm_pin_data();
  const bool had_hash = gpm_pin_scrypt_hashes_.erase(gaia_id) > 0;
  if (!had_pin_data && !had_hash) {
    return;
  }
  if (had_pin_data) {
    user->clear_gpm_pin_data();
  }
  WriteToDisk();
}

}  // namespace trusted_vault
