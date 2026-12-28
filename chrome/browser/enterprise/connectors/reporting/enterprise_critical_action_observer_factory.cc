// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer_factory.h"

#include <memory>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"

namespace enterprise_connectors {

namespace {

// The observer needs Critical Action History: without it there is no
// `CriticalActionService` to observe.
bool IsObserverEnabled() {
  return base::FeatureList::IsEnabled(kEnterpriseCriticalActionReporting) &&
         base::FeatureList::IsEnabled(
             critical_actions::features::kCriticalActionHistory);
}

}  // namespace

// static
EnterpriseCriticalActionObserverFactory*
EnterpriseCriticalActionObserverFactory::GetInstance() {
  static base::NoDestructor<EnterpriseCriticalActionObserverFactory> instance;
  return instance.get();
}

// static
EnterpriseCriticalActionObserver*
EnterpriseCriticalActionObserverFactory::GetForProfile(Profile* profile) {
  return static_cast<EnterpriseCriticalActionObserver*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

EnterpriseCriticalActionObserverFactory::
    EnterpriseCriticalActionObserverFactory()
    : ProfileKeyedServiceFactory(
          "EnterpriseCriticalActionObserver",
          // The same profiles as `CriticalActionFactory`.
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOriginalOnly)
              .WithGuest(ProfileSelection::kNone)
              .WithSystem(ProfileSelection::kNone)
              .Build()) {
  // The observer must shut down before the service it observes.
  DependsOn(critical_actions::CriticalActionFactory::GetInstance());
  // The observer looks up the agent task of an action in the actor service.
  DependsOn(actor::ActorKeyedServiceFactory::GetInstance());
}

EnterpriseCriticalActionObserverFactory::
    ~EnterpriseCriticalActionObserverFactory() = default;

std::unique_ptr<KeyedService>
EnterpriseCriticalActionObserverFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!IsObserverEnabled()) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
  // The observer is only useful with a `CriticalActionService` to observe, so
  // it is not created without one.
  critical_actions::CriticalActionService* critical_action_service =
      critical_actions::CriticalActionFactory::GetForProfile(profile);
  if (!critical_action_service) {
    return nullptr;
  }
  return std::make_unique<EnterpriseCriticalActionObserver>(
      profile, critical_action_service);
}

bool EnterpriseCriticalActionObserverFactory::
    ServiceIsCreatedWithBrowserContext() const {
  // Created with the profile, so that it observes from the first action.
  return IsObserverEnabled();
}

}  // namespace enterprise_connectors
