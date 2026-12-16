// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/stream_transport/model/transport_service_factory.h"

#import <memory>

#import "base/test/scoped_feature_list.h"
#import "components/browser_actuator/public/features.h"
#import "components/stream_transport/public/transport_service.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

class TransportServiceFactoryTest : public PlatformTest {
 protected:
  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_;
};

// Tests that `GetForProfile()` creates a `TransportService` for a regular
// profile when both `kIOSBrowserActuator` and `kBrowserActuator` are enabled.
TEST_F(TransportServiceFactoryTest, CreatesServiceForRegularProfile) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kIOSBrowserActuator,
                            browser_actuator::kBrowserActuator},
      /*disabled_features=*/{});
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  EXPECT_NE(TransportServiceFactory::GetForProfile(profile.get()), nullptr);
}

// Tests that `GetForProfile()` returns `nullptr` when
// `browser_actuator::kBrowserActuator` is disabled.
TEST_F(TransportServiceFactoryTest, ReturnsNullWhenBrowserActuatorIsDisabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kIOSBrowserActuator},
      /*disabled_features=*/{browser_actuator::kBrowserActuator});
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  EXPECT_EQ(TransportServiceFactory::GetForProfile(profile.get()), nullptr);
}

// Tests that `GetForProfile()` returns `nullptr` when `kIOSBrowserActuator` is
// disabled even if `kBrowserActuator` is enabled.
TEST_F(TransportServiceFactoryTest,
       ReturnsNullWhenIOSBrowserActuatorIsDisabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{browser_actuator::kBrowserActuator},
      /*disabled_features=*/{kIOSBrowserActuator});
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  EXPECT_EQ(TransportServiceFactory::GetForProfile(profile.get()), nullptr);
}

// Tests that `GetForProfile()` returns `nullptr` for an off-the-record
// (Incognito) profile even when both feature flags are enabled.
TEST_F(TransportServiceFactoryTest, ReturnsNullForOffTheRecordProfile) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kIOSBrowserActuator,
                            browser_actuator::kBrowserActuator},
      /*disabled_features=*/{});
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
  ProfileIOS* off_the_record_profile = profile->GetOffTheRecordProfile();

  EXPECT_EQ(TransportServiceFactory::GetForProfile(off_the_record_profile),
            nullptr);
}

// Tests that `GetForProfile()` enables session recording when
// `kBrowserActuatorInternals` is enabled.
TEST_F(TransportServiceFactoryTest, RecordsSessionsWhenInternalsPageIsEnabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kIOSBrowserActuator,
                            browser_actuator::kBrowserActuator,
                            browser_actuator::kBrowserActuatorInternals},
      /*disabled_features=*/{});
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  stream_transport::TransportService* service =
      TransportServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(service, nullptr);
  EXPECT_NE(service->GetStreamRecorderFactory(), nullptr)
      << "kBrowserActuatorInternals should turn session recording on.";
}

// Tests that `GetForProfile()` leaves session recording off when
// `kBrowserActuatorInternals` is disabled.
TEST_F(TransportServiceFactoryTest,
       DoesNotRecordSessionsWhenInternalsPageIsDisabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kIOSBrowserActuator,
                            browser_actuator::kBrowserActuator},
      /*disabled_features=*/{browser_actuator::kBrowserActuatorInternals});
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  stream_transport::TransportService* service =
      TransportServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(service, nullptr);
  EXPECT_EQ(service->GetStreamRecorderFactory(), nullptr)
      << "kBrowserActuatorInternals is off, so recording should be off.";
}

}  // namespace
