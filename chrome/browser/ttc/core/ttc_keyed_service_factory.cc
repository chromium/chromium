// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/ttc_keyed_service_factory.h"

#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/buildflags.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "extensions/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/agent_provider/agent_provider_service_factory.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model_factory.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
#include "chrome/browser/ttc/debug/ttc_debug_tools_service_factory.h"
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/glic/public/glic_enabling.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace ttc {

// static
TtcKeyedService* TtcKeyedServiceFactory::GetTtcKeyedService(
    content::BrowserContext* context) {
  return static_cast<TtcKeyedService*>(
      GetInstance()->GetServiceForBrowserContext(context, /*create=*/true));
}

// static
TtcKeyedServiceFactory* TtcKeyedServiceFactory::GetInstance() {
  static base::NoDestructor<TtcKeyedServiceFactory> instance{
      base::PassKey<TtcKeyedServiceFactory>()};
  return instance.get();
}

TtcKeyedServiceFactory::TtcKeyedServiceFactory(
    base::PassKey<TtcKeyedServiceFactory> pass_key)
    : ProfileKeyedServiceFactory("TtcKeyedService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(OptimizationGuideKeyedServiceFactory::GetInstance());
  DependsOn(actor::ActorKeyedServiceFactory::GetInstance());
#if !BUILDFLAG(IS_ANDROID)
  // Sessions pin TTC's toolbar button.
  DependsOn(PinnedToolbarActionsModelFactory::GetInstance());
#endif  // !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  // The debug tools must outlive this service, whose sessions report to them.
  DependsOn(TtcDebugToolsServiceFactory::GetInstance());
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
#if BUILDFLAG(ENABLE_EXTENSIONS)
  // ToolController dispatches delegated tasks through AgentProviderService.
  DependsOn(agent_provider::AgentProviderServiceFactory::GetInstance());
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)
}

TtcKeyedServiceFactory::~TtcKeyedServiceFactory() = default;

bool TtcKeyedServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

std::unique_ptr<KeyedService>
TtcKeyedServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(kTtc)) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
#if BUILDFLAG(IS_CHROMEOS)
  // TTC shares Glic's ChromeOS session and device eligibility.
  if (!glic::GlicEnabling::IsChromeOSProfileEligible(profile) ||
      !glic::GlicEnabling::IsSystemRequirementMet()) {
    return nullptr;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  // TTC's tool calls run in actor tasks, so TTC isn't supported without the
  // actor service (e.g. if features::kGlicActor is disabled).
  if (!actor::ActorKeyedServiceFactory::GetActorKeyedService(context)) {
    return nullptr;
  }
  return std::make_unique<TtcKeyedService>(profile);
}

}  // namespace ttc
