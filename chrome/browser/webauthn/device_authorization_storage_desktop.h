// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEBAUTHN_DEVICE_AUTHORIZATION_STORAGE_DESKTOP_H_
#define CHROME_BROWSER_WEBAUTHN_DEVICE_AUTHORIZATION_STORAGE_DESKTOP_H_

#include <optional>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_local_storage.pb.h"
#include "google_apis/gaia/gaia_id.h"

namespace os_crypt_async {
class Encryptor;
}  // namespace os_crypt_async

namespace webauthn {

// File name within the profile directory used to persist encrypted device
// authorization keys.
inline constexpr base::FilePath::CharType kDeviceAuthorizationKeysFileName[] =
    FILE_PATH_LITERAL("device_authorization_keys.pb");

// Synchronous storage backend for desktop device authorization keys.
//
// Lives exclusively on a background blocking sequence (typically owned via
// `base::SequenceBound`). Persists per-account keys in an encrypted
// `DeviceAuthorizationLocalStorage` protobuf file on disk, caches them in
// memory, and zeroes transient plaintext buffers after use.
class DeviceAuthorizationStorageDesktop {
 public:
  // Constructs the storage backend and synchronously loads any persisted keys
  // from `file_path`. `encryptor` must be non-null.
  DeviceAuthorizationStorageDesktop(
      base::FilePath file_path,
      scoped_refptr<const os_crypt_async::Encryptor> encryptor);
  DeviceAuthorizationStorageDesktop(const DeviceAuthorizationStorageDesktop&) =
      delete;
  DeviceAuthorizationStorageDesktop& operator=(
      const DeviceAuthorizationStorageDesktop&) = delete;
  ~DeviceAuthorizationStorageDesktop();

  // Returns the cached keys for `gaia_id`, or `std::nullopt` if none are
  // cached.
  std::optional<CachedDeviceAuthorizationKeys> GetCachedKeys(
      const GaiaId& gaia_id) const;

  // Persists `keys` for `gaia_id` to disk and updates the in-memory cache only
  // if the disk write succeeds. Skips writing to disk and returns true if
  // `keys` match the currently cached keys for `gaia_id`. Returns false if
  // `gaia_id` is empty or encryption/writing fails.
  bool StoreKeys(const GaiaId& gaia_id,
                 const CachedDeviceAuthorizationKeys& keys);

  // Removes cached keys for any account not in `active_gaia_ids` from memory
  // and persists the pruned map to disk, deleting the file if no accounts
  // remain. Skips disk operations if no accounts were removed.
  void RetainKeysForAccounts(const base::flat_set<GaiaId>& active_gaia_ids);

 private:
  void ReadFromDisk();

  const base::FilePath file_path_;
  const scoped_refptr<const os_crypt_async::Encryptor> encryptor_;
  // TODO(crbug.com/570578262): Migrate `CachedDeviceAuthorizationKeys` to
  // `crypto::ProcessBoundString` so cached key bytes are process-bound in
  // memory.
  base::flat_map<GaiaId, CachedDeviceAuthorizationKeys> accounts_;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace webauthn

#endif  // CHROME_BROWSER_WEBAUTHN_DEVICE_AUTHORIZATION_STORAGE_DESKTOP_H_
