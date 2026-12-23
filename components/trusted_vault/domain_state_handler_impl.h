// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_IMPL_H_

#include <memory>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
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
struct TrustedVaultKeyAndVersion;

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
  // Coordinates an in-flight `DownloadSecurityDomainState()` request shared
  // across periodic recoverability refreshes, `GetIsRecoverabilityDegraded()`,
  // and `IsEnrolled()` callers. `request` may be reset and restarted on
  // recoverability hints while keeping pending callbacks queued for the new
  // response.
  struct OngoingDomainStateRequest {
    OngoingDomainStateRequest();
    OngoingDomainStateRequest(const OngoingDomainStateRequest&) = delete;
    OngoingDomainStateRequest& operator=(const OngoingDomainStateRequest&) =
        delete;
    ~OngoingDomainStateRequest();

    std::unique_ptr<TrustedVaultConnection::Request> request;
    std::vector<base::OnceCallback<void(bool)>>
        is_recoverability_degraded_callbacks;
    std::vector<IsEnrolledCallback> is_enrolled_callbacks;
  };

  void UpdateCurrentRefreshPeriod();
  void Refresh();
  // Resolves pending `IsEnrolled()` callbacks waiting on
  // `Delegate::FetchKeys()` if local keys are now fresh, or falls back to
  // `Refresh()` otherwise.
  void OnKeysFetchedForIsEnrolled(
      const std::vector<TrustedVaultKeyAndVersion>& vault_keys);
  void OnSecurityDomainStateDownloaded(SecurityDomainState state);
  // Maps `enrollment_status` (with local-key fallback on `kError`) and posts
  // the result to `callbacks`.
  void ResolveIsEnrolledCallbacks(
      TrustedVaultEnrollmentStatus enrollment_status,
      std::vector<IsEnrolledCallback> callbacks);

  const raw_ref<TrustedVaultConnection> connection_;
  const raw_ref<Delegate> delegate_;
  const raw_ref<DegradedRecoverabilityStorage> degraded_recoverability_storage_;
  const raw_ref<KeyStorage> key_storage_;
  const CoreAccountInfo account_info_;
  const SecurityDomainId security_domain_;

  // A timer that triggers periodic domain state refreshes once after a
  // `current_refresh_period_` delay has elapsed.
  base::WallClockTimer next_refresh_timer_;
  bool is_periodic_refresh_started_ = false;
  base::TimeDelta current_refresh_period_;
  trusted_vault_pb::DegradedRecoverabilityValue degraded_recoverability_value_;
  // The last time domain state was downloaded; null until the first download
  // completes (or loaded from persisted storage).
  base::TimeTicks last_refresh_time_;
  OngoingDomainStateRequest ongoing_domain_state_request_;

  // Pending `IsEnrolled()` callbacks waiting for an in-flight
  // `Delegate::FetchKeys()` call to refresh stale local keys.
  std::vector<IsEnrolledCallback> pending_is_enrolled_after_fetch_keys_;

  base::WeakPtrFactory<DomainStateHandlerImpl> weak_ptr_factory_{this};
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_DOMAIN_STATE_HANDLER_IMPL_H_
