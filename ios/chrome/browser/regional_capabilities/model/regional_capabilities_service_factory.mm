// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/regional_capabilities/model/regional_capabilities_service_factory.h"

#import <memory>
#import <utility>

#import "base/check_deref.h"
#import "components/regional_capabilities/regional_capabilities_service.h"
#import "components/regional_capabilities/regional_capabilities_service_client_base.h"
#import "components/regional_capabilities/regional_capabilities_utils.h"
#import "components/variations/service/variations_service.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

namespace ios {

RegionalCapabilitiesServiceFactory::RegionalCapabilitiesServiceFactory(
    PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(
          std::move(key),
          "RegionalCapabilitiesService",
          ProfileSelection::kRedirectedInIncognito) {}

std::unique_ptr<KeyedService>
RegionalCapabilitiesServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  return std::make_unique<regional_capabilities::RegionalCapabilitiesService>(
      CHECK_DEREF(profile.GetPrefs()),
      std::make_unique<
          regional_capabilities::RegionalCapabilitiesServiceClientBase>(
          GetApplicationContext()->GetVariationsService()));
}

}  // namespace ios
