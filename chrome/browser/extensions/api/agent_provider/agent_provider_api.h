// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_PROVIDER_AGENT_PROVIDER_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_PROVIDER_AGENT_PROVIDER_API_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agent_provider/agent_provider_service.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"
#include "extensions/common/extension_id.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {

// Dispatches `chrome.agentProvider` events for `agent_provider_service`.
class AgentProviderAPI : public KeyedService,
                         public agent_provider::AgentProviderService::Observer {
 public:
  AgentProviderAPI(
      content::BrowserContext* context,
      agent_provider::AgentProviderService& agent_provider_service);
  AgentProviderAPI(const AgentProviderAPI&) = delete;
  AgentProviderAPI& operator=(const AgentProviderAPI&) = delete;
  ~AgentProviderAPI() override;

  // KeyedService:
  void Shutdown() override;

  // agent_provider::AgentProviderService::Observer:
  void OnMessageDispatched(
      const ExtensionId& extension_id,
      const agent_provider::DispatchedMessage& message) override;

 private:
  const raw_ptr<content::BrowserContext> browser_context_;
  base::ScopedObservation<agent_provider::AgentProviderService,
                          agent_provider::AgentProviderService::Observer>
      service_observation_{this};
};

// Creates an `AgentProviderAPI` for each profile that has an
// `agent_provider::AgentProviderService` so events are observed from startup.
class AgentProviderAPIFactory : public ProfileKeyedServiceFactory {
 public:
  static AgentProviderAPIFactory* GetInstance();

  AgentProviderAPIFactory(const AgentProviderAPIFactory&) = delete;
  AgentProviderAPIFactory& operator=(const AgentProviderAPIFactory&) = delete;

 private:
  friend base::NoDestructor<AgentProviderAPIFactory>;

  AgentProviderAPIFactory();
  ~AgentProviderAPIFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
  bool ServiceIsNULLWhileTesting() const override;
};

// Implements `chrome.agentProvider.updateTask()`.
class AgentProviderUpdateTaskFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agentProvider.updateTask",
                             AGENTPROVIDER_UPDATETASK)
  AgentProviderUpdateTaskFunction();
  AgentProviderUpdateTaskFunction(const AgentProviderUpdateTaskFunction&) =
      delete;
  AgentProviderUpdateTaskFunction& operator=(
      const AgentProviderUpdateTaskFunction&) = delete;

 private:
  ~AgentProviderUpdateTaskFunction() override;
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_PROVIDER_AGENT_PROVIDER_API_H_
