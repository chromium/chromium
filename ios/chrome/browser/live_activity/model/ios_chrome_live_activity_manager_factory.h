// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_IOS_CHROME_LIVE_ACTIVITY_MANAGER_FACTORY_H_
#define IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_IOS_CHROME_LIVE_ACTIVITY_MANAGER_FACTORY_H_

#import <memory>

#import "ios/chrome/browser/live_activity/model/live_activity_service.h"
#import "ios/chrome/browser/shared/model/profile/typed_profile_keyed_service_factory_ios.h"

// Singleton that owns all `LiveActivityService` instances and associates them
// with regular `ProfileIOS` instances.
class IOSChromeLiveActivityManagerFactory final
    : public TypedProfileKeyedServiceFactoryIOS<
          IOSChromeLiveActivityManagerFactory,
          LiveActivityService> {
 public:
  explicit IOSChromeLiveActivityManagerFactory(PassKey key);

  // Returns the default factory used to build `LiveActivityService`. Can be
  // registered with `AddTestingFactory()` to use real instances in unit tests.
  static TestingFactory GetDefaultFactory();

 private:
  // `ProfileKeyedServiceFactoryIOS` implementation.
  std::unique_ptr<KeyedService> BuildServiceInstanceFor(
      ProfileIOS& profile) const override;
};

#endif  // IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_IOS_CHROME_LIVE_ACTIVITY_MANAGER_FACTORY_H_
