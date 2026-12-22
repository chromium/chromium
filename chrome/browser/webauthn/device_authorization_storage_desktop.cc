// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/device_authorization_storage_desktop.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/strings/string_view_util.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_key.pb.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_local_storage.pb.h"
#include "crypto/secure_util.h"
#include "google_apis/gaia/gaia_id.h"

namespace webauthn {
namespace {

void ZeroCachedKeys(CachedDeviceAuthorizationKeys& cached_keys) {
  if (!cached_keys.has_keys()) {
    return;
  }
  for (auto& key : *cached_keys.mutable_keys()->mutable_keys()) {
    if (key.has_key()) {
      crypto::SecureZeroBuffer(base::as_writable_byte_span(*key.mutable_key()));
    }
  }
}

void ZeroLocalStorageProto(DeviceAuthorizationLocalStorage& storage_proto) {
  for (auto& [gaia_id, cached_keys] :
       *storage_proto.mutable_keys_by_gaia_id()) {
    ZeroCachedKeys(cached_keys);
  }
}

bool CachedKeysEqual(const CachedDeviceAuthorizationKeys& lhs,
                     const CachedDeviceAuthorizationKeys& rhs) {
  if (lhs.cache_version() != rhs.cache_version() ||
      lhs.keys().keys_size() != rhs.keys().keys_size()) {
    return false;
  }
  for (int i = 0; i < lhs.keys().keys_size(); ++i) {
    const auto& lhs_key = lhs.keys().keys(i);
    const auto& rhs_key = rhs.keys().keys(i);
    if (lhs_key.version() != rhs_key.version() ||
        lhs_key.key().size() != rhs_key.key().size() ||
        !crypto::SecureMemEqual(base::as_byte_span(lhs_key.key()),
                                base::as_byte_span(rhs_key.key()))) {
      return false;
    }
  }
  return true;
}

bool WriteStorageProtoToDisk(
    const base::FilePath& file_path,
    const os_crypt_async::Encryptor& encryptor,
    const DeviceAuthorizationLocalStorage& storage_proto) {
  std::string serialized;
  if (!storage_proto.SerializeToString(&serialized)) {
    crypto::SecureZeroBuffer(base::as_writable_byte_span(serialized));
    return false;
  }
  std::optional<std::vector<uint8_t>> encrypted_content =
      encryptor.EncryptString(serialized);
  crypto::SecureZeroBuffer(base::as_writable_byte_span(serialized));
  if (!encrypted_content.has_value()) {
    return false;
  }

  return base::ImportantFileWriter::WriteFileAtomically(
      file_path, base::as_string_view(*encrypted_content));
}

}  // namespace

DeviceAuthorizationStorageDesktop::DeviceAuthorizationStorageDesktop(
    base::FilePath file_path,
    scoped_refptr<const os_crypt_async::Encryptor> encryptor)
    : file_path_(std::move(file_path)), encryptor_(std::move(encryptor)) {
  CHECK(encryptor_);
  ReadFromDisk();
}

DeviceAuthorizationStorageDesktop::~DeviceAuthorizationStorageDesktop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& [gaia_id, cached_keys] : accounts_) {
    ZeroCachedKeys(cached_keys);
  }
}

std::optional<CachedDeviceAuthorizationKeys>
DeviceAuthorizationStorageDesktop::GetCachedKeys(const GaiaId& gaia_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto account_it = accounts_.find(gaia_id);
  if (account_it == accounts_.end()) {
    return std::nullopt;
  }
  return account_it->second;
}

bool DeviceAuthorizationStorageDesktop::StoreKeys(
    const GaiaId& gaia_id,
    const CachedDeviceAuthorizationKeys& keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (gaia_id.empty()) {
    return false;
  }
  auto account_it = accounts_.find(gaia_id);
  if (account_it != accounts_.end() &&
      CachedKeysEqual(account_it->second, keys)) {
    return true;
  }

  DeviceAuthorizationLocalStorage storage_proto;
  for (const auto& [existing_gaia_id, cached_keys] : accounts_) {
    if (existing_gaia_id == gaia_id) {
      continue;
    }
    (*storage_proto.mutable_keys_by_gaia_id())[existing_gaia_id.ToString()] =
        cached_keys;
  }
  (*storage_proto.mutable_keys_by_gaia_id())[gaia_id.ToString()] = keys;

  const bool written =
      WriteStorageProtoToDisk(file_path_, *encryptor_, storage_proto);
  ZeroLocalStorageProto(storage_proto);
  if (written) {
    if (account_it != accounts_.end()) {
      ZeroCachedKeys(account_it->second);
      account_it->second = keys;
    } else {
      accounts_.emplace(gaia_id, keys);
    }
  }
  return written;
}

void DeviceAuthorizationStorageDesktop::RetainKeysForAccounts(
    const base::flat_set<GaiaId>& active_gaia_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  bool any_removed = false;
  for (auto& [gaia_id, cached_keys] : accounts_) {
    if (!active_gaia_ids.contains(gaia_id)) {
      ZeroCachedKeys(cached_keys);
      any_removed = true;
    }
  }
  if (!any_removed) {
    return;
  }
  base::EraseIf(accounts_, [&](const auto& entry) {
    return !active_gaia_ids.contains(entry.first);
  });

  // If deleting the file fails, intentionally fall through to overwrite it with
  // an empty storage proto so stale keys are not left behind on disk.
  if (accounts_.empty() && base::DeleteFile(file_path_)) {
    return;
  }

  DeviceAuthorizationLocalStorage storage_proto;
  for (const auto& [gaia_id, cached_keys] : accounts_) {
    (*storage_proto.mutable_keys_by_gaia_id())[gaia_id.ToString()] =
        cached_keys;
  }
  WriteStorageProtoToDisk(file_path_, *encryptor_, storage_proto);
  ZeroLocalStorageProto(storage_proto);
}

void DeviceAuthorizationStorageDesktop::ReadFromDisk() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::PathExists(file_path_)) {
    return;
  }

  std::string ciphertext;
  if (!base::ReadFileToString(file_path_, &ciphertext)) {
    return;
  }

  os_crypt_async::Encryptor::DecryptFlags decrypt_flags;
  std::optional<std::string> decrypted_content =
      encryptor_->DecryptData(base::as_byte_span(ciphertext), &decrypt_flags);
  if (!decrypted_content.has_value()) {
    return;
  }

  DeviceAuthorizationLocalStorage storage_proto;
  const bool parsed = storage_proto.ParseFromString(*decrypted_content);
  crypto::SecureZeroBuffer(base::as_writable_byte_span(*decrypted_content));
  if (!parsed) {
    ZeroLocalStorageProto(storage_proto);
    return;
  }

  if (decrypt_flags.should_reencrypt) {
    WriteStorageProtoToDisk(file_path_, *encryptor_, storage_proto);
  }

  for (auto& [gaia_id_str, cached_keys] :
       *storage_proto.mutable_keys_by_gaia_id()) {
    if (!gaia_id_str.empty()) {
      accounts_.emplace(GaiaId(gaia_id_str), std::move(cached_keys));
    } else {
      ZeroCachedKeys(cached_keys);
    }
  }
}

}  // namespace webauthn
