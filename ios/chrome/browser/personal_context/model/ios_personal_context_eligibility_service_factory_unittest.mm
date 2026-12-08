// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/personal_context/model/ios_personal_context_eligibility_service_factory.h"

#import "components/personal_context/core/personal_context_eligibility_service.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Test fixture for IOSPersonalContextEligibilityServiceFactory.
class IOSPersonalContextEligibilityServiceFactoryTest : public PlatformTest {
 public:
  IOSPersonalContextEligibilityServiceFactoryTest() = default;

 protected:
  web::WebTaskEnvironment task_environment_;
};

// Tests that PersonalContextEligibilityService is instantiated for a regular
// profile.
TEST_F(IOSPersonalContextEligibilityServiceFactoryTest, CheckServiceNotNull) {
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  EXPECT_NE(nullptr, IOSPersonalContextEligibilityServiceFactory::GetForProfile(
                         profile.get()));
}

// Tests that PersonalContextEligibilityService is not created for an
// Off-The-Record (Incognito) profile as specified by
// ProfileSelection::kOriginalOnly policy.
TEST_F(IOSPersonalContextEligibilityServiceFactoryTest,
       CheckServiceNullForIncognitoProfile) {
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
  ProfileIOS* otr_profile = profile->GetOffTheRecordProfile();

  EXPECT_EQ(nullptr, IOSPersonalContextEligibilityServiceFactory::GetForProfile(
                         otr_profile));
}

}  // namespace
