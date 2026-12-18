// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_BROWSER_ACTUATOR_LOG_SERVICE_FACTORY_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_BROWSER_ACTUATOR_LOG_SERVICE_FACTORY_H_

#include <memory>

#include "chrome/browser/profiles/profile_keyed_service_factory.h"

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace content {
class BrowserContext;
}  // namespace content

class Profile;

namespace browser_actuator {

class BrowserActuatorLogService;

// Creates the per-profile `BrowserActuatorLogService`.
//
// Depends only on `IdentityManagerFactory`. Do not add a dependency on
// `ActorKeyedServiceFactory` or other callers that record flows during
// shutdown. Callers that use this service during `Shutdown()` call
// `DependsOn(BrowserActuatorLogServiceFactory::GetInstance())` so the log
// service shuts down after them.
class BrowserActuatorLogServiceFactory : public ProfileKeyedServiceFactory {
 public:
  // Returns null if `kBrowserActuator` or `kBrowserActuatorFlowLogging` is
  // disabled, if `profile` is not a regular profile (for example
  // OffTheRecord, Guest or System), or if `profile` has no `IdentityManager`.
  static BrowserActuatorLogService* GetForProfile(Profile* profile);

  static BrowserActuatorLogServiceFactory* GetInstance();

  BrowserActuatorLogServiceFactory(const BrowserActuatorLogServiceFactory&) =
      delete;
  BrowserActuatorLogServiceFactory& operator=(
      const BrowserActuatorLogServiceFactory&) = delete;

 private:
  friend base::NoDestructor<BrowserActuatorLogServiceFactory>;

  static bool IsMetricsReportingEnabled();

  BrowserActuatorLogServiceFactory();
  ~BrowserActuatorLogServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_BROWSER_ACTUATOR_LOG_SERVICE_FACTORY_H_
