// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/passkeys_enrollment_handler.h"

#include <utility>

#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/notimplemented.h"

namespace trusted_vault {

PasskeysEnrollmentHandler::PasskeysEnrollmentHandler(
    CoreAccountInfo primary_account,
    KeyStorage* key_storage,
    PhysicalDeviceStorage* physical_device_storage,
    RecoveryFactorRegistrationStorage* registration_storage,
    DomainStateHandler* domain_state_handler,
    TrustedVaultConnection* connection)
    : primary_account_(std::move(primary_account)),
      key_storage_(CHECK_DEREF(key_storage)),
      physical_device_storage_(CHECK_DEREF(physical_device_storage)),
      registration_storage_(CHECK_DEREF(registration_storage)),
      domain_state_handler_(CHECK_DEREF(domain_state_handler)),
      connection_(CHECK_DEREF(connection)) {}

PasskeysEnrollmentHandler::~PasskeysEnrollmentHandler() = default;

void PasskeysEnrollmentHandler::CanEnroll(CanEnrollCallback callback) {
  // TODO(crbug.com/597707729): Implement CanEnroll() for passkeys.
  NOTIMPLEMENTED();
}

void PasskeysEnrollmentHandler::Enroll(EnrollCallback callback) {
  // TODO(crbug.com/597707729): Implement Enroll() for passkeys.
  NOTIMPLEMENTED();
}

}  // namespace trusted_vault
