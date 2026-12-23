// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_FRONTEND_TRUSTED_VAULT_CONNECTION_H_
#define COMPONENTS_TRUSTED_VAULT_FRONTEND_TRUSTED_VAULT_CONNECTION_H_

// UI-thread factory functions for frontend callers that communicate directly
// with trusted vault or recovery key store services instead of going through
// `TrustedVaultClient`.

#include <memory>

#include "base/memory/scoped_refptr.h"

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace signin {
class IdentityManager;
}

namespace trusted_vault {

class RecoveryKeyStoreConnection;
class TrustedVaultConnection;

// Create a new `TrustedVaultConnection`. This is for cases where a
// security domain secret is managed outside of //components/trusted_vault.
// For most cases, see `TrustedVaultClient`.
// When `allow_silent_security_domain_creation` is true,
// `RegisterAuthenticationFactor()` permits unknown/non-positive key versions
// that may create a new security domain on the server.
std::unique_ptr<TrustedVaultConnection> NewFrontendTrustedVaultConnection(
    signin::IdentityManager* identity_manager,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    bool allow_silent_security_domain_creation = false);

// Creates a new `RecoveryKeyStoreConnection` for frontend callers on the UI
// thread. The returned connection and its requests must be used and destroyed
// on the UI thread. Neither `identity_manager` nor `url_loader_factory` may be
// null. `identity_manager` must outlive the returned connection and any
// requests created by it.
std::unique_ptr<RecoveryKeyStoreConnection>
NewFrontendRecoveryKeyStoreConnection(
    signin::IdentityManager* identity_manager,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_FRONTEND_TRUSTED_VAULT_CONNECTION_H_
