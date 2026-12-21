// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/browser_actuator_log_service_factory.h"

#include <memory>
#include <string>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/browser_actuator/internal/logging/browser_actuator_log_service_impl.h"
#include "components/browser_actuator/internal/logging/record_logs_client.h"
#include "components/browser_actuator/public/browser_actuator_log_service.h"
#include "components/browser_actuator/public/features.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_context.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace browser_actuator {

// static
BrowserActuatorLogService* BrowserActuatorLogServiceFactory::GetForProfile(
    Profile* profile) {
  CHECK(profile);
  return static_cast<BrowserActuatorLogService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
BrowserActuatorLogServiceFactory*
BrowserActuatorLogServiceFactory::GetInstance() {
  static base::NoDestructor<BrowserActuatorLogServiceFactory> instance;
  return instance.get();
}

// static
bool BrowserActuatorLogServiceFactory::IsMetricsReportingEnabled() {
  return ChromeMetricsServiceAccessor::IsMetricsAndCrashReportingEnabled();
}

BrowserActuatorLogServiceFactory::BrowserActuatorLogServiceFactory()
    : ProfileKeyedServiceFactory("BrowserActuatorLogService",
                                 ProfileSelections::BuildForRegularProfile()) {
  // Keep this the only dependency. See the class comment.
  DependsOn(IdentityManagerFactory::GetInstance());
}

BrowserActuatorLogServiceFactory::~BrowserActuatorLogServiceFactory() = default;

std::unique_ptr<KeyedService>
BrowserActuatorLogServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(kBrowserActuator) ||
      !base::FeatureList::IsEnabled(kBrowserActuatorFlowLogging)) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(context);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  // `RecordLogsClient` requires an `IdentityManager`.
  if (!identity_manager) {
    return nullptr;
  }

  return std::make_unique<BrowserActuatorLogServiceImpl>(
      std::make_unique<RecordLogsClient>(
          context->GetURLLoaderFactory(), identity_manager,
          GetRecordLogsEndpoint(), GetFlowLoggingTrafficAnnotation()),
      std::string(version_info::GetVersionNumber()), identity_manager,
      base::BindRepeating(
          &BrowserActuatorLogServiceFactory::IsMetricsReportingEnabled));
}

}  // namespace browser_actuator
