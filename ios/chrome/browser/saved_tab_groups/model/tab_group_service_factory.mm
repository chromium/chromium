// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service_factory.h"

#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/collaboration/model/collaboration_service_factory.h"
#import "ios/chrome/browser/collaboration/model/features.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/web/public/web_state.h"

namespace {

// Creates a new WebState for `weak_profile`, or returns nullptr if the profile
// has been destroyed.
std::unique_ptr<web::WebState> CreateWebState(
    base::WeakPtr<ProfileIOS> weak_profile) {
  if (ProfileIOS* profile = weak_profile.get()) {
    return web::WebState::Create(web::WebState::CreateParams(profile));
  }
  return nullptr;
}

// Creates the TabGroupService from `profile`.
std::unique_ptr<KeyedService> CreateService(ProfileIOS& profile) {
  CHECK(!profile.IsOffTheRecord());

  collaboration::CollaborationService* collaboration_service =
      collaboration::CollaborationServiceFactory::GetForProfile(profile);
  if (!IsSharedTabGroupsJoinEnabled(collaboration_service) &&
      !IsSharedTabGroupsCreateEnabled(collaboration_service)) {
    return nullptr;
  }

  tab_groups::TabGroupSyncService* tab_group_sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile);
  return std::make_unique<TabGroupService>(
      tab_group_sync_service,
      base::BindRepeating(&CreateWebState, profile.AsWeakPtr()));
}

}  // namespace

TabGroupServiceFactory::TabGroupServiceFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(std::move(key), "TabGroupService") {
  DependsOn(collaboration::CollaborationServiceFactory::GetInstance());
  DependsOn(tab_groups::TabGroupSyncServiceFactory::GetInstance());
}

std::unique_ptr<KeyedService> TabGroupServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  return CreateService(profile);
}
