// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_H_
#define COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_H_

#include "base/functional/callback_forward.h"

namespace trusted_vault {

enum class SecurityDomainId;
enum class TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA;

// Interface for managing per-domain server-side state for a primary account
// (such as degraded recoverability status and periodic refreshes).
// All operations on `DomainStateHandler` must be performed on the same
// sequence as `StandaloneTrustedVaultBackend`.
class DomainStateHandler {
 public:
  // Delegate notified of domain state changes.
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
  // request, resolves any pending `GetIsRecoverabilityDegraded()` callback with
  // `false`, and notifies the delegate if the state was previously known.
  virtual void Reset() = 0;

  // Returns whether recoverability is currently degraded via `cb`, and starts
  // periodic refreshing if not already running. If the state is not yet known,
  // `cb` is invoked once the first server refresh completes.
  virtual void GetIsRecoverabilityDegraded(
      base::OnceCallback<void(bool)> cb) = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_H_
