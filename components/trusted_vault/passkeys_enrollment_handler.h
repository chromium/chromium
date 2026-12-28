// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_PASSKEYS_ENROLLMENT_HANDLER_H_
#define COMPONENTS_TRUSTED_VAULT_PASSKEYS_ENROLLMENT_HANDLER_H_

#include "base/memory/raw_ref.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/enrollment_handler.h"

namespace trusted_vault {

class DomainStateHandler;
class KeyStorage;
class PhysicalDeviceStorage;
class RecoveryFactorRegistrationStorage;
class TrustedVaultConnection;

// Handles enrollment into the `kPasskeys` security domain by creating the
// security domain with the local physical device as the initial member.
class PasskeysEnrollmentHandler : public EnrollmentHandler {
 public:
  // `key_storage`, `physical_device_storage`, `registration_storage`,
  // `domain_state_handler`, and `connection` must not be null and must outlive
  // this object.
  PasskeysEnrollmentHandler(
      CoreAccountInfo primary_account,
      KeyStorage* key_storage,
      PhysicalDeviceStorage* physical_device_storage,
      RecoveryFactorRegistrationStorage* registration_storage,
      DomainStateHandler* domain_state_handler,
      TrustedVaultConnection* connection);
  PasskeysEnrollmentHandler(const PasskeysEnrollmentHandler&) = delete;
  PasskeysEnrollmentHandler& operator=(const PasskeysEnrollmentHandler&) =
      delete;
  ~PasskeysEnrollmentHandler() override;

  // EnrollmentHandler:
  void CanEnroll(CanEnrollCallback callback) override;
  void Enroll(EnrollCallback callback) override;

 private:
  const CoreAccountInfo primary_account_;
  const raw_ref<KeyStorage> key_storage_;
  const raw_ref<PhysicalDeviceStorage> physical_device_storage_;
  const raw_ref<RecoveryFactorRegistrationStorage> registration_storage_;
  const raw_ref<DomainStateHandler> domain_state_handler_;
  const raw_ref<TrustedVaultConnection> connection_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_PASSKEYS_ENROLLMENT_HANDLER_H_
