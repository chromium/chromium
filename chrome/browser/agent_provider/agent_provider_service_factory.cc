// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agent_provider/agent_provider_service_factory.h"

#include "base/feature_list.h"
#include "chrome/browser/agent_provider/agent_provider_service.h"
#include "chrome/browser/profiles/profile.h"
#include "extensions/browser/extension_registry_factory.h"
#include "extensions/common/extension_features.h"

namespace agent_provider {

// static
AgentProviderService* AgentProviderServiceFactory::GetForProfile(
    Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  return static_cast<AgentProviderService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
AgentProviderServiceFactory* AgentProviderServiceFactory::GetInstance() {
  static base::NoDestructor<AgentProviderServiceFactory> instance;
  return instance.get();
}

AgentProviderServiceFactory::AgentProviderServiceFactory()
    : ProfileKeyedServiceFactory("AgentProviderService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(extensions::ExtensionRegistryFactory::GetInstance());
}

AgentProviderServiceFactory::~AgentProviderServiceFactory() = default;

std::unique_ptr<KeyedService>
AgentProviderServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(extensions_features::kApiAgentProvider)) {
    return nullptr;
  }
  return std::make_unique<AgentProviderService>(
      Profile::FromBrowserContext(context));
}

}  // namespace agent_provider
