// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service_factory.h"

#import <utility>

#import "base/functional/bind.h"
#import "base/strings/sys_string_conversions.h"
#import "build/build_config.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

namespace {

// Creates a `FirstRunLiveActivityService` instance for `profile`, or returns
// `nullptr` when `kFreLiveActivity` / `kIOSLiveActivityManager` is disabled or
// on Mac Catalyst, where ActivityKit isn't available.
std::unique_ptr<KeyedService> BuildServiceInstance(ProfileIOS& profile) {
#if BUILDFLAG(IS_IOS_MACCATALYST)
  return nullptr;
#else
  if (!IsFreLiveActivityEnabled()) {
    return nullptr;
  }
  return std::make_unique<FirstRunLiveActivityService>(
      [[FirstRunLiveActivityControllerImpl alloc]
          initWithProfileName:base::SysUTF8ToNSString(
                                  profile.GetProfileName())]);
#endif  // BUILDFLAG(IS_IOS_MACCATALYST)
}

}  // namespace

FirstRunLiveActivityServiceFactory::FirstRunLiveActivityServiceFactory(
    PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(std::move(key),
                                         "FirstRunLiveActivityService",
                                         ServiceCreation::kCreateWithProfile,
                                         TestingCreation::kNoServiceForTests) {}

// static
FirstRunLiveActivityServiceFactory::TestingFactory
FirstRunLiveActivityServiceFactory::GetDefaultFactory() {
  return base::BindOnce(&BuildServiceInstance);
}

std::unique_ptr<KeyedService>
FirstRunLiveActivityServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  return BuildServiceInstance(profile);
}
