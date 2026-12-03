// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager_factory.h"

#import <memory>
#import <utility>

#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/live_activity/model/fake_live_activity_handler.h"
#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/live_activity/public/features.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Unit tests for `IOSChromeLiveActivityManagerFactory`.
class IOSChromeLiveActivityManagerFactoryTest : public PlatformTest {
 protected:
  std::unique_ptr<TestProfileIOS> BuildProfileWithTestingFactory(
      IOSChromeLiveActivityManagerFactory::TestingFactory factory) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeLiveActivityManagerFactory::GetInstance(), std::move(factory));
    return std::move(builder).Build();
  }

  web::WebTaskEnvironment task_environment_;
};

// Tests that `IOSChromeLiveActivityManagerFactory` creates no service by
// default in unit tests unless `GetDefaultFactory()` is explicitly registered.
TEST_F(IOSChromeLiveActivityManagerFactoryTest,
       ReturnsNullByDefaultInTestsWithoutTestingFactory) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSLiveActivityManager);

  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
  EXPECT_EQ(IOSChromeLiveActivityManagerFactory::GetForProfile(*profile),
            nullptr);
}

// Tests that `IOSChromeLiveActivityManagerFactory` returns `nullptr` when
// `kIOSLiveActivityManager` is disabled.
TEST_F(IOSChromeLiveActivityManagerFactoryTest,
       ReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kIOSLiveActivityManager);

  std::unique_ptr<TestProfileIOS> profile = BuildProfileWithTestingFactory(
      IOSChromeLiveActivityManagerFactory::GetDefaultFactory());

  EXPECT_EQ(IOSChromeLiveActivityManagerFactory::GetForProfile(*profile),
            nullptr);
}

// Tests that `IOSChromeLiveActivityManagerFactory` creates an instance eagerly
// for a regular profile when `kIOSLiveActivityManager` is enabled and returns
// `nullptr` for an incognito profile even when the default factory is
// registered.
TEST_F(IOSChromeLiveActivityManagerFactoryTest,
       ReturnsInstanceForRegularProfileAndNullForIncognito) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSLiveActivityManager);

  std::unique_ptr<TestProfileIOS> profile = BuildProfileWithTestingFactory(
      IOSChromeLiveActivityManagerFactory::GetDefaultFactory());

  EXPECT_NE(
      IOSChromeLiveActivityManagerFactory::GetForProfileIfExists(*profile),
      nullptr);
  IOSChromeLiveActivityManager* manager =
      IOSChromeLiveActivityManagerFactory::GetForProfile(*profile);
  ASSERT_NE(manager, nullptr);
  EXPECT_NSEQ(manager->GetLiveActivityHandler().profileName,
              base::SysUTF8ToNSString(profile->GetProfileName()));

  TestProfileIOS* otr_profile =
      profile->CreateOffTheRecordProfileWithTestingFactories(
          {TestProfileIOS::TestingFactory{
              IOSChromeLiveActivityManagerFactory::GetInstance(),
              IOSChromeLiveActivityManagerFactory::GetDefaultFactory()}});
  EXPECT_EQ(IOSChromeLiveActivityManagerFactory::GetForProfile(*otr_profile),
            nullptr);
}

// Tests that `CreateFakeLiveActivityManagerFactory` returns `nullptr` when
// `kIOSLiveActivityManager` is disabled.
TEST_F(IOSChromeLiveActivityManagerFactoryTest,
       CreateFakeFactoryReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kIOSLiveActivityManager);

  FakeLiveActivityHandler* fake_handler =
      [[FakeLiveActivityHandler alloc] init];
  std::unique_ptr<TestProfileIOS> profile = BuildProfileWithTestingFactory(
      CreateFakeLiveActivityManagerFactory(fake_handler));

  EXPECT_EQ(IOSChromeLiveActivityManagerFactory::GetForProfile(*profile),
            nullptr);
}

// Tests that `CreateFakeLiveActivityManagerFactory` injects the fake handler
// when `kIOSLiveActivityManager` is enabled.
TEST_F(IOSChromeLiveActivityManagerFactoryTest,
       CreateFakeFactoryInjectsHandlerWhenFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSLiveActivityManager);

  FakeLiveActivityHandler* fake_handler =
      [[FakeLiveActivityHandler alloc] init];
  std::unique_ptr<TestProfileIOS> profile = BuildProfileWithTestingFactory(
      CreateFakeLiveActivityManagerFactory(fake_handler));

  IOSChromeLiveActivityManager* manager =
      IOSChromeLiveActivityManagerFactory::GetForProfile(*profile);
  ASSERT_NE(manager, nullptr);
  EXPECT_EQ(manager->GetLiveActivityHandler(), fake_handler);
}

}  // namespace
