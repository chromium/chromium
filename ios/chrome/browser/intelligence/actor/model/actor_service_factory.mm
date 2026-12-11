// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"

#import <utility>

#import "base/functional/bind.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/origin_gating/model/origin_gating_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"

namespace actor {
namespace {

// Builds an `ActorService` for `profile`, or returns `nullptr` when
// `!IsActorEnabled()`.
std::unique_ptr<KeyedService> BuildActorService(ProfileIOS& profile) {
  if (!IsActorEnabled()) {
    return nullptr;
  }
  return std::make_unique<ActorService>(
      &profile, IdentityManagerFactory::GetForProfile(&profile));
}

}  // namespace

ActorServiceFactory::ActorServiceFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(std::move(key),
                                         "ActorService",
                                         ServiceCreation::kCreateWithProfile,
                                         TestingCreation::kNoServiceForTests) {
  DependsOn(BrowserListFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(IOSChromeFaviconLoaderFactory::GetInstance());
  DependsOn(origin_gating::OriginGatingServiceFactory::GetInstance());
  DependsOn(OptimizationGuideServiceFactory::GetInstance());
}

// static
ActorServiceFactory::TestingFactory ActorServiceFactory::GetDefaultFactory() {
  return base::BindOnce(&BuildActorService);
}

std::unique_ptr<KeyedService> ActorServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  return BuildActorService(profile);
}

}  // namespace actor
