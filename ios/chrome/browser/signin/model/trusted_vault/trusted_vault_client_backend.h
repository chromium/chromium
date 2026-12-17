// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SIGNIN_MODEL_TRUSTED_VAULT_TRUSTED_VAULT_CLIENT_BACKEND_H_
#define IOS_CHROME_BROWSER_SIGNIN_MODEL_TRUSTED_VAULT_TRUSTED_VAULT_CLIENT_BACKEND_H_

#import <UIKit/UIKit.h>

#import <cstdint>
#import <map>
#import <optional>
#import <vector>

#import "base/functional/callback_forward.h"
#import "base/ios/block_types.h"
#import "base/observer_list.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/trusted_vault/trusted_vault_client.h"
#import "components/trusted_vault/trusted_vault_server_constants.h"

namespace trusted_vault {
struct TrustedVaultKeyAndVersion;
}  // namespace trusted_vault

@protocol SystemIdentity;

// Abstract class to manage shared keys.
class TrustedVaultClientBackend : public KeyedService {
 public:
  // A public key.
  using PublicKey = std::vector<uint8_t>;

  // Represents the TrustedVaultClientBackend observers.
  using Observer = trusted_vault::TrustedVaultClient::Observer;

  // Types for the different callbacks.
  using KeysWithVersionsFetchedCallback = base::OnceCallback<void(
      const std::vector<trusted_vault::TrustedVaultKeyAndVersion>&)>;
  using CompletionBlock = void (^)(BOOL success, NSError* error);
  using GetPublicKeyCallback = base::OnceCallback<void(const PublicKey&)>;
  using GetIsEnrolledCallback = base::OnceCallback<void(std::optional<bool>)>;
  using CancelDialogCallback =
      base::OnceCallback<void(BOOL animated, ProceduralBlock cancel_done)>;
  using UpdateGPMPinCompletionCallback =
      base::OnceCallback<void(NSError* error)>;
  TrustedVaultClientBackend();

  TrustedVaultClientBackend(const TrustedVaultClientBackend&) = delete;
  TrustedVaultClientBackend& operator=(const TrustedVaultClientBackend&) =
      delete;

  ~TrustedVaultClientBackend() override;

  // Adds/removes observers.
  void AddObserver(Observer* observer,
                   trusted_vault::SecurityDomainId security_domain_id);
  void RemoveObserver(Observer* observer,
                      trusted_vault::SecurityDomainId security_domain_id);

  // Asynchronously fetches the shared keys and their versions for `identity`
  // and invokes `completion` with the fetched keys.
  virtual void FetchKeys(id<SystemIdentity> identity,
                         trusted_vault::SecurityDomainId security_domain_id,
                         KeysWithVersionsFetchedCallback completion) = 0;

  // Invoked when the result of FetchKeys() contains keys that are not
  // up-to-date. During the execution, before `callback` is invoked, the
  // behavior is unspecified if FetchKeys() is invoked, that is, FetchKeys()
  // may or may not treat existing keys as stale (only guaranteed upon
  // completion of MarkLocalKeysAsStale()).
  virtual void MarkLocalKeysAsStale(
      id<SystemIdentity> identity,
      trusted_vault::SecurityDomainId security_domain_id,
      base::OnceClosure completion) = 0;

  // Returns whether recoverability of the keys is degraded and user action is
  // required to add a new method.
  virtual void GetDegradedRecoverabilityStatus(
      id<SystemIdentity> identity,
      trusted_vault::SecurityDomainId security_domain_id,
      base::OnceCallback<void(bool)> completion) = 0;

  // Asynchronously checks whether `identity` has account-level enrollment in
  // `security_domain_id` (not whether this device is registered or has local
  // keys). `completion` is always invoked asynchronously with `true` if
  // enrolled, `false` if not enrolled (including pre-enrolled domains), or
  // `std::nullopt` if the enrollment status could not be determined. Calls may
  // trigger an uncached network request, so callers are responsible for caching
  // and throttling.
  // TODO(crbug.com/540854648): Make pure virtual once downstream subclasses
  // implement this method.
  virtual void GetIsEnrolled(id<SystemIdentity> identity,
                             trusted_vault::SecurityDomainId security_domain_id,
                             GetIsEnrolledCallback completion);

  // Presents the trusted vault key reauthentication UI for `identity` for the
  // purpose of extending the set of keys returned via FetchKeys(). Once the
  // reauth is done and the UI is dismissed, `completion` is called.
  // `completion` is not called if the reauthentication is canceled.
  virtual CancelDialogCallback Reauthentication(
      id<SystemIdentity> identity,
      trusted_vault::SecurityDomainId security_domain_id,
      trusted_vault::TrustedVaultUserActionTriggerForUMA trigger,
      UIViewController* presenting_view_controller,
      CompletionBlock completion) = 0;

  // Presents the trusted vault key reauthentication UI for `identity` for the
  // purpose of improving recoverability as returned via
  // GetDegradedRecoverabilityStatus(). Once the reauth is done and the UI is
  // dismissed, `completion` is called. `completion` is not called if the
  // reauthentication is canceled.
  virtual CancelDialogCallback FixDegradedRecoverability(
      id<SystemIdentity> identity,
      trusted_vault::SecurityDomainId security_domain_id,
      UIViewController* presenting_view_controller,
      CompletionBlock completion) = 0;

  // Clears local data belonging to `identity`, such as shared keys. This
  // excludes the physical client's key pair, which remains unchanged.
  virtual void ClearLocalData(
      id<SystemIdentity> identity,
      trusted_vault::SecurityDomainId security_domain_id,
      base::OnceCallback<void(bool)> completion) = 0;

  // Returns the member public key used to enroll the local device.
  virtual void GetPublicKeyForIdentity(id<SystemIdentity> identity,
                                       GetPublicKeyCallback callback) = 0;

  // Starts the flow to change a GPM Pin for `identity`. This should only be
  // used for hw_protected (passkeys) `security_domain_id` until further notice.
  // The UI will be presented by the `navigationController` with a
  // `brandedNavigationItemTitleView` on top. Once the flow is done,
  // `completion` is called (unless the flow is cancelled).
  virtual void UpdateGPMPinForAccount(
      id<SystemIdentity> identity,
      trusted_vault::SecurityDomainId security_domain_id,
      UINavigationController* navigationController,
      UIView* brandedNavigationItemTitleView,
      UpdateGPMPinCompletionCallback completion) = 0;

 protected:
  // Functions to notify observers.
  void NotifyKeysChanged(
      trusted_vault::SecurityDomainId security_domain_id,
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA>
          trigger);

  void NotifyRecoverabilityChanged(
      trusted_vault::SecurityDomainId security_domain_id);

 private:
  // List of observers per security domain path.
  // TODO(crbug.com/484371187): Investigate if reentrancy can be removed.
  std::map<trusted_vault::SecurityDomainId,
           base::ObserverList<
               Observer,
               false,
               base::ObserverListReentrancyPolicy::kAllowReentrancyUntriaged>>
      observer_lists_per_security_domain_id_;
};

#endif  // IOS_CHROME_BROWSER_SIGNIN_MODEL_TRUSTED_VAULT_TRUSTED_VAULT_CLIENT_BACKEND_H_
