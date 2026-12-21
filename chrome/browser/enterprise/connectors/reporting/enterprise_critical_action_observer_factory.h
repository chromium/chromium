// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_ENTERPRISE_CRITICAL_ACTION_OBSERVER_FACTORY_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_ENTERPRISE_CRITICAL_ACTION_OBSERVER_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace enterprise_connectors {

class EnterpriseCriticalActionObserver;

// Creates an `EnterpriseCriticalActionObserver` for each regular profile while
// `kEnterpriseCriticalActionReporting` and `kCriticalActionHistory` are
// enabled.
class EnterpriseCriticalActionObserverFactory
    : public ProfileKeyedServiceFactory {
 public:
  static EnterpriseCriticalActionObserverFactory* GetInstance();

  // Returns the `EnterpriseCriticalActionObserver` of `profile`. Returns
  // `nullptr` if `kEnterpriseCriticalActionReporting` or
  // `kCriticalActionHistory` is disabled, or `profile` is not a regular
  // profile.
  static EnterpriseCriticalActionObserver* GetForProfile(Profile* profile);

  EnterpriseCriticalActionObserverFactory(
      const EnterpriseCriticalActionObserverFactory&) = delete;
  EnterpriseCriticalActionObserverFactory& operator=(
      const EnterpriseCriticalActionObserverFactory&) = delete;

 private:
  friend base::NoDestructor<EnterpriseCriticalActionObserverFactory>;

  EnterpriseCriticalActionObserverFactory();
  ~EnterpriseCriticalActionObserverFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_ENTERPRISE_CRITICAL_ACTION_OBSERVER_FACTORY_H_
