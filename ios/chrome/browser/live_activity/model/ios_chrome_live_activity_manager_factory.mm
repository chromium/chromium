// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager_factory.h"

#import <utility>

#import "base/functional/bind.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/live_activity/public/features.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

namespace {

// Creates an `IOSChromeLiveActivityManager` instance for `profile`, or returns
// `nullptr` when `kIOSLiveActivityManager` is disabled.
std::unique_ptr<KeyedService> BuildServiceInstance(ProfileIOS& profile) {
  if (!IsIOSLiveActivityManagerEnabled()) {
    return nullptr;
  }
  LiveActivityHandler* handler = [[LiveActivityHandler alloc]
      initWithProfileName:base::SysUTF8ToNSString(profile.GetProfileName())];
  return std::make_unique<IOSChromeLiveActivityManager>(handler);
}

}  // namespace

IOSChromeLiveActivityManagerFactory::IOSChromeLiveActivityManagerFactory(
    PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(std::move(key),
                                         "IOSChromeLiveActivityManager",
                                         ServiceCreation::kCreateWithProfile,
                                         TestingCreation::kNoServiceForTests) {}

// static
IOSChromeLiveActivityManagerFactory::TestingFactory
IOSChromeLiveActivityManagerFactory::GetDefaultFactory() {
  return base::BindOnce(&BuildServiceInstance);
}

std::unique_ptr<KeyedService>
IOSChromeLiveActivityManagerFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  return BuildServiceInstance(profile);
}
