// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/legacy_standalone_trusted_vault_storage.h"

#include <memory>
#include <optional>

#include "base/base64.h"
#include "base/check_op.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/function_ref.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "crypto/hash.h"
#include "crypto/obsolete/md5.h"

namespace trusted_vault {

// This is a separate function and not in `namespace {}` so it can be friended
// by crypto/obsolete/md5, as required for using that class.
std::string MD5StringForTrustedVault(const std::string& local_trusted_value) {
  return base::HexEncodeLower(crypto::obsolete::Md5::Hash(local_trusted_value));
}

namespace {

constexpr base::FilePath::CharType kChromeSyncTrustedVaultFilename[] =
    FILE_PATH_LITERAL("trusted_vault.pb");
constexpr base::FilePath::CharType kPasskeysTrustedVaultFilename[] =
    FILE_PATH_LITERAL("passkeys_trusted_vault.pb");

constexpr int kCurrentLocalTrustedVaultVersion = 4;

std::optional<trusted_vault_pb::LocalTrustedVault> ReadDataFromDiskImpl(
    const base::FilePath& file_path,
    SecurityDomainId security_domain_id) {
  if (!base::PathExists(file_path)) {
    RecordTrustedVaultFileReadStatusForSecurityDomain(
        security_domain_id, TrustedVaultFileReadStatusForUMA::kNotFound);
    return std::nullopt;
  }

  std::string file_content;
  if (!base::ReadFileToString(file_path, &file_content)) {
    RecordTrustedVaultFileReadStatusForSecurityDomain(
        security_domain_id, TrustedVaultFileReadStatusForUMA::kFileReadFailed);
    return std::nullopt;
  }
  trusted_vault_pb::LocalTrustedVaultFileContent file_proto;
  if (!file_proto.ParseFromString(file_content)) {
    RecordTrustedVaultFileReadStatusForSecurityDomain(
        security_domain_id,
        TrustedVaultFileReadStatusForUMA::kFileProtoDeserializationFailed);
    return std::nullopt;
  }

  if (MD5StringForTrustedVault(file_proto.serialized_local_trusted_vault()) !=
      file_proto.md5_digest_hex_string()) {
    RecordTrustedVaultFileReadStatusForSecurityDomain(
        security_domain_id,
        TrustedVaultFileReadStatusForUMA::kMD5DigestMismatch);
    return std::nullopt;
  }

  // Note: Both digests only guard against accidental disk corruption (not
  // malicious tampering). `has_sha256_digest_hex_string()` is checked
  // conditionally for backward compatibility with files written before M138;
  // complete removal of MD5 is deferred as this storage is being migrated to
  // OSCrypt-encrypted storage.
  if (file_proto.has_sha256_digest_hex_string() &&
      (base::Base64Encode(crypto::hash::Sha256(
           base::as_byte_span(file_proto.serialized_local_trusted_vault()))) !=
       file_proto.sha256_digest_hex_string())) {
    RecordTrustedVaultFileReadStatusForSecurityDomain(
        security_domain_id,
        TrustedVaultFileReadStatusForUMA::kSHA256DigestMismatch);
    return std::nullopt;
  }

  trusted_vault_pb::LocalTrustedVault data_proto;
  if (!data_proto.ParseFromString(
          file_proto.serialized_local_trusted_vault())) {
    RecordTrustedVaultFileReadStatusForSecurityDomain(
        security_domain_id,
        TrustedVaultFileReadStatusForUMA::kDataProtoDeserializationFailed);
    return std::nullopt;
  }
  RecordTrustedVaultFileReadStatusForSecurityDomain(
      security_domain_id, TrustedVaultFileReadStatusForUMA::kSuccess);
  return data_proto;
}

// Version 0 may contain corrupted data: missing constant key if the client
// was affected by crbug.com/1267391, this function injects constant key if it's
// not stored and there is exactly one non-constant key. |local_trusted_vault|
// must not be null and must have |version| set to 0.
void UpgradeToVersion1(
    trusted_vault_pb::LocalTrustedVault* local_trusted_vault) {
  CHECK(local_trusted_vault);
  CHECK_EQ(local_trusted_vault->data_version(), 0);

  std::string constant_key_as_proto_string;
  AssignBytesToProtoString(GetConstantTrustedVaultKey(),
                           &constant_key_as_proto_string);

  for (UserVault& per_user_vault : *local_trusted_vault->mutable_user()) {
    if (per_user_vault.vault_key_size() == 1 &&
        per_user_vault.vault_key(0).key_material() !=
            constant_key_as_proto_string) {
      // Add constant key in the beginning.
      *per_user_vault.add_vault_key() = per_user_vault.vault_key(0);
      per_user_vault.mutable_vault_key(0)->set_key_material(
          constant_key_as_proto_string);
    }
  }
  local_trusted_vault->set_data_version(1);
}

// Version 1 may contain `keys_marked_as_stale_by_consumer` (before the field
// was renamed) accidentally set to true, upgrade to version 2 resets it to
// false.
void UpgradeToVersion2(
    trusted_vault_pb::LocalTrustedVault* local_trusted_vault) {
  CHECK(local_trusted_vault);
  CHECK_EQ(local_trusted_vault->data_version(), 1);

  for (UserVault& per_user_vault : *local_trusted_vault->mutable_user()) {
    per_user_vault.set_keys_marked_as_stale_by_consumer(false);
  }
  local_trusted_vault->set_data_version(2);
}

// Version 2 may contain `device_registered_version` set to 0 or 1, this concept
// was introduced a while ago to address a bug, upgrade to version 3 resets
// device registered flag to false if `device_registered_version` is 0, so the
// rest of the implementation doesn't need to handle this case.
void UpgradeToVersion3(
    trusted_vault_pb::LocalTrustedVault* local_trusted_vault) {
  CHECK(local_trusted_vault);
  CHECK_EQ(local_trusted_vault->data_version(), 2);

  for (UserVault& per_user_vault : *local_trusted_vault->mutable_user()) {
    if (per_user_vault.local_device_registration_info()
            .device_registered_version() == 0) {
      per_user_vault.mutable_local_device_registration_info()
          ->set_device_registered(false);
    }
  }
  local_trusted_vault->set_data_version(3);
}

// Version 3 had the `last_registration_returned_local_data_obsolete` field in
// `LocalDeviceRegistrationInfo` message. That was migrated to the
// `LocalTrustedVaultPerUser` message in version 4.
void UpgradeToVersion4(
    trusted_vault_pb::LocalTrustedVault* local_trusted_vault) {
  CHECK(local_trusted_vault);
  CHECK_EQ(local_trusted_vault->data_version(), 3);

  for (UserVault& per_user_vault : *local_trusted_vault->mutable_user()) {
    if (per_user_vault.local_device_registration_info()
            .has_deprecated_last_registration_returned_local_data_obsolete()) {
      per_user_vault.set_last_registration_returned_local_data_obsolete(
          per_user_vault.local_device_registration_info()
              .deprecated_last_registration_returned_local_data_obsolete());
    }
  }
  local_trusted_vault->set_data_version(4);
}

// Applies any pending version upgrades to `data`. Returns true if at least one
// upgrade step was applied.
bool UpgradeDataIfNeeded(trusted_vault_pb::LocalTrustedVault* data) {
  CHECK(data);
  if (data->user_size() == 0) {
    // No data, nothing to upgrade.
    data->set_data_version(kCurrentLocalTrustedVaultVersion);
    return false;
  }

  bool upgraded = false;
  if (data->data_version() == 0) {
    UpgradeToVersion1(data);
    upgraded = true;
  }

  if (data->data_version() == 1) {
    UpgradeToVersion2(data);
    upgraded = true;
  }

  if (data->data_version() == 2) {
    UpgradeToVersion3(data);
    upgraded = true;
  }

  if (data->data_version() == 3) {
    UpgradeToVersion4(data);
    upgraded = true;
  }

  CHECK_EQ(data->data_version(), kCurrentLocalTrustedVaultVersion);
  return upgraded;
}

void WriteDataToDiskImpl(const trusted_vault_pb::LocalTrustedVault& data,
                         const base::FilePath& file_path,
                         SecurityDomainId security_domain_id) {
  trusted_vault_pb::LocalTrustedVaultFileContent file_proto;
  file_proto.set_serialized_local_trusted_vault(data.SerializeAsString());
  file_proto.set_md5_digest_hex_string(
      MD5StringForTrustedVault(file_proto.serialized_local_trusted_vault()));
  file_proto.set_sha256_digest_hex_string(
      base::Base64Encode(crypto::hash::Sha256(
          base::as_byte_span(file_proto.serialized_local_trusted_vault()))));
  bool success = base::ImportantFileWriter::WriteFileAtomically(
      file_path, file_proto.SerializeAsString(), "TrustedVault");
  if (!success) {
    DLOG(ERROR) << "Failed to write trusted vault file.";
  }
  RecordTrustedVaultFileWriteSuccessForSecurityDomain(security_domain_id,
                                                      success);
}

// Default file access logic LegacyStandaloneTrustedVaultStorage.
// Responsible for mapping per user / per security domain storage to files,
// and required data migrations.
class DefaultFileAccess
    : public LegacyStandaloneTrustedVaultStorage::FileAccess {
 public:
  DefaultFileAccess(const base::FilePath& base_dir,
                    SecurityDomainId security_domain_id)
      : file_path_(LegacyStandaloneTrustedVaultStorage::GetBackendFilePath(
            base_dir,
            security_domain_id)),
        security_domain_id_(security_domain_id) {}
  DefaultFileAccess(const DefaultFileAccess& other) = delete;
  DefaultFileAccess& operator=(const DefaultFileAccess& other) = delete;
  ~DefaultFileAccess() override = default;

  trusted_vault_pb::LocalTrustedVault ReadFromDisk() override {
    trusted_vault_pb::LocalTrustedVault data =
        ReadDataFromDiskImpl(file_path_, security_domain_id_)
            .value_or(trusted_vault_pb::LocalTrustedVault());

    if (UpgradeDataIfNeeded(&data)) {
      // Only write the file if an upgrade was performed.
      WriteToDisk(data);
    }

    return data;
  }

  void WriteToDisk(const trusted_vault_pb::LocalTrustedVault& data) override {
    WriteDataToDiskImpl(data, file_path_, security_domain_id_);
  }

 private:
  const base::FilePath file_path_;
  const SecurityDomainId security_domain_id_;
};

}  // namespace

// static
std::unique_ptr<LegacyStandaloneTrustedVaultStorage>
LegacyStandaloneTrustedVaultStorage::CreateForTesting(
    std::unique_ptr<FileAccess> file_access) {
  return base::WrapUnique(
      new LegacyStandaloneTrustedVaultStorage(std::move(file_access)));
}

// static
base::FilePath LegacyStandaloneTrustedVaultStorage::GetBackendFilePath(
    const base::FilePath& base_dir,
    SecurityDomainId security_domain_id) {
  switch (security_domain_id) {
    case SecurityDomainId::kChromeSync:
      return base_dir.Append(kChromeSyncTrustedVaultFilename);
    case SecurityDomainId::kPasskeys:
      return base_dir.Append(kPasskeysTrustedVaultFilename);
  }
  NOTREACHED();
}

// static
std::optional<trusted_vault_pb::LocalTrustedVault>
LegacyStandaloneTrustedVaultStorage::ReadDataForMigration(
    const base::FilePath& base_dir,
    SecurityDomainId security_domain_id) {
  std::optional<trusted_vault_pb::LocalTrustedVault> data =
      ReadDataFromDiskImpl(GetBackendFilePath(base_dir, security_domain_id),
                           security_domain_id);
  if (!data.has_value()) {
    return std::nullopt;
  }
  UpgradeDataIfNeeded(&data.value());
  return data;
}

LegacyStandaloneTrustedVaultStorage::LegacyStandaloneTrustedVaultStorage(
    const base::FilePath& base_dir,
    SecurityDomainId security_domain_id)
    : file_access_(
          std::make_unique<DefaultFileAccess>(base_dir, security_domain_id)) {}

LegacyStandaloneTrustedVaultStorage::LegacyStandaloneTrustedVaultStorage(
    std::unique_ptr<FileAccess> file_access)
    : file_access_(std::move(file_access)) {
  CHECK(file_access_);
}

LegacyStandaloneTrustedVaultStorage::~LegacyStandaloneTrustedVaultStorage() =
    default;

void LegacyStandaloneTrustedVaultStorage::ReadDataFromDisk() {
  CHECK_EQ(write_batch_depth_, 0);
  data_ = file_access_->ReadFromDisk();
}

void LegacyStandaloneTrustedVaultStorage::BatchMutateStorage(
    base::FunctionRef<void()> mutator) {
  ++write_batch_depth_;
  mutator();
  --write_batch_depth_;
  if (write_batch_depth_ == 0 && has_pending_write_) {
    has_pending_write_ = false;
    WriteToDisk();
  }
}

void LegacyStandaloneTrustedVaultStorage::WriteToDisk() {
  if (write_batch_depth_ > 0) {
    has_pending_write_ = true;
    return;
  }
  file_access_->WriteToDisk(data_);
}

const UserVault* LegacyStandaloneTrustedVaultStorage::AddUserVault(
    const GaiaId& gaia_id) {
  return AddUserVaultImpl(gaia_id);
}

const UserVault* LegacyStandaloneTrustedVaultStorage::FindUserVault(
    const GaiaId& gaia_id) const {
  return FindUserVaultImpl(gaia_id);
}

const UserVault& LegacyStandaloneTrustedVaultStorage::GetUserVault(
    const GaiaId& gaia_id) const {
  const UserVault* user_vault = FindUserVault(gaia_id);
  CHECK(user_vault);
  return *user_vault;
}

const UserVault& LegacyStandaloneTrustedVaultStorage::MutateUserVault(
    const GaiaId& gaia_id,
    base::FunctionRef<void(UserVault&)> mutator) {
  UserVault* user_vault = FindUserVaultImpl(gaia_id);
  if (!user_vault) {
    user_vault = AddUserVaultImpl(gaia_id);
  }
  mutator(*user_vault);
  WriteToDisk();
  return *user_vault;
}

void LegacyStandaloneTrustedVaultStorage::RemoveUserVaults(
    base::FunctionRef<bool(const UserVault&)> predicate) {
  auto* users = data_.mutable_user();
  auto removed = std::ranges::remove_if(*users, predicate);
  if (removed.begin() == users->end()) {
    return;
  }
  users->erase(removed.begin(), removed.end());
  WriteToDisk();
}

UserVault* LegacyStandaloneTrustedVaultStorage::AddUserVaultImpl(
    const GaiaId& gaia_id) {
  CHECK(FindUserVault(gaia_id) == nullptr);

  auto* user_vault = data_.add_user();
  user_vault->set_gaia_id(gaia_id.ToString());
  return user_vault;
}

UserVault* LegacyStandaloneTrustedVaultStorage::FindUserVaultImpl(
    const GaiaId& gaia_id) {
  for (int i = 0; i < data_.user_size(); ++i) {
    if (GaiaId(data_.user(i).gaia_id()) == gaia_id) {
      return data_.mutable_user(i);
    }
  }
  return nullptr;
}

const UserVault* LegacyStandaloneTrustedVaultStorage::FindUserVaultImpl(
    const GaiaId& gaia_id) const {
  for (int i = 0; i < data_.user_size(); ++i) {
    if (GaiaId(data_.user(i).gaia_id()) == gaia_id) {
      return &data_.user(i);
    }
  }
  return nullptr;
}

const LocalDeviceRegistrationInfo&
LegacyStandaloneTrustedVaultStorage::GetLocalDeviceRegistrationInfo(
    const GaiaId& gaia_id) const {
  return GetUserVault(gaia_id).local_device_registration_info();
}

void LegacyStandaloneTrustedVaultStorage::MutateLocalDeviceRegistrationInfo(
    const GaiaId& gaia_id,
    base::FunctionRef<void(LocalDeviceRegistrationInfo&)> mutator) {
  MutateUserVault(gaia_id, [&](UserVault& user_vault) {
    mutator(*user_vault.mutable_local_device_registration_info());
  });
}

const ICloudKeychainRegistrationInfo&
LegacyStandaloneTrustedVaultStorage::GetICloudKeychainRegistrationInfo(
    const GaiaId& gaia_id) const {
  return GetUserVault(gaia_id).icloud_keychain_registration_info();
}

void LegacyStandaloneTrustedVaultStorage::MutateICloudKeychainRegistrationInfo(
    const GaiaId& gaia_id,
    base::FunctionRef<void(ICloudKeychainRegistrationInfo&)> mutator) {
  MutateUserVault(gaia_id, [&](UserVault& user_vault) {
    mutator(*user_vault.mutable_icloud_keychain_registration_info());
  });
}

bool LegacyStandaloneTrustedVaultStorage::
    GetLastRegistrationReturnedLocalDataObsolete(const GaiaId& gaia_id) const {
  const UserVault* user_vault = FindUserVault(gaia_id);
  return user_vault &&
         user_vault->last_registration_returned_local_data_obsolete();
}

void LegacyStandaloneTrustedVaultStorage::
    SetLastRegistrationReturnedLocalDataObsolete(const GaiaId& gaia_id,
                                                 bool obsolete) {
  MutateUserVault(gaia_id, [&](UserVault& user_vault) {
    user_vault.set_last_registration_returned_local_data_obsolete(obsolete);
  });
}

std::vector<std::vector<uint8_t>>
LegacyStandaloneTrustedVaultStorage::GetVaultKeys(const GaiaId& gaia_id) const {
  const UserVault* user_vault = FindUserVault(gaia_id);
  return user_vault ? GetAllVaultKeys(*user_vault)
                    : std::vector<std::vector<uint8_t>>();
}

int LegacyStandaloneTrustedVaultStorage::GetLastKeyVersion(
    const GaiaId& gaia_id) const {
  const UserVault* user_vault = FindUserVault(gaia_id);
  return user_vault ? user_vault->last_vault_key_version() : 0;
}

void LegacyStandaloneTrustedVaultStorage::SetVaultKeys(
    const GaiaId& gaia_id,
    const std::vector<std::vector<uint8_t>>& keys,
    int last_key_version) {
  MutateUserVault(gaia_id, [&](UserVault& user_vault) {
    user_vault.set_last_vault_key_version(last_key_version);
    user_vault.clear_vault_key();
    for (const std::vector<uint8_t>& key : keys) {
      AssignBytesToProtoString(
          key, user_vault.add_vault_key()->mutable_key_material());
    }
  });
}

bool LegacyStandaloneTrustedVaultStorage::GetKeysMarkedAsStaleByConsumer(
    const GaiaId& gaia_id) const {
  const UserVault* user_vault = FindUserVault(gaia_id);
  return user_vault && user_vault->keys_marked_as_stale_by_consumer();
}

void LegacyStandaloneTrustedVaultStorage::SetKeysMarkedAsStaleByConsumer(
    const GaiaId& gaia_id,
    bool stale) {
  MutateUserVault(gaia_id, [&](UserVault& user_vault) {
    user_vault.set_keys_marked_as_stale_by_consumer(stale);
  });
}

int64_t LegacyStandaloneTrustedVaultStorage::GetLastFailedRequestMillis(
    const GaiaId& gaia_id) const {
  const UserVault* user_vault = FindUserVault(gaia_id);
  return user_vault ? user_vault->last_failed_request_millis_since_unix_epoch()
                    : 0;
}

void LegacyStandaloneTrustedVaultStorage::SetLastFailedRequestMillis(
    const GaiaId& gaia_id,
    int64_t last_failed_request_millis) {
  MutateUserVault(gaia_id, [&](UserVault& user_vault) {
    user_vault.set_last_failed_request_millis_since_unix_epoch(
        last_failed_request_millis);
  });
}

bool LegacyStandaloneTrustedVaultStorage::HasNonConstantKey(
    const GaiaId& gaia_id) const {
  const UserVault* user_vault = FindUserVault(gaia_id);
  if (!user_vault) {
    return false;
  }
  std::string constant_key_as_proto_string;
  AssignBytesToProtoString(GetConstantTrustedVaultKey(),
                           &constant_key_as_proto_string);
  for (const trusted_vault_pb::LocalTrustedVaultKey& key :
       user_vault->vault_key()) {
    if (key.key_material() != constant_key_as_proto_string) {
      return true;
    }
  }
  return false;
}

// static
std::vector<std::vector<uint8_t>>
LegacyStandaloneTrustedVaultStorage::GetAllVaultKeys(
    const UserVault& per_user_vault) {
  std::vector<std::vector<uint8_t>> vault_keys;
  for (const trusted_vault_pb::LocalTrustedVaultKey& key :
       per_user_vault.vault_key()) {
    vault_keys.emplace_back(ProtoStringToBytes(key.key_material()));
  }
  return vault_keys;
}
}  // namespace trusted_vault
