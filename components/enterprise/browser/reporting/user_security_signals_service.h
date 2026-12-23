// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_BROWSER_REPORTING_USER_SECURITY_SIGNALS_SERVICE_H_
#define COMPONENTS_ENTERPRISE_BROWSER_REPORTING_USER_SECURITY_SIGNALS_SERVICE_H_

#include <cstdint>

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/wall_clock_timer.h"
#include "components/enterprise/browser/reporting/security_signals_service.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"

namespace policy {
class PolicyMap;
}  // namespace policy

class PrefService;

namespace enterprise_reporting {

// Service in charge of the scheduling, and triggering, generation and upload of
// user security signals reports.
class UserSecuritySignalsService : public SecuritySignalsService,
                                   public network::mojom::CookieChangeListener,
                                   public policy::PolicyService::Observer {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Invoked when `trigger` happens, and will only be invoked if the current
    // policy values dictate that this trigger is meaningful.
    virtual void OnReportEventTriggered(SecurityReportTrigger trigger) = 0;

    // Returns the CookieManager for the current context.
    virtual network::mojom::CookieManager* GetCookieManager() = 0;
  };

  UserSecuritySignalsService(PrefService* profile_prefs,
                             Delegate* delegate,
                             policy::PolicyService* policy_service,
                             bool is_isolated_profile = false);
  ~UserSecuritySignalsService() override;

  UserSecuritySignalsService(const UserSecuritySignalsService&) = delete;
  UserSecuritySignalsService& operator=(const UserSecuritySignalsService&) =
      delete;

  // Returns the time delta representing the cadence at which security reports
  // will be triggered.
  static base::TimeDelta GetSecurityUploadCadence();

  // Returns a monotonically increasing count of Gaia sign-in cookie insertions
  // observed by this service.
  uint64_t cookie_change_generation() const {
    return cookie_change_generation_;
  }

  // SecuritySignalsService:
  void Start() override;
  bool IsSecuritySignalsReportingEnabled() override;
  bool ShouldUseCookies() override;
  void OnReportUploaded() override;

  // mojom::CookieChangeListener:
  void OnCookieChange(const net::CookieChangeInfo& change) override;

  // policy::PolicyService::Observer
  void OnPolicyUpdated(const policy::PolicyNamespace& ns,
                       const policy::PolicyMap& previous,
                       const policy::PolicyMap& current) override;

 private:
  friend class UserSecuritySignalsServiceTest;
  FRIEND_TEST_ALL_PREFIXES(UserSecuritySignalsServiceTest, ObserverSafety);

  // Initializes the listener watching cookie changes.
  void InitCookieListener();

  // Called when the cookie listener receiver receives a connection error.
  void OnCookieListenerConnectionError();

  // Called when the state value of the policy changes. This will affect whether
  // the timed reporting loop is running or not.
  void OnStatePolicyValueChanged(bool is_initialization);

  // Called when the authentication policy value changes.
  void OnCookiePolicyValueChanged();

  // Will notify observers that a report needs to be generated and uploaded due
  // to `trigger`.
  void TriggerReport(SecurityReportTrigger trigger);

  // Notifies `delegate_` that a report needs to be generated and uploaded due
  // to `trigger`.
  void NotifyReportEventTriggered(SecurityReportTrigger trigger);

  // Start the observation of the policy service.
  void StartPolicyObservation();

  // Stop the observation of the policy service.
  void StopPolicyObservation();

  const raw_ptr<PrefService> profile_prefs_;
  const raw_ptr<Delegate> delegate_;
  const raw_ptr<policy::PolicyService> policy_service_;
  PrefChangeRegistrar pref_change_registrar_;
  base::WallClockTimer timer_;
  bool initialized_{false};
  bool is_observing_policy_service_{false};
  bool can_upload_signals_{true};
  uint64_t cookie_change_generation_{0};

  // Connection to the CookieManager that signals when the GAIA cookies change.
  mojo::Receiver<network::mojom::CookieChangeListener>
      cookie_listener_receiver_{this};

  base::WeakPtrFactory<UserSecuritySignalsService> weak_factory_{this};
};

}  // namespace enterprise_reporting

#endif  // COMPONENTS_ENTERPRISE_BROWSER_REPORTING_USER_SECURITY_SIGNALS_SERVICE_H_
