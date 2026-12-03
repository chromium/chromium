// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service_factory.h"

#include "base/feature_list.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/filler_agents.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"

namespace agents {

// static
AgentService* AgentServiceFactory::GetForProfile(Profile* profile) {
  return static_cast<AgentService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
AgentServiceFactory* AgentServiceFactory::GetInstance() {
  static base::NoDestructor<AgentServiceFactory> instance;
  return instance.get();
}

AgentServiceFactory::AgentServiceFactory()
    : ProfileKeyedServiceFactory("AgentService",
                                 ProfileSelections::BuildForRegularProfile()) {}

AgentServiceFactory::~AgentServiceFactory() = default;

std::unique_ptr<KeyedService>
AgentServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(features::kAgents)) {
    return nullptr;
  }
  auto service = std::make_unique<AgentService>();
  // TODO(andreaorru): Temporary. Remove once agents come from extensions.
  service->SetAgents(CreateFillerAgents());
  return service;
}

}  // namespace agents
