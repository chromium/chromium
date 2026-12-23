// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/frontend_trusted_vault_connection.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "components/trusted_vault/command_line_switches.h"
#include "components/trusted_vault/recovery_key_store_connection.h"
#include "components/trusted_vault/recovery_key_store_connection_impl.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher_frontend.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_connection_impl.h"
#include "components/trusted_vault/vault_service_client_impl.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"

namespace trusted_vault {

namespace {

// Exposes a `TrustedVaultAccessTokenFetcher` backed directly by an owned
// `TrustedVaultAccessTokenFetcherFrontend` on the UI thread.
class AccessTokenFetcherWrapper : public TrustedVaultAccessTokenFetcher {
 public:
  explicit AccessTokenFetcherWrapper(signin::IdentityManager* identity_manager)
      : identity_manager_(identity_manager),
        access_token_fetcher_frontend_(identity_manager) {}

  // TrustedVaultAccessTokenFetcher:
  void FetchAccessToken(const CoreAccountId& account_id,
                        TokenCallback callback) override {
    return access_token_fetcher_frontend_.FetchAccessToken(account_id,
                                                           std::move(callback));
  }

  std::unique_ptr<TrustedVaultAccessTokenFetcher> Clone() override {
    return std::make_unique<AccessTokenFetcherWrapper>(identity_manager_);
  }

 private:
  const raw_ptr<signin::IdentityManager> identity_manager_;
  TrustedVaultAccessTokenFetcherFrontend access_token_fetcher_frontend_;
};

}  // namespace

std::unique_ptr<TrustedVaultConnection> NewFrontendTrustedVaultConnection(
    signin::IdentityManager* identity_manager,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    bool allow_silent_security_domain_creation) {
  CHECK(identity_manager);
  CHECK(url_loader_factory);
  return std::make_unique<TrustedVaultConnectionImpl>(
      trusted_vault::ExtractTrustedVaultServiceURLFromCommandLine(),
      url_loader_factory->Clone(),
      std::make_unique<AccessTokenFetcherWrapper>(identity_manager),
      allow_silent_security_domain_creation);
}

std::unique_ptr<RecoveryKeyStoreConnection>
NewFrontendRecoveryKeyStoreConnection(
    signin::IdentityManager* identity_manager,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  CHECK(identity_manager);
  CHECK(url_loader_factory);
  return std::make_unique<RecoveryKeyStoreConnectionImpl>(
      url_loader_factory->Clone(),
      std::make_unique<VaultServiceClientImpl>(
          url_loader_factory->Clone(),
          std::make_unique<AccessTokenFetcherWrapper>(identity_manager)));
}

}  // namespace trusted_vault
