// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/smb_client/smb_service_factory.h"

#include <memory>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "base/check.h"
#include "base/time/default_tick_clock.h"
#include "chrome/browser/ash/file_system_provider/service_factory.h"
#include "chrome/browser/ash/kerberos/kerberos_credentials_manager_factory.h"
#include "chrome/browser/ash/smb_client/smb_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"

namespace ash::smb_client {

namespace {

bool IsAllowedByPolicy(const Profile* profile) {
  return profile->GetPrefs()->GetBoolean(ash::prefs::kNetworkFileSharesAllowed);
}

}  // namespace

SmbService* SmbServiceFactory::Get(content::BrowserContext* context) {
  return static_cast<SmbService*>(
      GetInstance()->GetServiceForBrowserContext(context, /*create=*/true));
}

SmbService* SmbServiceFactory::FindExisting(content::BrowserContext* context) {
  return static_cast<SmbService*>(
      GetInstance()->GetServiceForBrowserContext(context, /*create=*/false));
}

SmbServiceFactory* SmbServiceFactory::GetInstance() {
  static base::NoDestructor<SmbServiceFactory> instance;
  return instance.get();
}

bool SmbServiceFactory::IsSmbServiceCreated(void* context) {
  return IsServiceCreated(context);
}

void SmbServiceFactory::OnUserSessionStartUpTaskCompleted() {
  const session_manager::Session* primary_session =
      session_manager::SessionManager::Get()->GetPrimarySession();
  CHECK(primary_session);

  content::BrowserContext* browser_context =
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          primary_session->account_id());
  if (browser_context) {
    // This will create SmbService if it doesn't exist yet.
    Get(browser_context);
  }
}

void SmbServiceFactory::StartObservingSessionManager() {
  auto* session_manager = session_manager::SessionManager::Get();
  CHECK(session_manager);

  CHECK(!session_manager->IsUserSessionStartUpTaskCompleted());
  session_manager_observation_.Observe(session_manager);
}

SmbServiceFactory::SmbServiceFactory()
    : ProfileKeyedServiceFactory(
          /*name=*/"SmbService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kRedirectedToOriginal)
              // TODO(crbug.com/40257657): Check if this service is needed in
              // Guest mode.
              .WithGuest(ProfileSelection::kRedirectedToOriginal)
              .WithAshInternals(ProfileSelection::kNone)
              .Build()) {
  DependsOn(file_system_provider::ServiceFactory::GetInstance());
  DependsOn(KerberosCredentialsManagerFactory::GetInstance());
}

SmbServiceFactory::~SmbServiceFactory() = default;

bool SmbServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return !base::FeatureList::IsEnabled(
      features::kSmbServiceIsCreatedOnUserSessionStartUpTaskCompleted);
}

std::unique_ptr<KeyedService>
SmbServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* const profile = Profile::FromBrowserContext(context);
  if (!IsAllowedByPolicy(profile)) {
    return nullptr;
  }
  return std::make_unique<SmbService>(
      profile, std::make_unique<base::DefaultTickClock>());
}

void SmbServiceFactory::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  SmbService::RegisterProfilePrefs(registry);
}

}  // namespace ash::smb_client
