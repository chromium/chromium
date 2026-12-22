// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEBAUTHN_DEVICE_AUTHORIZATION_CLIENT_DESKTOP_H_
#define CHROME_BROWSER_WEBAUTHN_DEVICE_AUTHORIZATION_CLIENT_DESKTOP_H_

#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_client.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_types.h"

class GaiaId;

namespace os_crypt_async {
class Encryptor;
class OSCryptAsync;
}  // namespace os_crypt_async

namespace sync_pb {
class GetDeviceAuthorizationKeyRequest;
}  // namespace sync_pb

namespace webauthn {

class CachedDeviceAuthorizationKeys;
class DeviceAuthorizationStorageDesktop;

// UI-thread desktop implementation of `DeviceAuthorizationClient`.
//
// Delegates encrypted on-disk persistence and in-memory key caching to a
// `DeviceAuthorizationStorageDesktop` owned via `base::SequenceBound` on a
// background blocking sequence, and queues storage calls in FIFO order until
// `os_crypt_async::OSCryptAsync` provides an encryptor.
class DeviceAuthorizationClientDesktop : public DeviceAuthorizationClient {
 public:
  // `os_crypt_async` must be non-null and outlive this client.
  DeviceAuthorizationClientDesktop(
      const base::FilePath& profile_path,
      os_crypt_async::OSCryptAsync* os_crypt_async);
  DeviceAuthorizationClientDesktop(const DeviceAuthorizationClientDesktop&) =
      delete;
  DeviceAuthorizationClientDesktop& operator=(
      const DeviceAuthorizationClientDesktop&) = delete;
  ~DeviceAuthorizationClientDesktop() override;

  // DeviceAuthorizationClient:
  void GetCachedKeys(const GaiaId& gaia_id,
                     GetCachedKeysCallback callback) override;
  void StoreKeys(const GaiaId& gaia_id,
                 const CachedDeviceAuthorizationKeys& keys,
                 StoreKeysCallback callback) override;
  void PopulatePlatformData(const GaiaId& gaia_id,
                            sync_pb::GetDeviceAuthorizationKeyRequest request,
                            PopulatePlatformDataCallback callback) override;
  void RetainKeysForAccounts(
      const base::flat_set<GaiaId>& active_gaia_ids) override;

 private:
  void OnEncryptorReceived(base::FilePath file_path,
                           scoped_refptr<os_crypt_async::Encryptor> encryptor);

  base::SequenceBound<DeviceAuthorizationStorageDesktop> storage_;
  std::vector<base::OnceClosure> pending_tasks_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<DeviceAuthorizationClientDesktop> weak_ptr_factory_{
      this};
};

}  // namespace webauthn

#endif  // CHROME_BROWSER_WEBAUTHN_DEVICE_AUTHORIZATION_CLIENT_DESKTOP_H_
