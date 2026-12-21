// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/initial_webui/initial_webui_profile_service_factory.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/initial_webui/initial_webui_profile_service.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui_browser/webui_browser.h"

// static
InitialWebUIProfileService* InitialWebUIProfileServiceFactory::GetForProfile(
    Profile* profile) {
  InitialWebUIProfileServiceFactory* factory = GetInstance();
  auto* service = static_cast<InitialWebUIProfileService*>(
      factory->GetServiceForBrowserContext(profile, true));
  // With single-profile prerendering, the first profile that gets a service
  // claims the slot, so later profiles get null.
  if (service &&
      InitialWebUIProfileService::IsSingleProfilePrerenderingEnabled()) {
    factory->has_single_profile_service_ = true;
  }
  return service;
}

// static
InitialWebUIProfileServiceFactory*
InitialWebUIProfileServiceFactory::GetInstance() {
  static base::NoDestructor<InitialWebUIProfileServiceFactory> instance;
  return instance.get();
}

InitialWebUIProfileServiceFactory::InitialWebUIProfileServiceFactory()
    : ProfileKeyedServiceFactory(
          "InitialWebUIProfileService",
          ProfileSelections::Builder()
              // Prewarm only for regular profiles, not incognito.
              .WithRegular(ProfileSelection::kOriginalOnly)
              .WithGuest(ProfileSelection::kNone)
              .Build()) {
  DependsOn(ThemeServiceFactory::GetInstance());
  // For the refill, which watches the profile's browser windows.
  DependsOn(BrowserManagerServiceFactory::GetInstance());
}

InitialWebUIProfileServiceFactory::~InitialWebUIProfileServiceFactory() =
    default;

std::unique_ptr<KeyedService>
InitialWebUIProfileServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  // When WebUI browser is enabled, the toolbar is part of the browser WebUI
  // rather than its own frame, so profile-level toolbar prewarming is not
  // needed.
  if (webui_browser::IsWebUIBrowserEnabled()) {
    return nullptr;
  }

  // The service prewarms the toolbar WebContents in each regular profile when
  // the profile is initialized. If ShouldUseTopChromeWebUIProfile(), the
  // toolbar WebContents is created in TopChromeWebUIProfile instead, so the
  // service isn't needed unless it prerenders per-profile spares. With
  // IsUnboundPrerenderingEnabled(), one process-wide unbound spare serves every
  // window instead of per-profile spares. It is still needed with
  // kTopChromeWebUISharedRenderer in --single-process mode, where the toolbar
  // stays in the user profile.
  //
  // A prerendering service creates each spare in TopChromeWebUIProfile with
  // this profile set as its user profile before navigation, and only windows
  // of this profile adopt it. No WebContents is created when the profile is
  // initialized: its first spare is built after its first window opens, or with
  // `TopChromeWebUIPrerenderingAtStartup`, by
  // InitialWebUIProfileService::MaybeBuildStartupSpare() before that window.
  if (webui::ShouldUseTopChromeWebUIProfile() &&
      (!InitialWebUIProfileService::IsPrerenderingEnabled() ||
       InitialWebUIProfileService::IsUnboundPrerenderingEnabled())) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
  if (InitialWebUIProfileService::IsSingleProfilePrerenderingEnabled()) {
    if (!profile->AllowsBrowserWindows() || has_single_profile_service_) {
      return nullptr;
    }
  }
  return std::make_unique<InitialWebUIProfileService>(profile);
}

bool InitialWebUIProfileServiceFactory::ServiceIsCreatedWithBrowserContext()
    const {
  // With single-profile prerendering, defer instantiation until a profile
  // actually opens a normal window (or builds a startup spare), so a regular
  // profile initialized in the background does not claim the single slot first.
  // Otherwise eagerly instantiate so legacy profile prewarming starts as soon
  // as the profile is ready.
  return !InitialWebUIProfileService::IsSingleProfilePrerenderingEnabled();
}

void InitialWebUIProfileServiceFactory::BrowserContextShutdown(
    content::BrowserContext* context) {
  const bool had_service = IsServiceCreated(context);
  ProfileKeyedServiceFactory::BrowserContextShutdown(context);
  // Clear unconditionally (not gated on the feature param) so a test that
  // tears down ScopedFeatureList before destroying its TestingProfile does not
  // leak state into later tests.
  if (had_service) {
    has_single_profile_service_ = false;
  }
}
