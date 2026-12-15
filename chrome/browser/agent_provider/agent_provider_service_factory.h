// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENT_PROVIDER_AGENT_PROVIDER_SERVICE_FACTORY_H_
#define CHROME_BROWSER_AGENT_PROVIDER_AGENT_PROVIDER_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace content {
class BrowserContext;
}  // namespace content

namespace agent_provider {

class AgentProviderService;

// Owns all `AgentProviderService` instances and associates them with regular
// profiles when `extensions_features::kApiAgentProvider` is enabled.
class AgentProviderServiceFactory : public ProfileKeyedServiceFactory {
 public:
  static AgentProviderService* GetForProfile(Profile* profile);
  static AgentProviderServiceFactory* GetInstance();

  AgentProviderServiceFactory(const AgentProviderServiceFactory&) = delete;
  AgentProviderServiceFactory& operator=(const AgentProviderServiceFactory&) =
      delete;

 private:
  friend base::NoDestructor<AgentProviderServiceFactory>;

  AgentProviderServiceFactory();
  ~AgentProviderServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

}  // namespace agent_provider

#endif  // CHROME_BROWSER_AGENT_PROVIDER_AGENT_PROVIDER_SERVICE_FACTORY_H_
