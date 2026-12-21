// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/peripheral_notification/peripheral_data_access_util.h"

#include <memory>
#include <optional>
#include <string>

#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/policy/device_local_account/device_local_account_type.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

constexpr auto kPrimaryAccountId =
    AccountId::Literal::FromUserEmailGaiaId("primary@example.com",
                                            GaiaId::Literal("11111"));

}  // namespace

class PeripheralDataAccessUtilTest : public testing::Test {
 protected:
  void SetUp() override {
    test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        local_state_.registry());
    user_session_test_environment_ =
        std::make_unique<test::UserSessionTestEnvironment>(&local_state_);
  }

  void TearDown() override {
    user_session_test_environment_.reset();
    install_attributes_.reset();
  }

  test::UserSessionTestEnvironment& user_session_test_environment() {
    return *user_session_test_environment_;
  }

  void SetEnrolled(bool enrolled) {
    if (enrolled) {
      install_attributes_.emplace(StubInstallAttributes::CreateCloudManaged(
          "example.com", "device-id"));
    } else {
      install_attributes_.emplace(StubInstallAttributes::CreateConsumerOwned());
    }
  }

 private:
  TestingPrefServiceSimple local_state_;
  std::optional<ScopedStubInstallAttributes> install_attributes_;
  std::unique_ptr<test::UserSessionTestEnvironment>
      user_session_test_environment_;
};

TEST_F(PeripheralDataAccessUtilTest, ConsumerDeviceReturnsFalse) {
  SetEnrolled(/*enrolled=*/false);
  user_manager::User* user =
      user_session_test_environment().AddRegularUser(kPrimaryAccountId);
  ASSERT_NE(user, nullptr);
  user_session_test_environment().LogIn(kPrimaryAccountId);

  EXPECT_FALSE(CanUserWriteDevicePeripheralDataAccessPref(*user));
}

TEST_F(PeripheralDataAccessUtilTest, GuestUserReturnsFalse) {
  SetEnrolled(/*enrolled=*/true);
  user_manager::User* guest_user =
      user_session_test_environment().AddGuestUser();
  ASSERT_NE(guest_user, nullptr);
  user_session_test_environment().LogIn(guest_user->GetAccountId());

  EXPECT_FALSE(CanUserWriteDevicePeripheralDataAccessPref(*guest_user));
}

TEST_F(PeripheralDataAccessUtilTest, ChildUserReturnsFalse) {
  static constexpr auto kChildAccountId =
      AccountId::Literal::FromUserEmailGaiaId("child@example.com",
                                              GaiaId::Literal("33333"));
  SetEnrolled(/*enrolled=*/true);
  user_manager::User* child_user =
      user_session_test_environment().AddChildUser(kChildAccountId);
  ASSERT_NE(child_user, nullptr);
  user_session_test_environment().LogIn(kChildAccountId);

  EXPECT_FALSE(CanUserWriteDevicePeripheralDataAccessPref(*child_user));
}

TEST_F(PeripheralDataAccessUtilTest, KioskUserReturnsFalse) {
  SetEnrolled(/*enrolled=*/true);
  const std::string kiosk_user_id = policy::GenerateDeviceLocalAccountUserId(
      "kiosk", policy::DeviceLocalAccountType::kWebKioskApp);
  user_manager::User* kiosk_user =
      user_session_test_environment().AddKioskWebAppUser(kiosk_user_id);
  ASSERT_NE(kiosk_user, nullptr);
  user_session_test_environment().LogIn(kiosk_user->GetAccountId());

  EXPECT_FALSE(CanUserWriteDevicePeripheralDataAccessPref(*kiosk_user));
}

TEST_F(PeripheralDataAccessUtilTest, ManagedGuestUserReturnsFalse) {
  SetEnrolled(/*enrolled=*/true);
  const std::string mgs_user_id = policy::GenerateDeviceLocalAccountUserId(
      "mgs", policy::DeviceLocalAccountType::kPublicSession);
  user_manager::User* mgs_user =
      user_session_test_environment().AddPublicAccountUser(mgs_user_id);
  ASSERT_NE(mgs_user, nullptr);
  user_session_test_environment().LogIn(mgs_user->GetAccountId());

  EXPECT_FALSE(CanUserWriteDevicePeripheralDataAccessPref(*mgs_user));
}

TEST_F(PeripheralDataAccessUtilTest,
       EnrolledDevicePrimaryAndSecondaryRegularUsers) {
  static constexpr auto kSecondaryAccountId =
      AccountId::Literal::FromUserEmailGaiaId("secondary@example.com",
                                              GaiaId::Literal("22222"));
  SetEnrolled(/*enrolled=*/true);
  user_manager::User* primary_user =
      user_session_test_environment().AddRegularUser(kPrimaryAccountId);
  user_manager::User* secondary_user =
      user_session_test_environment().AddRegularUser(kSecondaryAccountId);
  ASSERT_NE(primary_user, nullptr);
  ASSERT_NE(secondary_user, nullptr);
  user_session_test_environment().LogIn(kPrimaryAccountId);
  user_session_test_environment().LogIn(kSecondaryAccountId);

  EXPECT_TRUE(CanUserWriteDevicePeripheralDataAccessPref(*primary_user));
  EXPECT_FALSE(CanUserWriteDevicePeripheralDataAccessPref(*secondary_user));
}

}  // namespace ash
