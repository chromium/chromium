// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_SERVICE_FACTORY_H_
#define CHROME_BROWSER_AGENTS_AGENT_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace content {
class BrowserContext;
}  // namespace content

namespace agents {

class AgentService;

// Factory for the profile-scoped AgentService. Returns nullptr when
// features::kAgents is disabled or for non-regular profiles.
class AgentServiceFactory : public ProfileKeyedServiceFactory {
 public:
  static AgentService* GetForProfile(Profile* profile);
  static AgentServiceFactory* GetInstance();

  AgentServiceFactory(const AgentServiceFactory&) = delete;
  AgentServiceFactory& operator=(const AgentServiceFactory&) = delete;

 private:
  friend base::NoDestructor<AgentServiceFactory>;

  AgentServiceFactory();
  ~AgentServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_SERVICE_FACTORY_H_
