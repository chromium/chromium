// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/device_signals/core/browser/user_permission_service_impl.h"

#include <array>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/device_signals/core/browser/mock_user_delegate.h"
#include "components/device_signals/core/browser/pref_names.h"
#include "components/device_signals/core/browser/user_permission_service.h"
#include "components/device_signals/core/common/signals_features.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/policy_types.h"
#include "components/prefs/testing_pref_service.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/device_signals/core/browser/user_context.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_ANDROID)
#include "components/signin/public/base/signin_prefs.h"
#include "google_apis/gaia/gaia_id_literal.h"
#endif  // BUILDFLAG(IS_ANDROID)

using policy::EnterpriseManagementAuthority;
using policy::ScopedManagementServiceOverrideForTesting;
using testing::_;
using testing::AnyNumber;
using testing::Eq;
using testing::Return;

namespace device_signals {

namespace {

class TestManagementService : public policy::ManagementService {
 public:
  TestManagementService() : ManagementService({}) {}
  explicit TestManagementService(
      std::vector<std::unique_ptr<policy::ManagementStatusProvider>> providers)
      : ManagementService(std::move(providers)) {}
  void SetManagementStatusProviderForTesting(
      std::vector<std::unique_ptr<policy::ManagementStatusProvider>>
          providers) {
    SetManagementStatusProvider(std::move(providers));
  }
};

#if BUILDFLAG(IS_ANDROID)
constexpr GaiaIdLiteral kPrimaryGaiaId("primary-gaia-id");
constexpr GaiaIdLiteral kOtherGaiaId("other-gaia-id");
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

class UserPermissionServiceImplTest : public testing::Test,
                                      public testing::WithParamInterface<bool> {
 protected:
  UserPermissionServiceImplTest() {
    RegisterProfilePrefs(test_prefs_.registry());
#if BUILDFLAG(IS_ANDROID)
    SigninPrefs::RegisterProfilePrefs(test_prefs_.registry());
#endif  // BUILDFLAG(IS_ANDROID)
    scoped_feature_list_.InitWithFeatureState(
        enterprise_signals::features::kNewEvSignalsUnaffiliatedEnabled,
        is_new_ev_signals_unaffiliated_enabled());

    auto mock_user_delegate =
        std::make_unique<testing::StrictMock<MockUserDelegate>>();
    mock_user_delegate_ = mock_user_delegate.get();

#if BUILDFLAG(IS_ANDROID)
    // By default, a primary account is signed in. Tests exercising the
    // signed-out state override this expectation.
    EXPECT_CALL(*mock_user_delegate_, GetPrimaryAccountGaiaId())
        .Times(AnyNumber())
        .WillRepeatedly(Return(GaiaId(kPrimaryGaiaId)));
#endif  // BUILDFLAG(IS_ANDROID)

    permission_service_ = std::make_unique<UserPermissionServiceImpl>(
        &management_service_, std::move(mock_user_delegate), &test_prefs_);
  }
  ~UserPermissionServiceImplTest() override { mock_user_delegate_ = nullptr; }

  void SetDeviceAsCloudManaged() {
    scoped_override_.emplace(&management_service_,
                             EnterpriseManagementAuthority::CLOUD_DOMAIN);
  }

  void SetUserAsCloudManaged() {
    scoped_override_.emplace(&management_service_,
                             EnterpriseManagementAuthority::CLOUD);
  }

  void SetUserConsentGiven() {
    // Fake as if user has given consent.
#if BUILDFLAG(IS_ANDROID)
    // On Android, consent is only stored per account.
    SetAccountConsentGiven(kPrimaryGaiaId);
#else
    test_prefs_.SetBoolean(prefs::kDeviceSignalsConsentReceived, true);
#endif  // BUILDFLAG(IS_ANDROID)
  }

  void SetPermanentUserConsentGiven() {
    // Fake as if user has given permanent consent.
#if BUILDFLAG(IS_ANDROID)
    // On Android, consent is only stored per account.
    SetAccountConsentGiven(kPrimaryGaiaId);
#else
    test_prefs_.SetBoolean(prefs::kDeviceSignalsPermanentConsentReceived, true);
#endif  // BUILDFLAG(IS_ANDROID)
  }

#if BUILDFLAG(IS_ANDROID)
  void SetAccountConsentGiven(const GaiaId& gaia_id) {
    SigninPrefs(test_prefs_)
        .SetDeviceSignalsPermanentConsentReceived(gaia_id, true);
  }
#endif  // BUILDFLAG(IS_ANDROID)

  void SetPolicyScopesNeedingSignals(bool machine_scope, bool user_scope) {
    std::set<policy::PolicyScope> scopes;
    if (machine_scope) {
      scopes.insert(policy::POLICY_SCOPE_MACHINE);
    }
    if (user_scope) {
      scopes.insert(policy::POLICY_SCOPE_USER);
    }
    EXPECT_CALL(*mock_user_delegate_, GetPolicyScopesNeedingSignals())
        .WillOnce(Return(std::move(scopes)));
  }

  void EnableConsentFlowPolicy() { SetConsentFlowPolicy(true); }

  void SetConsentFlowPolicy(bool value) {
    test_prefs_.SetBoolean(prefs::kUnmanagedDeviceSignalsConsentFlowEnabled,
                           value);
  }

  bool is_new_ev_signals_unaffiliated_enabled() { return GetParam(); }

  base::test::ScopedFeatureList scoped_feature_list_;

  TestManagementService management_service_;
  std::optional<ScopedManagementServiceOverrideForTesting> scoped_override_;
  raw_ptr<testing::StrictMock<MockUserDelegate>> mock_user_delegate_;
  TestingPrefServiceSimple test_prefs_;

  std::unique_ptr<UserPermissionServiceImpl> permission_service_;
};

// Tests that consent does not need to be collected if it was already given.
TEST_P(UserPermissionServiceImplTest, ShouldCollectConsent_ConsentGiven) {
  SetUserConsentGiven();
  EXPECT_FALSE(permission_service_->ShouldCollectConsent());
}
TEST_P(UserPermissionServiceImplTest,
       ShouldCollectConsent_PermanentConsentGiven) {
  SetPermanentUserConsentGiven();
  EnableConsentFlowPolicy();
  EXPECT_FALSE(permission_service_->ShouldCollectConsent());
}

struct DeviceManagedSpecificPolicyTestCase {
  bool policy_enabled = false;
  bool managed_user = false;
  bool is_affiliated = false;
  bool should_collect_consent = false;
};

// Tests that consent does not need to be collected if the device is cloud
// managed.
TEST_P(UserPermissionServiceImplTest, ShouldCollectConsent_DeviceCloudManaged) {
  SetDeviceAsCloudManaged();

  std::array<DeviceManagedSpecificPolicyTestCase, 6> test_cases = {
      DeviceManagedSpecificPolicyTestCase{
          /*policy_enabled=*/true, /*managed_user=*/true,
          /*is_affiliated=*/true, /*should_collect_consent=*/false},
      DeviceManagedSpecificPolicyTestCase{
          /*policy_enabled=*/true, /*managed_user=*/true,
          /*is_affiliated=*/false,
          /*should_collect_consent=*/is_new_ev_signals_unaffiliated_enabled()},
      DeviceManagedSpecificPolicyTestCase{
          /*policy_enabled=*/true, /*managed_user=*/false,
          /*is_affiliated=*/false, /*should_collect_consent=*/false},
      DeviceManagedSpecificPolicyTestCase{
          /*policy_enabled=*/false, /*managed_user=*/true,
          /*is_affiliated=*/true, /*should_collect_consent=*/false},
      DeviceManagedSpecificPolicyTestCase{
          /*policy_enabled=*/false, /*managed_user=*/true,
          /*is_affiliated=*/false, /*should_collect_consent=*/false},
      DeviceManagedSpecificPolicyTestCase{
          /*policy_enabled=*/false, /*managed_user=*/false,
          /*is_affiliated=*/false, /*should_collect_consent=*/false},
  };

  for (const auto& test_case : test_cases) {
    SetPolicyScopesNeedingSignals(/*machine_scope=*/false,
                                  /*user_scope*/ false);
    SetConsentFlowPolicy(test_case.policy_enabled);

    EXPECT_CALL(*mock_user_delegate_, IsManagedUser())
        .Times(AnyNumber())
        .WillOnce(Return(test_case.managed_user));
    EXPECT_CALL(*mock_user_delegate_, IsAffiliated())
        .Times(AnyNumber())
        .WillOnce(Return(test_case.is_affiliated));

    EXPECT_EQ(permission_service_->ShouldCollectConsent(),
              test_case.should_collect_consent);
  }
}

// Tests that consent does not need to be collected if the device is not cloud
// managed but the "enable consent flow" policy is not enabled.
TEST_P(UserPermissionServiceImplTest,
       ShouldCollectConsent_NoEnableConsentFlowPolicy) {
  SetUserAsCloudManaged();
  SetPolicyScopesNeedingSignals(/*machine_scope=*/false, /*user_scope*/ false);
  EXPECT_FALSE(permission_service_->ShouldCollectConsent());
}

// Tests that consent needs to be collected if the device is not cloud managed
// and the "enable consent flow" policy is enabled.
TEST_P(UserPermissionServiceImplTest,
       ShouldCollectConsent_SpecificPolicy_ManagedUser) {
  SetUserAsCloudManaged();
  EnableConsentFlowPolicy();
  SetPolicyScopesNeedingSignals(/*machine_scope=*/false, /*user_scope*/ false);
  EXPECT_TRUE(permission_service_->ShouldCollectConsent());
}

struct DeviceManagedDependentPolicyTestCase {
  bool machine_scope = false;
  bool user_scope = false;
  bool managed_user = false;
  bool is_affiliated = false;
  bool should_collect_consent = false;
};

// Tests the behavior of ShouldCollectConsent against all permutations of
// dependent policy scope and affiliation.
TEST_P(UserPermissionServiceImplTest,
       ShouldCollectConsent_ManagedDevice_DependentPolicy) {
  SetDeviceAsCloudManaged();

  // Testing mostly all permutations of possible scenarios. The only special
  // property here is `managed_user`, which only make sense to be tested as
  // false when both `user_scope` and `is_affiliated` are also false.
  std::array<DeviceManagedDependentPolicyTestCase, 10> test_cases = {
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/true, /*user_scope=*/true, /*managed_user=*/true,
          /*is_affiliated=*/true,
          /*should_collect_consent=*/false},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/true, /*user_scope=*/true, /*managed_user=*/true,
          /*is_affiliated=*/false,
          /*should_collect_consent=*/true},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/true, /*user_scope=*/false, /*managed_user=*/true,
          /*is_affiliated=*/true,
          /*should_collect_consent=*/false},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/true, /*user_scope=*/false, /*managed_user=*/true,
          /*is_affiliated=*/false,
          /*should_collect_consent=*/false},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/true, /*user_scope=*/false, /*managed_user=*/false,
          /*is_affiliated=*/false,
          /*should_collect_consent=*/false},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/false, /*user_scope=*/true, /*managed_user=*/true,
          /*is_affiliated=*/true,
          /*should_collect_consent=*/false},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/false, /*user_scope=*/true, /*managed_user=*/true,
          /*is_affiliated=*/false,
          /*should_collect_consent=*/true},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/false, /*user_scope=*/false, /*managed_user=*/true,
          /*is_affiliated=*/true,
          /*should_collect_consent=*/false},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/false, /*user_scope=*/false, /*managed_user=*/true,
          /*is_affiliated=*/false, /*should_collect_consent=*/false},
      DeviceManagedDependentPolicyTestCase{
          /*machine_scope=*/false, /*user_scope=*/false, /*managed_user=*/false,
          /*is_affiliated=*/false, /*should_collect_consent=*/false},
  };

  for (const auto& test_case : test_cases) {
    SetPolicyScopesNeedingSignals(test_case.machine_scope,
                                  test_case.user_scope);

    EXPECT_CALL(*mock_user_delegate_, IsManagedUser())
        .Times(AnyNumber())
        .WillOnce(Return(test_case.managed_user));
    EXPECT_CALL(*mock_user_delegate_, IsAffiliated())
        .Times(AnyNumber())
        .WillOnce(Return(test_case.is_affiliated));

    EXPECT_EQ(permission_service_->ShouldCollectConsent(),
              test_case.should_collect_consent);
  }
}

// Tests that consent should be collected when a dependent policy is enabled on
// an unmanaged device.
TEST_P(UserPermissionServiceImplTest,
       ShouldCollectConsent_UnmanagedDevice_DependentPolicy) {
  SetUserAsCloudManaged();
  SetPolicyScopesNeedingSignals(/*machine_scope=*/false, /*user_scope*/ true);
  EXPECT_TRUE(permission_service_->ShouldCollectConsent());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
namespace {
constexpr GaiaId::Literal kUserGaiaId("some-gaia-id");
}  // namespace

// Tests CanUserCollectSignals with a missing user ID.
TEST_P(UserPermissionServiceImplTest, CanUserCollectSignals_EmptyUserId) {
  SetDeviceAsCloudManaged();

  UserContext user_context;
  EXPECT_EQ(permission_service_->CanUserCollectSignals(user_context),
            UserPermission::kMissingUser);
}

// Tests CanUserCollectSignals with a user ID that does not represent the
// current browser user.
TEST_P(UserPermissionServiceImplTest,
       CanUserCollectSignals_UserId_NotSameUser) {
  SetDeviceAsCloudManaged();

  UserContext user_context;
  user_context.user_id = kUserGaiaId;

  // Mock that it is not the same user.
  EXPECT_CALL(*mock_user_delegate_, IsSameUser(Eq(kUserGaiaId)))
      .WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanUserCollectSignals(user_context),
            UserPermission::kUnknownUser);
}

// Tests CanUserCollectSignals with a user ID that represents the browser user,
// but that user is not managed.
TEST_P(UserPermissionServiceImplTest, CanUserCollectSignals_User_NotManaged) {
  SetDeviceAsCloudManaged();

  UserContext user_context;
  user_context.user_id = kUserGaiaId;

  EXPECT_CALL(*mock_user_delegate_, IsSameUser(Eq(kUserGaiaId)))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanUserCollectSignals(user_context),
            UserPermission::kConsumerUser);
}

// Tests CanUserCollectSignals with a managed user ID but the browser is not
// managed and the user has not given consent.
TEST_P(UserPermissionServiceImplTest,
       CanUserCollectSignals_BrowserNotManaged_NoConsent) {
  SetUserAsCloudManaged();

  UserContext user_context;
  user_context.user_id = kUserGaiaId;

  EXPECT_CALL(*mock_user_delegate_, IsSameUser(Eq(kUserGaiaId)))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanUserCollectSignals(user_context),
            UserPermission::kMissingConsent);
}

// Tests CanUserCollectSignals with a managed user ID but the browser is not
// managed and the user has given consent.
TEST_P(UserPermissionServiceImplTest,
       CanUserCollectSignals_BrowserNotManaged_WithConsent) {
  SetUserAsCloudManaged();
  SetUserConsentGiven();

  UserContext user_context;
  user_context.user_id = kUserGaiaId;

  EXPECT_CALL(*mock_user_delegate_, IsSameUser(Eq(kUserGaiaId)))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanUserCollectSignals(user_context),
            UserPermission::kGranted);
}

// Tests CanUserCollectSignals with a managed user ID and the browser is
// managed, where the user is the same as the profile user but it is not
// affiliated with the browser's org.
TEST_P(UserPermissionServiceImplTest,
       CanUserCollectSignals_BrowserManaged_ProfileUser_Unaffiliated) {
  SetDeviceAsCloudManaged();

  UserContext user_context;
  user_context.user_id = kUserGaiaId;

  EXPECT_CALL(*mock_user_delegate_, IsSameUser(Eq(kUserGaiaId)))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanUserCollectSignals(user_context),
            UserPermission::kMissingConsent);
}

// Tests CanUserCollectSignals with a managed user ID and the browser is
// managed, where the user is the same as the profile user and it is affiliated
// with the browser's org.
TEST_P(UserPermissionServiceImplTest,
       CanUserCollectSignals_BrowserManaged_ProfileUser_Affiliated) {
  SetDeviceAsCloudManaged();

  UserContext user_context;
  user_context.user_id = kUserGaiaId;

  EXPECT_CALL(*mock_user_delegate_, IsSameUser(Eq(kUserGaiaId)))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanUserCollectSignals(user_context),
            UserPermission::kGranted);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX

// Tests `CanCollectUserScopedSignals()` when the profile user is not managed,
// even if consent is set.
TEST_P(UserPermissionServiceImplTest,
       CanCollectUserScopedSignals_UserNotManaged) {
  SetDeviceAsCloudManaged();
  SetPermanentUserConsentGiven();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kConsumerUser);
}

// Tests CanCollectUserScopedSignals when the user is managed on an unmanaged
// browser and has not granted consent.
TEST_P(UserPermissionServiceImplTest,
       CanCollectUserScopedSignals_BrowserNotManaged_NoConsent) {
  SetUserAsCloudManaged();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kMissingConsent);
}

// Tests CanCollectUserScopedSignals when the user is managed on an unmanaged
// browser and has granted consent.
TEST_P(UserPermissionServiceImplTest,
       CanCollectUserScopedSignals_BrowserNotManaged_WithConsent) {
  SetUserAsCloudManaged();
  SetPermanentUserConsentGiven();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kGranted);
}

// Tests CanCollectUserScopedSignals when the browser is cloud-managed, the user
// is unaffiliated without consent, and a machine-scope policy needs signals:
// unlike CanCollectSignals(), user-scoped collection must remain denied.
TEST_P(
    UserPermissionServiceImplTest,
    CanCollectUserScopedSignals_BrowserManaged_Unaffiliated_MachinePolicyDoesNotGrant) {
  SetDeviceAsCloudManaged();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated())
      .WillRepeatedly(Return(false));
  SetPolicyScopesNeedingSignals(/*machine_scope=*/true, /*user_scope=*/false);

  EXPECT_EQ(permission_service_->CanCollectSignals(), UserPermission::kGranted);
  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kMissingConsent);
}

// Tests CanCollectUserScopedSignals when the browser is cloud-managed and the
// managed user is unaffiliated, but has granted explicit consent.
TEST_P(UserPermissionServiceImplTest,
       CanCollectUserScopedSignals_BrowserManaged_Unaffiliated_WithConsent) {
  SetDeviceAsCloudManaged();
  SetUserConsentGiven();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kGranted);
}

// Tests CanCollectUserScopedSignals when the browser is cloud-managed and the
// managed user is affiliated without explicit consent.
TEST_P(UserPermissionServiceImplTest,
       CanCollectUserScopedSignals_BrowserManaged_Affiliated) {
  SetDeviceAsCloudManaged();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kGranted);
}

// Tests that signals can be collected if the user has already given their
// consent.
TEST_P(UserPermissionServiceImplTest, CanCollectSignals_AlreadyConsented) {
  SetUserConsentGiven();
  EXPECT_EQ(permission_service_->CanCollectSignals(), UserPermission::kGranted);
}
TEST_P(UserPermissionServiceImplTest, CanCollectSignals_PermanentConsent) {
  SetPermanentUserConsentGiven();
  EXPECT_EQ(permission_service_->CanCollectSignals(), UserPermission::kGranted);
}

// Tests that consent is required before allowing to collect signals from an
// unmanaged browser.
TEST_P(UserPermissionServiceImplTest, CanCollectSignals_BrowserNotManaged) {
  SetUserAsCloudManaged();
  EXPECT_EQ(permission_service_->CanCollectSignals(),
            UserPermission::kMissingConsent);
}

// Tests that signals can be collected when on a managed browser in an unmanaged
// profile.
TEST_P(UserPermissionServiceImplTest,
       CanCollectSignals_BrowserManaged_UnmanagedUser) {
  SetDeviceAsCloudManaged();

  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanCollectSignals(), UserPermission::kGranted);
}

// Tests that signals can be collected when on a managed browser in an
// affiliated profile.
TEST_P(UserPermissionServiceImplTest,
       CanCollectSignals_BrowserManaged_AffiliatedUser) {
  SetDeviceAsCloudManaged();

  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanCollectSignals(), UserPermission::kGranted);
}

struct UnaffiliatedUserTestCase {
  bool machine_scope = false;
  bool user_scope = false;
  bool can_collect = false;
};

// Tests whether signals can be collected in various unaffiliated context
// use-cases.
TEST_P(UserPermissionServiceImplTest,
       CanCollectSignals_BrowserManaged_UnaffiliatedUser) {
  SetDeviceAsCloudManaged();

  const std::array<UnaffiliatedUserTestCase, 4> test_cases = {
      UnaffiliatedUserTestCase{/*machine_scope=*/false, /*user_scope=*/false,
                               /*can_collect=*/false},
      UnaffiliatedUserTestCase{/*machine_scope=*/false, /*user_scope=*/true,
                               /*can_collect=*/false},
      UnaffiliatedUserTestCase{/*machine_scope=*/true, /*user_scope=*/false,
                               /*can_collect=*/true},
      UnaffiliatedUserTestCase{/*machine_scope=*/true, /*user_scope=*/true,
                               /*can_collect=*/false},
  };

  for (const auto& test_case : test_cases) {
    EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
    EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(false));

    SetPolicyScopesNeedingSignals(test_case.machine_scope,
                                  test_case.user_scope);

    EXPECT_EQ(permission_service_->CanCollectSignals(),
              test_case.can_collect ? UserPermission::kGranted
                                    : UserPermission::kMissingConsent);
  }
}

// Tests that consent is required before allowing to collect reporting signals
// from an unmanaged browser.
TEST_P(UserPermissionServiceImplTest,
       CanCollectReportSignals_BrowserNotManaged) {
  SetUserAsCloudManaged();
  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kMissingConsent);
}

// Tests that reporting signals cannot be collected when on a managed browser in
// an unmanaged profile.
TEST_P(UserPermissionServiceImplTest,
       CanCollectReportSignals_BrowserManaged_UnmanagedUser) {
  SetDeviceAsCloudManaged();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kMissingConsent);
}

// Tests that reporting signals can be collected when on a managed browser in an
// affiliated profile.
TEST_P(UserPermissionServiceImplTest,
       CanCollectReportSignals_BrowserManaged_AffiliatedUser) {
  SetDeviceAsCloudManaged();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(true));

  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kGranted);
}

// Tests that reporting signals cannot be collected without consent when on a
// managed browser in an unaffiliated profile.
TEST_P(UserPermissionServiceImplTest,
       CanCollectReportSignals_BrowserManaged_UnaffiliatedUser) {
  SetDeviceAsCloudManaged();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kMissingConsent);
}

#if !BUILDFLAG(IS_ANDROID)
// Tests that user consent does not grant access to reporting signals on
// non-Android platforms.
TEST_P(UserPermissionServiceImplTest,
       CanCollectReportSignals_AlreadyConsented) {
  SetUserConsentGiven();
  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kMissingConsent);
}

TEST_P(UserPermissionServiceImplTest,
       CanCollectReportSignals_PermanentConsent) {
  SetPermanentUserConsentGiven();
  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kMissingConsent);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// Tests that, on Android, only the consent given by the primary account is
// taken into account, and that it grants access to both signals and reporting
// signals.
TEST_P(UserPermissionServiceImplTest, Android_PrimaryAccountConsent) {
  SetUserAsCloudManaged();
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser())
      .WillRepeatedly(Return(true));

  SetAccountConsentGiven(kOtherGaiaId);
  EXPECT_FALSE(permission_service_->HasUserConsented());
  EXPECT_EQ(permission_service_->CanCollectSignals(),
            UserPermission::kMissingConsent);
  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kMissingConsent);
  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kMissingConsent);

  SetAccountConsentGiven(kPrimaryGaiaId);
  EXPECT_TRUE(permission_service_->HasUserConsented());
  EXPECT_FALSE(permission_service_->ShouldCollectConsent());
  EXPECT_EQ(permission_service_->CanCollectSignals(), UserPermission::kGranted);
  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kGranted);
  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kGranted);
}

// Tests that, on Android, consent is considered missing when there is no
// primary account, even if a previous primary account had given consent.
TEST_P(UserPermissionServiceImplTest, Android_NoPrimaryAccount) {
  SetUserAsCloudManaged();
  SetAccountConsentGiven(kPrimaryGaiaId);
  EXPECT_CALL(*mock_user_delegate_, IsManagedUser())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_user_delegate_, GetPrimaryAccountGaiaId())
      .WillRepeatedly(Return(GaiaId()));

  EXPECT_FALSE(permission_service_->HasUserConsented());
  EXPECT_EQ(permission_service_->CanCollectSignals(),
            UserPermission::kMissingConsent);
  EXPECT_EQ(permission_service_->CanCollectUserScopedSignals(),
            UserPermission::kMissingConsent);
  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kMissingConsent);
}

// Tests that, on Android, primary account consent grants access to reporting
// signals on a cloud-managed device where the user is unaffiliated.
TEST_P(UserPermissionServiceImplTest,
       CanCollectReportSignals_Android_ManagedDeviceUnaffiliated) {
  SetDeviceAsCloudManaged();
  SetAccountConsentGiven(kPrimaryGaiaId);

  EXPECT_CALL(*mock_user_delegate_, IsManagedUser()).WillOnce(Return(true));
  EXPECT_CALL(*mock_user_delegate_, IsAffiliated()).WillOnce(Return(false));

  EXPECT_EQ(permission_service_->CanCollectReportSignals(),
            UserPermission::kGranted);
}
#endif  // BUILDFLAG(IS_ANDROID)

INSTANTIATE_TEST_SUITE_P(, UserPermissionServiceImplTest, testing::Bool());

}  // namespace device_signals
