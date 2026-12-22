// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_IMPL_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/domain_state_handler.h"
#include "components/trusted_vault/trusted_vault_connection.h"

namespace trusted_vault_pb {
enum DegradedRecoverabilityValue : int;
}  // namespace trusted_vault_pb

namespace trusted_vault {

class DegradedRecoverabilityStorage;
class KeyStorage;
enum class SecurityDomainId;
enum class TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA;

// Default `DomainStateHandler` implementation. Fetches per-domain server-side
// state and schedules periodic refreshes of degraded recoverability based on
// the current state, heuristics, and last refresh time.
class DomainStateHandlerImpl : public DomainStateHandler {
 public:
  // Exposed for testing.
  static constexpr base::TimeDelta kLongDegradedRecoverabilityRefreshPeriod =
      base::Days(7);
  static constexpr base::TimeDelta kShortDegradedRecoverabilityRefreshPeriod =
      base::Hours(1);

  // `connection`, `delegate`, `degraded_recoverability_storage`, and
  // `key_storage` must not be null and must outlive this object.
  DomainStateHandlerImpl(
      TrustedVaultConnection* connection,
      Delegate* delegate,
      DegradedRecoverabilityStorage* degraded_recoverability_storage,
      KeyStorage* key_storage,
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain);
  DomainStateHandlerImpl(const DomainStateHandlerImpl&) = delete;
  DomainStateHandlerImpl& operator=(const DomainStateHandlerImpl&) = delete;
  ~DomainStateHandlerImpl() override;

  // DomainStateHandler implementation.
  void HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA reason)
      override;
  void Reset() override;
  void GetIsRecoverabilityDegraded(base::OnceCallback<void(bool)> cb) override;
  void IsEnrolled(IsEnrolledCallback cb) override;

 private:
  void UpdateCurrentRefreshPeriod();
  void Start();
  void Refresh();
  void OnSecurityDomainStateDownloaded(SecurityDomainState state);

  const raw_ref<TrustedVaultConnection> connection_;
  const raw_ref<Delegate> delegate_;
  const raw_ref<DegradedRecoverabilityStorage> degraded_recoverability_storage_;
  const raw_ref<KeyStorage> key_storage_;
  const CoreAccountInfo account_info_;
  const SecurityDomainId security_domain_;

  // A "timer" takes care of invoking Refresh() in the future, once after a
  // `current_refresh_period_` delay has elapsed.
  base::WallClockTimer next_refresh_timer_;
  base::TimeDelta current_refresh_period_;
  trusted_vault_pb::DegradedRecoverabilityValue degraded_recoverability_value_;
  // The last time Refresh has executed, it's initially null until the first
  // Refresh() execution.
  base::TimeTicks last_refresh_time_;
  std::unique_ptr<TrustedVaultConnection::Request>
      ongoing_get_domain_state_request_;

  // If GetIsRecoverabilityDegraded(callback) gets invoked before the first
  // recoverability request to the server, the callback gets deferred until the
  // request is completed.
  base::OnceCallback<void(bool)>
      pending_get_is_recoverability_degraded_callback_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_IMPL_H_
