// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_VIEW_INTERNAL_SYNC_WEB_VIEW_TRUSTED_VAULT_CLIENT_H_
#define IOS_WEB_VIEW_INTERNAL_SYNC_WEB_VIEW_TRUSTED_VAULT_CLIENT_H_

#include "components/trusted_vault/trusted_vault_client.h"

namespace trusted_vault {
struct TrustedVaultKeyAndVersion;
}  // namespace trusted_vault

namespace ios_web_view {

// ChromeWebView implementation of TrustedVaultClient.
// This class uses the Chrome trusted vault service to store the shared keys.
class WebViewTrustedVaultClient : public trusted_vault::TrustedVaultClient {
 public:
  explicit WebViewTrustedVaultClient();
  ~WebViewTrustedVaultClient() override;

  // TrustedVaultClient implementation.
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  void FetchKeys(
      const CoreAccountInfo& account_info,
      base::OnceCallback<
          void(const std::vector<trusted_vault::TrustedVaultKeyAndVersion>&)>
          callback) override;
  void StoreKeys(
      const GaiaId& gaia_id,
      const std::vector<std::vector<uint8_t>>& keys,
      int last_key_version,
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger)
      override;
  void MarkLocalKeysAsStale(const CoreAccountInfo& account_info,
                            base::OnceCallback<void(bool)> callback) override;
  void GetIsRecoverabilityDegraded(
      const CoreAccountInfo& account_info,
      base::OnceCallback<void(bool)> callback) override;
  void AddTrustedRecoveryMethod(
      const GaiaId& gaia_id,
      const std::vector<uint8_t>& public_key,
      int method_type_hint,
      base::OnceCallback<void(bool)> callback) override;
  void IsEnrolled(const CoreAccountInfo& account_info,
                  base::OnceCallback<void(bool, Staleness)> callback) override;
  void CanEnroll(const CoreAccountInfo& account_info,
                 base::OnceCallback<void(bool)> callback) override;
  void Enroll(const CoreAccountInfo& account_info,
              base::OnceCallback<void(const std::vector<uint8_t>&, int)>
                  callback) override;
  void ClearLocalDataForAccount(const CoreAccountInfo& account_info) override;

  // Not copyable or movable
  WebViewTrustedVaultClient(const WebViewTrustedVaultClient&) = delete;
  WebViewTrustedVaultClient& operator=(const WebViewTrustedVaultClient&) =
      delete;
};

}  // namespace ios_web_view

#endif  // IOS_WEB_VIEW_INTERNAL_SYNC_WEB_VIEW_TRUSTED_VAULT_CLIENT_H_
