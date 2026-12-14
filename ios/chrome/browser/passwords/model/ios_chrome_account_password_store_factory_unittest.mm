// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/scoped_refptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/password_store_interface.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

constexpr char kHasObserversOnContextDestroyedHistogram[] =
    "PasswordManager.PasswordStore.HasObserversOnContextDestroyed";

class IOSChromeAccountPasswordStoreFactoryTest : public PlatformTest {
 protected:
  IOSChromeAccountPasswordStoreFactoryTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeAccountPasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));
    profile_ = std::move(builder).Build();
  }

  TestProfileIOS* profile() { return profile_.get(); }
  void DestroyProfile() { profile_.reset(); }

 private:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
};

}  // namespace

// Tests that the store is notified when the profile that owns it is destroyed.
TEST_F(IOSChromeAccountPasswordStoreFactoryTest,
       NotifiesStoreWhenProfileIsDestroyed) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(IOSChromeAccountPasswordStoreFactory::GetForProfile(
      profile(), ServiceAccessType::EXPLICIT_ACCESS));

  DestroyProfile();

  histogram_tester.ExpectTotalCount(kHasObserversOnContextDestroyedHistogram,
                                    1);
}

// Tests that the store, which belongs to the original profile, is not notified
// when the off-the-record profile is destroyed.
TEST_F(IOSChromeAccountPasswordStoreFactoryTest,
       DoesNotNotifyStoreWhenOffTheRecordProfileIsDestroyed) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(IOSChromeAccountPasswordStoreFactory::GetForProfile(
      profile(), ServiceAccessType::EXPLICIT_ACCESS));
  // The off-the-record profile is redirected to the original profile's store.
  ASSERT_EQ(IOSChromeAccountPasswordStoreFactory::GetForProfile(
                profile()->GetOffTheRecordProfile(),
                ServiceAccessType::EXPLICIT_ACCESS),
            IOSChromeAccountPasswordStoreFactory::GetForProfile(
                profile(), ServiceAccessType::EXPLICIT_ACCESS));

  profile()->DestroyOffTheRecordProfile();

  histogram_tester.ExpectTotalCount(kHasObserversOnContextDestroyedHistogram,
                                    0);
}

// Tests that the store is notified only once when the off-the-record profile
// and then the original profile are destroyed.
TEST_F(IOSChromeAccountPasswordStoreFactoryTest,
       NotifiesStoreOnceWhenOffTheRecordThenOriginalProfileIsDestroyed) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(IOSChromeAccountPasswordStoreFactory::GetForProfile(
      profile(), ServiceAccessType::EXPLICIT_ACCESS));
  ASSERT_EQ(IOSChromeAccountPasswordStoreFactory::GetForProfile(
                profile()->GetOffTheRecordProfile(),
                ServiceAccessType::EXPLICIT_ACCESS),
            IOSChromeAccountPasswordStoreFactory::GetForProfile(
                profile(), ServiceAccessType::EXPLICIT_ACCESS));

  profile()->DestroyOffTheRecordProfile();
  DestroyProfile();

  histogram_tester.ExpectTotalCount(kHasObserversOnContextDestroyedHistogram,
                                    1);
}
