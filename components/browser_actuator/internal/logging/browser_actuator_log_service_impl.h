// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_ACTUATOR_INTERNAL_LOGGING_BROWSER_ACTUATOR_LOG_SERVICE_IMPL_H_
#define COMPONENTS_BROWSER_ACTUATOR_INTERNAL_LOGGING_BROWSER_ACTUATOR_LOG_SERVICE_IMPL_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "components/browser_actuator/public/browser_actuator_log_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"

namespace signin {
class PrimaryAccountChangeEvent;
}  // namespace signin

namespace browser_actuator {

class RecordLogsClient;

// Builds a `RecordLogsRequest` for each `RecordFlows()` call and passes it to
// the `RecordLogsClient` when metrics reporting is enabled. Drops uploads when
// `is_metrics_reporting_enabled` returns false. Cancels pending uploads on
// shutdown, when the `IdentityManager` shuts down, and when the primary account
// is cleared (including before an account switch), so that logs are never sent
// with the credentials of another account.
class BrowserActuatorLogServiceImpl final
    : public BrowserActuatorLogService,
      public signin::IdentityManager::Observer {
 public:
  using MetricsReportingEnabledCallback = base::RepeatingCallback<bool()>;

  // `client`, `identity_manager`, and `is_metrics_reporting_enabled` must not
  // be null, and `identity_manager` must outlive this service (matching the
  // lifetime requirement of `RecordLogsClient`). `chrome_version` is omitted
  // from requests when empty.
  BrowserActuatorLogServiceImpl(
      std::unique_ptr<RecordLogsClient> client,
      std::string chrome_version,
      signin::IdentityManager* identity_manager,
      MetricsReportingEnabledCallback is_metrics_reporting_enabled);
  ~BrowserActuatorLogServiceImpl() override;

  BrowserActuatorLogServiceImpl(const BrowserActuatorLogServiceImpl&) = delete;
  BrowserActuatorLogServiceImpl& operator=(
      const BrowserActuatorLogServiceImpl&) = delete;

  // KeyedService:
  void Shutdown() override;

  // BrowserActuatorLogService:
  void RecordFlows(std::string_view session_id,
                   std::optional<int32_t> task_id,
                   BrowserActuatorClient client,
                   std::vector<BrowserActuatorFlow> flows) override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

 private:
  // Stops observing account changes, cancels pending uploads and destroys the
  // client. Later calls are dropped. Safe to call more than once.
  void ShutdownInternal();

  SEQUENCE_CHECKER(sequence_checker_);

  // Null after shutdown.
  std::unique_ptr<RecordLogsClient> client_
      GUARDED_BY_CONTEXT(sequence_checker_);

  const std::string chrome_version_;
  const MetricsReportingEnabledCallback is_metrics_reporting_enabled_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_ GUARDED_BY_CONTEXT(sequence_checker_){this};
};

}  // namespace browser_actuator

#endif  // COMPONENTS_BROWSER_ACTUATOR_INTERNAL_LOGGING_BROWSER_ACTUATOR_LOG_SERVICE_IMPL_H_
