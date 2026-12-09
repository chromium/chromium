// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/user_education/user_education_service_factory.h"

#include <memory>

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/components/kiosk/kiosk_test_utils.h"
#include "chromeos/components/mgs/managed_guest_session_test_utils.h"
#include "components/account_id/account_id.h"
#include "components/prefs/testing_pref_service.h"
#include "components/user_manager/fake_user_manager_delegate.h"
#include "components/user_manager/scoped_user_manager.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager_impl.h"
#include "google_apis/gaia/gaia_id.h"
#endif

namespace {

TEST(UserEducationServiceFactoryTest, DisallowsPrimaryOtrProfile) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_FALSE(
      UserEducationServiceFactory::ProfileAllowsUserEducation(otr_profile));
}

#if BUILDFLAG(IS_CHROMEOS)

class UserEducationServiceFactoryChromeOsTest : public testing::Test {
 public:
  void SetUp() override {
    user_manager::UserManagerImpl::RegisterPrefs(local_state_.registry());
    user_manager_.Reset(std::make_unique<user_manager::UserManagerImpl>(
        std::make_unique<user_manager::FakeUserManagerDelegate>(),
        &local_state_));
    profile_ = std::make_unique<TestingProfile>();
  }

  void TearDown() override {
    profile_.reset();
    user_manager_.Reset();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  user_manager::ScopedUserManager user_manager_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(UserEducationServiceFactoryChromeOsTest, AllowsRegularUser) {
  const AccountId account_id =
      AccountId::FromUserEmailGaiaId("user@example.com", GaiaId("123456"));
  const user_manager::User* user =
      user_manager::TestHelper(user_manager_.Get()).AddRegularUser(account_id);
  ASSERT_NE(user, nullptr);
  user_manager_->UserLoggedIn(
      account_id, user_manager::TestHelper::GetFakeUsernameHash(account_id));

  EXPECT_TRUE(
      UserEducationServiceFactory::ProfileAllowsUserEducation(profile_.get()));
}

TEST_F(UserEducationServiceFactoryChromeOsTest,
       DisallowsChromeAppKioskSession) {
  chromeos::SetUpFakeChromeAppKioskSession();

  EXPECT_FALSE(
      UserEducationServiceFactory::ProfileAllowsUserEducation(profile_.get()));
}

TEST_F(UserEducationServiceFactoryChromeOsTest, DisallowsWebKioskSession) {
  chromeos::SetUpFakeWebKioskSession();

  EXPECT_FALSE(
      UserEducationServiceFactory::ProfileAllowsUserEducation(profile_.get()));
}

TEST_F(UserEducationServiceFactoryChromeOsTest, DisallowsIwaKioskSession) {
  chromeos::SetUpFakeIwaKioskSession();

  EXPECT_FALSE(
      UserEducationServiceFactory::ProfileAllowsUserEducation(profile_.get()));
}

TEST_F(UserEducationServiceFactoryChromeOsTest, DisallowsManagedGuestSession) {
  chromeos::FakeManagedGuestSession fake_mgs;

  EXPECT_FALSE(
      UserEducationServiceFactory::ProfileAllowsUserEducation(profile_.get()));
}

#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace
