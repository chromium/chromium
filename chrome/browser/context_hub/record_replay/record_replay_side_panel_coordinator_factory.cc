// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator_factory.h"

#include <memory>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"

namespace context_hub {

// static
RecordReplaySidePanelCoordinator*
RecordReplaySidePanelCoordinatorFactory::GetForProfile(Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  return static_cast<RecordReplaySidePanelCoordinator*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
RecordReplaySidePanelCoordinator*
RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(
    Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  return static_cast<RecordReplaySidePanelCoordinator*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/false));
}

// static
RecordReplaySidePanelCoordinatorFactory*
RecordReplaySidePanelCoordinatorFactory::GetInstance() {
  static base::NoDestructor<RecordReplaySidePanelCoordinatorFactory> instance;
  return instance.get();
}

RecordReplaySidePanelCoordinatorFactory::
    RecordReplaySidePanelCoordinatorFactory()
    : ProfileKeyedServiceFactory("RecordReplaySidePanelCoordinator",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(SkillRecordingServiceFactory::GetInstance());
  DependsOn(BrowserManagerServiceFactory::GetInstance());
}

RecordReplaySidePanelCoordinatorFactory::
    ~RecordReplaySidePanelCoordinatorFactory() = default;

std::unique_ptr<KeyedService>
RecordReplaySidePanelCoordinatorFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(
          browser::context_hub::mojom::kRecordReplay)) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
  SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(profile);
  if (!service) {
    return nullptr;
  }
  return std::make_unique<RecordReplaySidePanelCoordinator>(profile, service);
}

bool RecordReplaySidePanelCoordinatorFactory::
    ServiceIsCreatedWithBrowserContext() const {
  return true;
}

}  // namespace context_hub
