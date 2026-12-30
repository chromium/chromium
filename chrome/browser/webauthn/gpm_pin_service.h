// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEBAUTHN_GPM_PIN_SERVICE_H_
#define CHROME_BROWSER_WEBAUTHN_GPM_PIN_SERVICE_H_

#include <memory>
#include <optional>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/webauthn/gpm/gpm_pin.h"
#include "chrome/browser/webauthn/gpm_pin_availability.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"

struct CoreAccountInfo;

namespace signin {
class IdentityManager;
}  // namespace signin

namespace webauthn {

// Verifies and sets the Google Password Manager (GPM) PIN for the in-browser
// GPM passkey authenticator.
//
// Callbacks are never run synchronously.
//
// TODO(crbug.com/570170982): Back `FetchPinState()`, `VerifyPin()`, and
// `SetPin()` with Trusted Vault. Until then those operations remain stubbed.
class GpmPinService : public KeyedService {
 public:
  // TODO(crbug.com/570170982): Replace or align with GPM PIN metadata in
  // //components/trusted_vault once that lands.
  struct PinState {
    GpmPinAvailability availability = GpmPinAvailability::kGpmPinUnset;
    // True if the PIN is alphanumeric rather than 6 digits. Only meaningful if
    // `availability` is `kGpmPinSetAndUsable`.
    bool is_arbitrary = false;
  };

  enum class VerifyPinResult {
    kSuccess,
    kIncorrectPin,
    kLocked,
    kError,
  };

  // Runs with `std::nullopt` if the state could not be determined.
  using PinStateCallback = base::OnceCallback<void(std::optional<PinState>)>;
  using VerifyPinCallback =
      base::OnceCallback<void(VerifyPinResult, int remaining_attempts)>;
  using SetPinCallback = base::OnceCallback<void(bool success)>;
  using HasCachedPinCallback =
      base::OnceCallback<void(std::optional<bool> has_pin)>;

  // `identity_manager` and `trusted_vault_gpm_pin_client` may be null;
  // operations that require them then report failure or an unknown state.
  // When non-null, `identity_manager` must outlive `GpmPinService` (or remain
  // valid until `Shutdown()` is called).
  GpmPinService(signin::IdentityManager* identity_manager,
                std::unique_ptr<trusted_vault::TrustedVaultGpmPinClient>
                    trusted_vault_gpm_pin_client);
  GpmPinService(const GpmPinService&) = delete;
  GpmPinService& operator=(const GpmPinService&) = delete;
  ~GpmPinService() override;

  // KeyedService:
  void Shutdown() override;

  // Fetches the PIN state from the security domain service, falling back to the
  // locally cached state if that fails. Call before prompting for the PIN so
  // that PIN changes on other devices are picked up.
  virtual void FetchPinState(const CoreAccountInfo& account,
                             PinStateCallback callback);

  virtual void VerifyPin(const CoreAccountInfo& account,
                         GpmPin pin,
                         VerifyPinCallback callback);

  // Replaces any existing PIN and resets the remaining attempts. Whether the
  // PIN is 6 digits or arbitrary is inferred from `new_pin`.
  virtual void SetPin(const CoreAccountInfo& account,
                      GpmPin new_pin,
                      SetPinCallback callback);

  // Checks whether a GPM PIN is cached locally for `account`. Reports
  // `std::nullopt` if `account` is not (or is no longer) the current primary
  // account or the cache is unavailable. In-flight callbacks are dropped if
  // `Shutdown()` or destruction occurs before the read completes.
  virtual void HasCachedPin(const CoreAccountInfo& account,
                            HasCachedPinCallback callback);

 private:
  void OnGetCachedPinState(
      const CoreAccountInfo& account,
      HasCachedPinCallback callback,
      trusted_vault::TrustedVaultGpmPinClient::GetCachedPinStateResult result);
  bool IsCurrentPrimaryAccount(const CoreAccountInfo& account) const;

  raw_ptr<signin::IdentityManager> identity_manager_ = nullptr;
  std::unique_ptr<trusted_vault::TrustedVaultGpmPinClient>
      trusted_vault_gpm_pin_client_;
  base::WeakPtrFactory<GpmPinService> weak_ptr_factory_{this};
};

}  // namespace webauthn

#endif  // CHROME_BROWSER_WEBAUTHN_GPM_PIN_SERVICE_H_
