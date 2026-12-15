// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_keyed_service_factory.h"

#include <memory>

#include "base/types/pass_key.h"
#include "chrome/browser/actor/task_ui/buildflags.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/browser_actuator/browser_actuator_log_service_factory.h"
#include "chrome/browser/origin_gating/origin_gating_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "chrome/browser/sync/tab_context_sync_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "content/public/browser/browser_context.h"

#if BUILDFLAG(ENABLE_ACTOR_TASK_UI_FAKE_SCENARIO)
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "chrome/browser/actor/task_ui/test/fake_scripted_actor_task_ui_model.h"  // nogncheck
#endif

namespace actor {

// static
ActorKeyedService* ActorKeyedServiceFactory::GetActorKeyedService(
    content::BrowserContext* browser_context) {
  return static_cast<ActorKeyedService*>(
      GetInstance()->GetServiceForBrowserContext(browser_context,
                                                 /*create=*/true));
}

// static
ActorKeyedServiceFactory* ActorKeyedServiceFactory::GetInstance() {
  static base::NoDestructor<ActorKeyedServiceFactory> factory{
      base::PassKey<ActorKeyedServiceFactory>()};
  return factory.get();
}

ActorKeyedServiceFactory::ActorKeyedServiceFactory(
    base::PassKey<ActorKeyedServiceFactory>)
    : ProfileKeyedServiceFactory("ActorKeyedService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(AffiliationServiceFactory::GetInstance());
  DependsOn(browser_actuator::BrowserActuatorLogServiceFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(origin_gating::OriginGatingServiceFactory::GetInstance());
  DependsOn(stream_transport::TransportServiceFactory::GetInstance());
  DependsOn(TabContextSyncServiceFactory::GetInstance());
}

ActorKeyedServiceFactory::~ActorKeyedServiceFactory() = default;

bool ActorKeyedServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

std::unique_ptr<KeyedService>
ActorKeyedServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(features::kGlicActor)) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
  auto service = std::make_unique<ActorKeyedService>(profile);

#if BUILDFLAG(ENABLE_ACTOR_TASK_UI_FAKE_SCENARIO)
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(kActorTaskUiFakeScenarioSwitch)) {
    const std::string scenario_name =
        command_line->GetSwitchValueASCII(kActorTaskUiFakeScenarioSwitch);
    std::optional<FakeScriptedActorTaskUiModel::Scenario> scenario =
        FakeScriptedActorTaskUiModel::GetScenario(scenario_name);
    if (scenario.has_value()) {
      service->SetActorTaskUiModel(
          base::PassKey<ActorKeyedServiceFactory>(),
          std::make_unique<FakeScriptedActorTaskUiModel>(
              std::move(*scenario),
              FakeScriptedActorTaskUiModel::StartMode::kOnFirstObserver));
    } else {
      LOG(ERROR) << "Unknown --" << kActorTaskUiFakeScenarioSwitch
                 << " value: '" << scenario_name << "'. Valid scenarios: "
                 << base::JoinString(
                        FakeScriptedActorTaskUiModel::GetScenarioNames(), ", ");
    }
  }
#endif

  return service;
}

}  // namespace actor
