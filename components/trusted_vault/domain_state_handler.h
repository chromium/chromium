// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_H_
#define COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_H_

#include <vector>

#include "base/functional/callback_forward.h"
#include "components/trusted_vault/trusted_vault_client.h"

struct CoreAccountInfo;

namespace trusted_vault {

enum class SecurityDomainId;
enum class TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA;
struct TrustedVaultKeyAndVersion;

// Interface for managing per-domain server-side state for a primary account
// (such as enrollment status, degraded recoverability status, and periodic
// refreshes).
// All operations on `DomainStateHandler` must be performed on the same
// sequence as `StandaloneTrustedVaultBackend`.
class DomainStateHandler {
 public:
  using IsEnrolledCallback =
      base::OnceCallback<void(bool is_enrolled,
                              TrustedVaultClient::Staleness staleness)>;
  using FetchKeysCallback = base::OnceCallback<void(
      const std::vector<TrustedVaultKeyAndVersion>& vault_keys)>;

  // Delegate notified of domain state changes and invoked to refresh stale
  // keys.
  class Delegate {
   public:
    Delegate() = default;
    Delegate(const Delegate&) = delete;
    Delegate& operator=(const Delegate&) = delete;
    virtual ~Delegate() = default;

    // Notifies the delegate that the degraded recoverability state for
    // `security_domain` has changed.
    virtual void OnDegradedRecoverabilityChanged(
        SecurityDomainId security_domain) = 0;

    // Fetches vault keys for `account_info` in `security_domain`, attempting
    // server-side recovery if local keys are absent or marked stale.
    virtual void FetchKeys(const CoreAccountInfo& account_info,
                           SecurityDomainId security_domain,
                           FetchKeysCallback callback) = 0;
  };

  DomainStateHandler() = default;
  DomainStateHandler(const DomainStateHandler&) = delete;
  DomainStateHandler& operator=(const DomainStateHandler&) = delete;
  virtual ~DomainStateHandler() = default;

  // Triggers an immediate refresh of the degraded recoverability state if
  // periodic refreshing is active.
  virtual void HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA reason) = 0;

  // Resets the cached degraded recoverability state (without modifying
  // persisted storage), stops periodic refreshes, cancels any in-flight
  // server request, resolves any pending `GetIsRecoverabilityDegraded()`
  // callback with `false`, re-evaluates or restarts pending `IsEnrolled()`
  // calls, and notifies the delegate if the degraded recoverability state was
  // previously known.
  virtual void Reset() = 0;

  // Asynchronously returns whether recoverability is currently degraded via
  // `cb`, and starts periodic refreshing if not already running. If the state
  // is not yet known, `cb` is invoked once the first server refresh completes.
  virtual void GetIsRecoverabilityDegraded(
      base::OnceCallback<void(bool)> cb) = 0;

  // Asynchronously checks whether the primary account is enrolled in the
  // security domain, invoking `cb` with the enrollment state and its
  // `Staleness`. Concurrent calls are supported.
  virtual void IsEnrolled(IsEnrolledCallback cb) = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_H_
