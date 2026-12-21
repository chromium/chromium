// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_ACTUATOR_PUBLIC_BROWSER_ACTUATOR_LOG_SERVICE_H_
#define COMPONENTS_BROWSER_ACTUATOR_PUBLIC_BROWSER_ACTUATOR_LOG_SERVICE_H_

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/keyed_service/core/keyed_service.h"

namespace browser_actuator {

// Profile-keyed service that uploads browser actuation flow logs on a
// best-effort basis. Use on the UI sequence only.
//
// This service does not depend on stream_transport or the actor service.
// Calling factories such as `ActorKeyedServiceFactory` can then call
// `DependsOn(BrowserActuatorLogServiceFactory::GetInstance())` without a
// dependency cycle, so this service shuts down after them and still accepts
// flows recorded during their `Shutdown()`.
class BrowserActuatorLogService : public KeyedService {
 public:
  ~BrowserActuatorLogService() override;

  BrowserActuatorLogService(const BrowserActuatorLogService&) = delete;
  BrowserActuatorLogService& operator=(const BrowserActuatorLogService&) =
      delete;

  // Uploads `flows` for the transport session `session_id` when metrics
  // reporting is enabled. The service sets `request_id` and `chrome_version`.
  // Ignores calls when metrics reporting is disabled, or with an empty
  // `session_id` or empty `flows`.
  virtual void RecordFlows(std::string_view session_id,
                           std::optional<int32_t> task_id,
                           BrowserActuatorClient client,
                           std::vector<BrowserActuatorFlow> flows) = 0;

 protected:
  BrowserActuatorLogService();
};

}  // namespace browser_actuator

#endif  // COMPONENTS_BROWSER_ACTUATOR_PUBLIC_BROWSER_ACTUATOR_LOG_SERVICE_H_
