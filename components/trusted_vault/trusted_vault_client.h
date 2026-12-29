// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CLIENT_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/observer_list_types.h"

struct CoreAccountInfo;
class GaiaId;

namespace trusted_vault {

struct TrustedVaultKeyAndVersion;

// Represents the UI elements which contain trusted vault error button. These
// values are persisted to logs. Entries should not be renumbered and numeric
// values should never be reused. Keep in sync w/ TrustedVaultUserActionTrigger
// in tools/metrics/histograms/metadata/sync/enums.xml.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.trusted_vault
// LINT.IfChange(TrustedVaultUserActionTrigger)
enum class TrustedVaultUserActionTriggerForUMA {
  // Settings pages, used on all platforms except ChromeOS.
  kSettings = 0,
  // Used on desktop platform only.
  kProfileMenu = 1,
  // Used on Android, ChromeOS, and iOS. Represents OS-level notification.
  kNotification = 2,
  // Used on iOS only. Represents Infobar on the New Tab Page.
  // TODO(crbug.com/40131571): record this bucket bucket on Android once
  // corresponding UI added.
  kNewTabPageInfobar = 3,
  // This dialog is shown on Android and iOS during sign-in or sign-up flows
  // when there is an error preventing passwords from being fetched from
  // an account (e.g. need to retrieve trusted vault key for passwords).
  kPasswordManagerErrorMessage = 4,
  // Used on iOS and Android, from the account menu.
  kAccountMenu = 5,
  // From the Password Manager Settings (used on iOS and Desktop).
  kPasswordManagerSettings = 6,
  // From the passwords keyboard accessory (only used on Android).
  kPasswordManagerKeyboardAccessory = 7,
  // From the passkey unlock error UI (only used on Desktop).
  kPasskeyUnlockProfileMenu = 8,
  // From the passkey authenticator window (only used on Desktop).
  kPasskeyBootstrappingFlow = 9,
  // From the password save prompt (used on iOS and Desktop).
  kPasswordSavePrompt = 10,
  // From the passkey unlock promo card in Password Manager (Desktop).
  kGpmSettingsPasskeyPromoCard = 11,
  // From the passkey unlock error UI in the app menu (Desktop).
  kPasskeyUnlockAppMenu = 12,
  // From the password autofill dropdown unlock suggestion (Desktop).
  kPasswordAutofillDropdown = 13,
  // From the passkey unlock error UI in Chrome Settings (Desktop).
  kPasskeyUnlockSettings = 14,
  kMaxValue = kPasskeyUnlockSettings
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/sync/enums.xml:TrustedVaultUserActionTrigger)

// Interface that allows platform-specific logic related to accessing locally
// available trusted vault encryption keys.
class TrustedVaultClient {
 public:
  // Describes how current a value returned by an asynchronous
  // `TrustedVaultClient` method is with respect to the server state.
  enum class Staleness {
    // The value reflects a confirmed server response (or current local state
    // when no server check was required).
    kFresh,
    // The server check failed transiently (or was throttled); the accompanying
    // value is the last known locally cached value and may be outdated.
    kStale,
    // The value could not be determined and no cached fallback is available
    // (for example, a transient error on an uncached lookup, a missing
    // identity, or an unimplemented platform). Callers must not rely on the
    // accompanying value.
    kUnknown,
  };

  class Observer : public base::CheckedObserver {
   public:
    Observer() = default;
    Observer(const Observer&) = delete;
    Observer& operator=(const Observer&) = delete;
    ~Observer() override = default;

    // Invoked when the keys inside the vault have changed.
    // The `trigger` parameter indicates which user action most likely caused
    // the keys to have changed.
    // If `trigger` is not set, then keys weren't changed because of an explicit
    // user interaction with trusted vault related UIs.
    virtual void OnTrustedVaultKeysChanged(
        std::optional<TrustedVaultUserActionTriggerForUMA> trigger) = 0;

    // Invoked when the recoverability of the keys has changed.
    virtual void OnTrustedVaultRecoverabilityChanged() = 0;
  };

  TrustedVaultClient() = default;

  TrustedVaultClient(const TrustedVaultClient&) = delete;
  TrustedVaultClient& operator=(const TrustedVaultClient&) = delete;

  virtual ~TrustedVaultClient() = default;

  // Adds/removes an observer.
  virtual void AddObserver(Observer* observer) = 0;
  virtual void RemoveObserver(Observer* observer) = 0;

  // Asynchronously fetches the encryption keys for `account_info` without
  // prompting the user.
  //
  // `cb` is invoked with the known keys ordered by ascending version (oldest to
  // newest; the last element is the most recent), or an empty list if none are
  // available.
  //
  // Caching and rate limits:
  // - Locally cached keys are returned directly unless they were marked stale.
  // - If no usable keys are cached or keys were marked stale, the
  //   implementation may contact the server to recover newer keys. Responses
  //   confirming no newer keys exist are not throttled, so callers must not
  //   poll `FetchKeys()` when it returns empty; wait for
  //   `Observer::OnTrustedVaultKeysChanged()` instead.
  virtual void FetchKeys(
      const CoreAccountInfo& account_info,
      base::OnceCallback<void(const std::vector<TrustedVaultKeyAndVersion>&)>
          cb) = 0;

  // Marks locally cached keys for `account_info` as potentially out of date so
  // the next `FetchKeys()` contacts the server to verify them or fetch newer
  // keys.
  //
  // `cb` is invoked with `true` if local state may have changed (meaning a
  // follow-up `FetchKeys()` is worthwhile), or `false` if the call had no
  // effect (e.g. keys were already stale, absent, or the operation is
  // unsupported).
  //
  // Usage rules:
  // - Wait for `cb` before calling `FetchKeys()`; calling `FetchKeys()` while
  //   `MarkLocalKeysAsStale()` is in flight has unspecified ordering.
  // - Do not run `MarkLocalKeysAsStale()` + `FetchKeys()` in a retry loop.
  //   Server checks that confirm keys are up to date are not throttled, so
  //   limit this flow to decryption failures, explicit reset signals, or
  //   user-initiated encryption flows, and cap retries (typically to one).
  virtual void MarkLocalKeysAsStale(const CoreAccountInfo& account_info,
                                    base::OnceCallback<void(bool)> cb) = 0;

  // Allows implementations to store encryption keys fetched by other means such
  // as Web interactions. Implementations are free to completely ignore these
  // keys, so callers may not assume that later calls to FetchKeys() would
  // necessarily return the keys passed here.
  // The `trigger` parameter, if set, indicates which explicit user interaction
  // with trusted vault related UIs led to new keys being retrieved.
  virtual void StoreKeys(
      const GaiaId& gaia_id,
      const std::vector<std::vector<uint8_t>>& keys,
      int last_key_version,
      std::optional<TrustedVaultUserActionTriggerForUMA> trigger) = 0;

  // Returns whether recoverability of the keys is degraded and user action is
  // required to add a new method. This may be called frequently and
  // implementations are responsible for implementing caching and possibly
  // throttling.
  virtual void GetIsRecoverabilityDegraded(
      const CoreAccountInfo& account_info,
      base::OnceCallback<void(bool)> cb) = 0;

  // Registers a new trusted recovery method that can be used to retrieve keys,
  // usually for the purpose of resolving a recoverability-degraded case
  // surfaced by GetIsRecoverabilityDegraded(). |method_type_hint| is an opaque
  // value provided server-side that may be used for related future
  // interactions with the server. |cb| is called upon completion with true if
  // the recovery method was successfully registered (or a registration attempt
  // returned that it was already registered), or false otherwise.
  // Note: If there are no keys available locally, no registration attempt is
  // performed and |cb| is called with false. However, it is possible that the
  // provided |public_key| is already registered server-side - so an already
  // registered |public_key| does not guarantee that |cb| is called with true.
  //
  // TODO(crbug.com/568736322): The behaviour on Android differs from the
  // described behaviour above in somewhat complex/hard-to-predict ways. In
  // particular, this method can silently create new encryption keys in certain
  // (probably unlikely) circumstances. This should be aligned across platforms.
  virtual void AddTrustedRecoveryMethod(const GaiaId& gaia_id,
                                        const std::vector<uint8_t>& public_key,
                                        int method_type_hint,
                                        base::OnceCallback<void(bool)> cb) = 0;

  // Asynchronously checks whether `account_info` is enrolled in the security
  // domain. `cb` is always invoked asynchronously with the enrollment state and
  // its `Staleness`: when `Staleness::kFresh`, the boolean is `true` if
  // enrolled or `false` if not enrolled (including pre-enrolled domains for
  // security domains that support pre-enrollment, such as `kChromeSync`); when
  // `Staleness::kStale`, the boolean is the last known cached value; when
  // `Staleness::kUnknown`, the status could not be determined (or is
  // unsupported on this platform) and the boolean is `false`. Unlike
  // `GetIsRecoverabilityDegraded()`, implementations may perform an uncached
  // network request, so callers are responsible for caching and throttling.
  virtual void IsEnrolled(const CoreAccountInfo& account_info,
                          base::OnceCallback<void(bool, Staleness)> cb) = 0;

  // Asynchronously checks whether `account_info` can be enrolled in
  // the security domain without user interaction (e.g., for kChromeSync,
  // whether the security domain is in the pre-enrolled state and a
  // pre-generated Gaia password public key is available on the server).
  // Resolves with `false` if the user is already enrolled.
  virtual void CanEnroll(const CoreAccountInfo& account_info,
                         base::OnceCallback<void(bool)> cb) = 0;

  // Asynchronously enrolls `account_info` into the security domain (e.g., for
  // kChromeSync, registers the user's Gaia password public key as a recovery
  // factor and rotates the shared key from the constant key to a newly
  // generated key). On success, `cb` is invoked with the new shared key and
  // new key version; on failure (or if the user was already enrolled), `cb` is
  // invoked with an empty vector and -1.
  virtual void Enroll(
      const CoreAccountInfo& account_info,
      base::OnceCallback<void(const std::vector<uint8_t>&, int)> cb) = 0;

  // Clears local data associated with `account_info` for this client's
  // security domain, preserving data for other security domains and shared
  // local recovery factor key material (such as physical device key pairs).
  // Doesn't remove `account_info` from storage.
  virtual void ClearLocalDataForAccount(
      const CoreAccountInfo& account_info) = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CLIENT_H_
