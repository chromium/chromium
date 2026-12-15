// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/signin/profile_management_disclaimer_service.h"

#include <atomic>
#include <memory>
#include <string>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/json/values_util.h"
#include "base/metrics/field_trial_params.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_mock_time_message_loop_task_runner.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "build/build_config.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/enterprise/signin/enterprise_signin_prefs.h"
#include "chrome/browser/enterprise/signin/profile_management_disclaimer_service_factory.h"
#include "chrome/browser/enterprise/signin/signals_disclaimer_metrics.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service_factory.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service_test_util.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/webui/signin/managed_user_profile_notice_handler.h"
#include "chrome/browser/ui/webui/signin/managed_user_profile_notice_ui.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/profile_waiter.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/browser/cloud/user_cloud_management_status_fetcher.h"
#include "components/policy/core/browser/signin/profile_separation_policies.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_mutator.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/core_account_id.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {
signin::IdentityManager* GetIdentityManager(Profile* profile) {
  return IdentityManagerFactory::GetForProfile(profile);
}
}  // namespace

enum class ManagedProfileCreationResult {
  kNull,
  kExistingProfile,
  kNewProfile
};

// The test is going to be defined by these params that should be
// self-explanatory.
struct ManagementDisclaimerTestParam {
  std::string test_name;
  // Preconditions:
  std::optional<signin::SigninChoice> user_choice;
  policy::ProfileSeparationPolicies policies;
  bool is_managed;

  // Expectations:
  ManagedProfileCreationResult expected_profile_result;
  bool expected_management_accepted;
  bool expected_primary_account;
  bool expected_refresh_token;
  // Whether the disclaimer flow reports that profile separation is enforced by
  // policy (second argument of the completion callback).
  bool expected_profile_creation_required_by_policy;
};

const ManagementDisclaimerTestParam kManagementDisclaimerTestParams[] = {
    // - Not managed
    {
        .test_name = "NotManaged_NoPolicies_NewProfile",
        .user_choice = std::nullopt,
        .policies = policy::ProfileSeparationPolicies(),
        .is_managed = false,

        .expected_profile_result =
            ManagedProfileCreationResult::kExistingProfile,
        .expected_management_accepted = false,
        .expected_primary_account = true,
        .expected_refresh_token = true,
        .expected_profile_creation_required_by_policy = false,
    },
    // - Managed
    // - No policies
    // - User choice: New profile
    {
        .test_name = "Managed_NoPolicies_NewProfile",
        .user_choice = signin::SIGNIN_CHOICE_NEW_PROFILE,
        .policies = policy::ProfileSeparationPolicies(),
        .is_managed = true,

        .expected_profile_result = ManagedProfileCreationResult::kNewProfile,
        .expected_management_accepted = true,
        .expected_primary_account = true,
        .expected_refresh_token = true,
        .expected_profile_creation_required_by_policy = false,
    },
    // - Managed
    // - Profile creation is enforced by policy
    // - User choice: New profile
    {
        .test_name = "Managed_EnforcedByPolicy_NewProfile",
        .user_choice = signin::SIGNIN_CHOICE_NEW_PROFILE,
        .policies = policy::ProfileSeparationPolicies(
            /*profile_separation_settings=*/policy::ProfileSeparationSettings::
                ENFORCED,
            /*profile_separation_data_migration_settings=*/std::nullopt),
        .is_managed = true,

        .expected_profile_result = ManagedProfileCreationResult::kNewProfile,
        .expected_management_accepted = true,
        .expected_primary_account = true,
        .expected_refresh_token = true,
        .expected_profile_creation_required_by_policy = true,
    },
    // - Managed
    // - No policies
    // - User choice: Convert to managed profile
    {
        .test_name = "Managed_NoPolicies_Continue",
        .user_choice = signin::SIGNIN_CHOICE_CONTINUE,
        .policies = policy::ProfileSeparationPolicies(),
        .is_managed = true,

        .expected_profile_result =
            ManagedProfileCreationResult::kExistingProfile,
        .expected_management_accepted = true,
        .expected_primary_account = true,
        .expected_refresh_token = true,
        .expected_profile_creation_required_by_policy = false,
    },
    // - Managed
    // - Profile creation is enforced by policy
    // - User choice: Convert to managed profile
    {
        .test_name = "Managed_EnforcedByPolicy_Continue",
        .user_choice = signin::SIGNIN_CHOICE_CONTINUE,
        .policies = policy::ProfileSeparationPolicies(
            /*profile_separation_settings=*/policy::ProfileSeparationSettings::
                ENFORCED,
            /*profile_separation_data_migration_settings=*/std::nullopt),
        .is_managed = true,

        .expected_profile_result =
            ManagedProfileCreationResult::kExistingProfile,
        .expected_management_accepted = true,
        .expected_primary_account = true,
        .expected_refresh_token = true,
        .expected_profile_creation_required_by_policy = true,
    },
    // - Managed
    // - No policies
    // - User choice: Cancel
    {
        .test_name = "Managed_NoPolicies_Cancel",
        .user_choice = signin::SIGNIN_CHOICE_CANCEL,
        .policies = policy::ProfileSeparationPolicies(),
        .is_managed = true,

        .expected_profile_result = ManagedProfileCreationResult::kNull,
        .expected_management_accepted = false,
        .expected_primary_account = false,
        .expected_refresh_token = true,
        .expected_profile_creation_required_by_policy = false,
    },
    // - Managed
    // - Profile creation is enforced by policy
    // - User choice: Cancel
    {
        .test_name = "Managed_EnforcedByPolicy_Cancel",
        .user_choice = signin::SIGNIN_CHOICE_CANCEL,
        .policies = policy::ProfileSeparationPolicies(
            /*profile_separation_settings=*/policy::ProfileSeparationSettings::
                ENFORCED,
            /*profile_separation_data_migration_settings=*/std::nullopt),
        .is_managed = true,

        .expected_profile_result = ManagedProfileCreationResult::kNull,
        .expected_management_accepted = false,
        .expected_primary_account = false,
        .expected_refresh_token = false,
        .expected_profile_creation_required_by_policy = true,
    },
    // - Managed
    // - No policies
    // - No User choice
    {
        .test_name = "Managed_NoPolicies_Dismiss",
        .user_choice = std::nullopt,
        .policies = policy::ProfileSeparationPolicies(),
        .is_managed = true,

        .expected_profile_result = ManagedProfileCreationResult::kNull,
        .expected_management_accepted = false,
        .expected_primary_account = false,
        .expected_refresh_token = true,
        .expected_profile_creation_required_by_policy = false,
    },
    // - Managed
    // - Profile creation is enforced by policy
    // - No User choice
    {
        .test_name = "Managed_EnforcedByPolicy_Dismiss",
        .user_choice = std::nullopt,
        .policies = policy::ProfileSeparationPolicies(
            /*profile_separation_settings=*/policy::ProfileSeparationSettings::
                ENFORCED,
            /*profile_separation_data_migration_settings=*/std::nullopt),
        .is_managed = true,

        .expected_profile_result = ManagedProfileCreationResult::kNull,
        .expected_management_accepted = false,
        .expected_primary_account = false,
        .expected_refresh_token = false,
        .expected_profile_creation_required_by_policy = true,
    },
};

class ProfileManagementDisclaimerServiceBrowserFocusBrowserTest
    : public SigninBrowserTestBase,
      public testing::WithParamInterface<ManagementDisclaimerTestParam> {
 public:
  ProfileManagementDisclaimerServiceBrowserFocusBrowserTest()
      : SigninBrowserTestBase(/*use_main_profile=*/true) {}

  void SetUpInProcessBrowserTestFixture() override {
    SigninBrowserTestBase::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ProfileManagementDisclaimerServiceBrowserFocusBrowserTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);

    policy::UserPolicySigninServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            GetParam().is_managed
                ? &policy::FakeUserPolicySigninService::BuildForEnterprise
                : &policy::FakeUserPolicySigninService::Build));

    // Clear the previous cookie responses (if any) before using it for a new
    // profile (as test_url_loader_factory() is shared across profiles).
    test_url_loader_factory()->ClearResponses();
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     test_url_loader_factory()));
  }

  AccountInfo MakeValidPrimaryAccountInfoAvailableAndUpdate(
      const std::string& email,
      const std::string& hosted_domain) {
    AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
        email, signin::ConsentLevel::kSignin);
    // Fill the account info, in particular for the hosted_domain field.
    account_info = AccountInfo::Builder(account_info)
                       .SetFullName("fullname")
                       .SetGivenName("givenname")
                       .SetHostedDomain(hosted_domain)
                       .SetLocale("en")
                       .SetAvatarUrl("https://example.com")
                       .Build();

    AccountCapabilitiesTestMutator mutator(&account_info);
    bool is_managed = !hosted_domain.empty();
    mutator.set_is_subject_to_enterprise_features(is_managed);

    identity_test_env()->UpdateAccountInfoForAccount(account_info);
    return account_info;
  }

  ProfileManagementDisclaimerService* GetDisclaimerService() {
    return ProfileManagementDisclaimerServiceFactory::GetForProfile(
        GetProfile());
  }

  void ReplaceCurrentBrowserWithNewOne() {
    BrowserWindowInterface* const old_browser = browser();
    BrowserWindowInterface* const new_browser =
        CreateBrowser(old_browser->GetProfile());
    SetBrowser(new_browser);
    CloseBrowserSynchronously(old_browser);
    ui_test_utils::WaitForBrowserSetLastActive(new_browser);
    ASSERT_EQ(browser(), new_browser);
  }

 private:
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_P(
    ProfileManagementDisclaimerServiceBrowserFocusBrowserTest,
    Test) {
  auto* disclaimer_service = GetDisclaimerService();

  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      GetParam().policies);
  if (GetParam().user_choice.has_value()) {
    disclaimer_service->SetUserChoiceForTesting(GetParam().user_choice.value());
  }

  auto resetter = disclaimer_service->DisableManagementDisclaimerUntilReset();
  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate(
          "bob@example.com",
          GetParam().is_managed ? "example.com" : std::string());
  base::RunLoop().RunUntilIdle();
  std::move(resetter).RunAndReset();

  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(
      identity_manager()
          ->FindExtendedAccountInfo(primary_account_info.GetCoreAccountInfo())
          .IsManaged(),
      signin::TriboolFromBool(GetParam().is_managed));
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));

  base::test::TestFuture<Profile*, bool> future;
  disclaimer_service->AddCallbackForTesting(future.GetCallback());

  // Create a new browser to trigger the profile management disclaimer.
  ReplaceCurrentBrowserWithNewOne();

  auto* signin_view_controller = SigninViewController::From(browser());
  if (!GetParam().is_managed) {
    ASSERT_TRUE(future.Wait());
    EXPECT_EQ(future.Get<Profile*>(), nullptr);
    EXPECT_EQ(future.Get<bool>(),
              GetParam().expected_profile_creation_required_by_policy);
    ASSERT_FALSE(signin_view_controller->ShowsModalDialog());
    ASSERT_TRUE(
        identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
    return;
  }

  if (!GetParam().user_choice.has_value()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return signin_view_controller->ShowsModalDialog(); }));

    // Dismiss the dialog without any user choice.
    signin_view_controller->CloseModalSignin();
  }

  ASSERT_TRUE(future.Wait());
  // The result must come from the disclaimer flow that the browser focus
  // started, which evaluated the profile separation policies. A flow that
  // times out waiting for account info resets before evaluating them and
  // reports `false`.
  EXPECT_EQ(future.Get<bool>(),
            GetParam().expected_profile_creation_required_by_policy);
  Profile* new_profile = future.Get<Profile*>();

  Profile* verify_profile = nullptr;
  switch (GetParam().expected_profile_result) {
    case ManagedProfileCreationResult::kNull:
      EXPECT_EQ(new_profile, nullptr);
      verify_profile = GetProfile();
      break;
    case ManagedProfileCreationResult::kExistingProfile:
      EXPECT_EQ(new_profile, GetProfile());
      verify_profile = GetProfile();
      break;
    case ManagedProfileCreationResult::kNewProfile:
      EXPECT_NE(new_profile, GetProfile());
      verify_profile = new_profile;
      break;
  }

  EXPECT_EQ(enterprise_util::UserAcceptedAccountManagement(verify_profile),
            GetParam().expected_management_accepted);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetIdentityManager(verify_profile)
               ->HasAccountWithRefreshToken(
                   primary_account_info.GetAccountId()) ==
           GetParam().expected_refresh_token;
  }));

  if (verify_profile != GetProfile()) {
    EXPECT_EQ(GetIdentityManager(verify_profile)
                  ->HasPrimaryAccount(signin::ConsentLevel::kSignin),
              GetParam().expected_primary_account);
  }

  // Also check the source profile if a new one was created.
  if (GetParam().expected_profile_result ==
      ManagedProfileCreationResult::kNewProfile) {
    EXPECT_FALSE(
        identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
    EXPECT_FALSE(identity_manager()->HasAccountWithRefreshToken(
        primary_account_info.GetAccountId()));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ProfileManagementDisclaimerServiceBrowserFocusBrowserTest,
    testing::ValuesIn(kManagementDisclaimerTestParams),
    [](const auto& info) { return info.param.test_name; });

class ProfileManagementDisclaimerServiceSigninBrowserTest
    : public SigninBrowserTestBase,
      public testing::WithParamInterface<ManagementDisclaimerTestParam> {
 public:
  ProfileManagementDisclaimerServiceSigninBrowserTest()
      : SigninBrowserTestBase(/*use_main_profile=*/true) {}

  void SetUpInProcessBrowserTestFixture() override {
    SigninBrowserTestBase::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ProfileManagementDisclaimerServiceSigninBrowserTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);

    policy::UserPolicySigninServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            GetParam().is_managed
                ? &policy::FakeUserPolicySigninService::BuildForEnterprise
                : &policy::FakeUserPolicySigninService::Build));

    // Clear the previous cookie responses (if any) before using it for a new
    // profile (as test_url_loader_factory() is shared across profiles).
    test_url_loader_factory()->ClearResponses();
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     test_url_loader_factory()));
  }

  AccountInfo MakeValidPrimaryAccountInfoAvailableAndUpdate(
      const std::string& email,
      const std::string& hosted_domain) {
    AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
        email, signin::ConsentLevel::kSignin);
    return MakeValidAccountInfoForAccount(std::move(account_info),
                                          hosted_domain);
  }

  AccountInfo MakeValidAccountInfoForAccount(AccountInfo&& account_info,
                                             const std::string& hosted_domain) {
    // Fill the account info, in particular for the hosted_domain field.
    account_info = AccountInfo::Builder(account_info)
                       .SetFullName("fullname")
                       .SetGivenName("givenname")
                       .SetHostedDomain(hosted_domain)
                       .SetLocale("en")
                       .SetAvatarUrl("https://example.com")
                       .Build();

    AccountCapabilitiesTestMutator mutator(&account_info);
    bool is_managed = !hosted_domain.empty();
    mutator.set_is_subject_to_enterprise_features(is_managed);

    identity_test_env()->UpdateAccountInfoForAccount(account_info);
    return account_info;
  }

  ProfileManagementDisclaimerService* GetDisclaimerService() {
    return ProfileManagementDisclaimerServiceFactory::GetForProfile(
        GetProfile());
  }

 private:
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_P(ProfileManagementDisclaimerServiceSigninBrowserTest,
                       Test) {
  auto* disclaimer_service = GetDisclaimerService();

  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      GetParam().policies);
  if (GetParam().user_choice.has_value()) {
    disclaimer_service->SetUserChoiceForTesting(GetParam().user_choice.value());
  }

  // No disclaimer should be shown while the profile is not signed in.
  ASSERT_TRUE(disclaimer_service->GetAccountBeingConsideredForManagementIfAny()
                  .empty());
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));

  // Set primary account with no extended info.
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);

  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(disclaimer_service->GetAccountBeingConsideredForManagementIfAny(),
            primary_account_info.GetAccountId());

  primary_account_info = MakeValidAccountInfoForAccount(
      std::move(primary_account_info),
      GetParam().is_managed ? "example.com" : std::string());
  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(
      identity_manager()
          ->FindExtendedAccountInfo(primary_account_info.GetCoreAccountInfo())
          .IsManaged(),
      signin::TriboolFromBool(GetParam().is_managed));
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));

  Profile* new_profile = nullptr;

  auto* signin_view_controller = SigninViewController::From(browser());

  if (GetParam().user_choice.has_value()) {
    base::test::TestFuture<Profile*, bool> future;
    disclaimer_service->EnsureManagedProfileForAccount(
        primary_account_info.GetAccountId(),
        signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
        future.GetCallback());
    ASSERT_TRUE(future.Wait());
    new_profile = future.Get<Profile*>();
  }

  if (!GetParam().is_managed) {
    base::RunLoop().RunUntilIdle();
    ASSERT_FALSE(signin_view_controller->ShowsModalDialog());
    ASSERT_TRUE(
        identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
    return;
  }

  if (!GetParam().user_choice.has_value()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return signin_view_controller->ShowsModalDialog(); }));

    // Dismiss the dialog without any user choice.
    signin_view_controller->CloseModalSignin();
  }

  Profile* verify_profile = nullptr;
  switch (GetParam().expected_profile_result) {
    case ManagedProfileCreationResult::kNull:
      EXPECT_EQ(new_profile, nullptr);
      verify_profile = GetProfile();
      break;
    case ManagedProfileCreationResult::kExistingProfile:
      EXPECT_EQ(new_profile, GetProfile());
      verify_profile = GetProfile();
      break;
    case ManagedProfileCreationResult::kNewProfile:
      EXPECT_NE(new_profile, GetProfile());
      verify_profile = new_profile;
      break;
  }

  EXPECT_EQ(enterprise_util::UserAcceptedAccountManagement(verify_profile),
            GetParam().expected_management_accepted);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetIdentityManager(verify_profile)
               ->HasAccountWithRefreshToken(
                   primary_account_info.GetAccountId()) ==
           GetParam().expected_refresh_token;
  }));

  if (verify_profile != GetProfile()) {
    EXPECT_EQ(GetIdentityManager(verify_profile)
                  ->HasPrimaryAccount(signin::ConsentLevel::kSignin),
              GetParam().expected_primary_account);
  }

  // Also check the source profile if a new one was created.
  if (GetParam().expected_profile_result ==
      ManagedProfileCreationResult::kNewProfile) {
    EXPECT_FALSE(
        identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
    EXPECT_FALSE(identity_manager()->HasAccountWithRefreshToken(
        primary_account_info.GetAccountId()));
  }
}

INSTANTIATE_TEST_SUITE_P(,
                         ProfileManagementDisclaimerServiceSigninBrowserTest,
                         testing::ValuesIn(kManagementDisclaimerTestParams),
                         [](const auto& info) { return info.param.test_name; });

class ProfileManagementDisclaimerServiceBrowserTest
    : public SigninBrowserTestBase {
 public:
  ProfileManagementDisclaimerServiceBrowserTest()
      : SigninBrowserTestBase(/*use_main_profile=*/true) {}

  void SetUpInProcessBrowserTestFixture() override {
    SigninBrowserTestBase::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ProfileManagementDisclaimerServiceBrowserTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);

    policy::UserPolicySigninServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(
                     &policy::FakeUserPolicySigninService::BuildForEnterprise));

    // Clear the previous cookie responses (if any) before using it for a new
    // profile (as test_url_loader_factory() is shared across profiles).
    test_url_loader_factory()->ClearResponses();
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     test_url_loader_factory()));
  }

  AccountInfo MakeValidAccountInfoForAccount(const std::string& email,
                                             const std::string& hosted_domain) {
    AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
    // Fill the account info, in particular for the hosted_domain field.
    account_info = AccountInfo::Builder(account_info)
                       .SetFullName("fullname")
                       .SetGivenName("givenname")
                       .SetHostedDomain(hosted_domain)
                       .SetLocale("en")
                       .SetAvatarUrl("https://example.com")
                       .Build();

    AccountCapabilitiesTestMutator mutator(&account_info);
    bool is_managed = !hosted_domain.empty();
    mutator.set_is_subject_to_enterprise_features(is_managed);

    identity_test_env()->UpdateAccountInfoForAccount(account_info);
    return account_info;
  }

  AccountInfo MakeValidPrimaryAccountInfoAvailableAndUpdate(
      const std::string& email,
      const std::string& hosted_domain) {
    AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
        email, signin::ConsentLevel::kSignin);
    // Fill the account info, in particular for the hosted_domain field.
    account_info = AccountInfo::Builder(account_info)
                       .SetFullName("fullname")
                       .SetGivenName("givenname")
                       .SetHostedDomain(hosted_domain)
                       .SetLocale("en")
                       .SetAvatarUrl("https://example.com")
                       .Build();

    AccountCapabilitiesTestMutator mutator(&account_info);
    bool is_managed = !hosted_domain.empty();
    mutator.set_is_subject_to_enterprise_features(is_managed);

    identity_test_env()->UpdateAccountInfoForAccount(account_info);
    return account_info;
  }

  ProfileManagementDisclaimerService* GetDisclaimerService() {
    return ProfileManagementDisclaimerServiceFactory::GetForProfile(
        GetProfile());
  }

  static base::Time GetMockTime() { return fake_time_; }
  static void SetMockTime(base::Time time) { fake_time_ = time; }

 private:
  base::CallbackListSubscription create_services_subscription_;
  static base::Time fake_time_;
};

base::Time ProfileManagementDisclaimerServiceBrowserTest::fake_time_;

IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceBrowserTest,
                       SuccessCaching) {
  auto* disclaimer_service = GetDisclaimerService();

  // User first cancels the disclaimer.
  disclaimer_service->SetUserChoiceForTesting(
      signin::SigninChoice::SIGNIN_CHOICE_CANCEL);
  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies());

  // Here the disclaimer is shown and PolicyFetchTracker::RegisterForPolicy()
  // should be called. This should cache the dm token and the client id.
  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");
  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
  SigninPrefs signin_prefs(*GetProfile()->GetPrefs());
  // There should be no failure info in the pref since the registration
  // succeeded.
  ASSERT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());

  // Update the dm token and the client id to empty, this should be ignored
  // because of the caching logic.
  static_cast<policy::FakeUserPolicySigninService*>(
      policy::UserPolicySigninServiceFactory::GetForProfile(GetProfile()))
      ->UpdateDMTokenAndClientId("", "");

  // User then accepts the disclaimer.
  disclaimer_service->SetUserChoiceForTesting(
      signin::SigninChoice::SIGNIN_CHOICE_CONTINUE);
  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies());

  // Here the caching logic should be triggered. Without the caching logic, the
  // PolicyFetchTracker::RegisterForPolicy() would be called again and a crash
  // would happen.
  disclaimer_service->EnsureManagedProfileForAccount(
      primary_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
      base::DoNothing());

  // There should be no failure info in the pref since the registration
  // succeeded because the result was cached.
  ASSERT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());

  base::test::TestFuture<Profile*, bool> future;
  disclaimer_service->EnsureManagedProfileForAccount(
      primary_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
      future.GetCallback());
  ASSERT_TRUE(future.Wait());
  Profile* new_profile = future.Get<Profile*>();
  ASSERT_EQ(new_profile, GetProfile());

  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(
      identity_manager()
          ->FindExtendedAccountInfo(primary_account_info.GetCoreAccountInfo())
          .IsManaged(),
      signin::TriboolFromBool(true));
  ASSERT_TRUE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
  // There should be no failure info in the pref since the registration
  // succeeded because the result was cached.
  ASSERT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());
}

IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceBrowserTest,
                       CachingFirstFailureRetry) {
  SetMockTime(base::Time::Now());
  base::subtle::ScopedTimeClockOverrides time_override(
      &GetMockTime,  // Override for base::Time::Now()
      nullptr,       // No override for base::TimeTicks::Now()
      nullptr        // No override for base::ThreadTicks::Now()
  );
  auto* disclaimer_service = GetDisclaimerService();

  // User accepts the disclaimer.
  disclaimer_service->SetUserChoiceForTesting(
      signin::SigninChoice::SIGNIN_CHOICE_CONTINUE);
  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies());

  // Ensure registration fails.
  static_cast<policy::FakeUserPolicySigninService*>(
      policy::UserPolicySigninServiceFactory::GetForProfile(GetProfile()))
      ->UpdateDMTokenAndClientId("", "");

  // This should trigger the failure to register.
  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));

  SigninPrefs signin_prefs(*GetProfile()->GetPrefs());
  // The failure info should be in the pref since the registration failed.
  ASSERT_TRUE(signin_prefs
                  .GetPolicyDisclaimerLastRegistrationFailureTime(
                      primary_account_info.GetGaiaId())
                  .has_value());
  ASSERT_EQ(signin_prefs
                .GetPolicyDisclaimerLastRegistrationFailureTime(
                    primary_account_info.GetGaiaId())
                .value(),
            base::Time::Now());

  // Update the dm token and the client id to non-empty, this should be ignored
  // because of the caching logic.
  static_cast<policy::FakeUserPolicySigninService*>(
      policy::UserPolicySigninServiceFactory::GetForProfile(GetProfile()))
      ->UpdateDMTokenAndClientId("dm_token", "client_id");
  // We still have the first failure and we have not passed the retry delay, so
  // the disclaimer should not be shown.
  {
    base::test::TestFuture<Profile*, bool> future;
    disclaimer_service->EnsureManagedProfileForAccount(
        primary_account_info.GetAccountId(),
        signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
        future.GetCallback());
    ASSERT_TRUE(future.Wait());
    Profile* new_profile = future.Get<Profile*>();
    ASSERT_FALSE(new_profile);
    ASSERT_TRUE(
        identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
    // The failure info should be in the pref since the registration failed and
    // the delay has not passed yet.
    ASSERT_TRUE(signin_prefs
                    .GetPolicyDisclaimerLastRegistrationFailureTime(
                        primary_account_info.GetGaiaId())
                    .has_value());
    ASSERT_EQ(signin_prefs
                  .GetPolicyDisclaimerLastRegistrationFailureTime(
                      primary_account_info.GetGaiaId())
                  .value(),
              base::Time::Now());
  }

  // Move the time to pass the retry delay.
  SetMockTime(
      base::Time::Now() +
      ProfileManagementDisclaimerService::kPolicyRegistrationRetryDelay +
      base::Seconds(1));

  // Here the registration should be retried since the delay passed with the
  // good dm token and client id. The disclaimer should be shown.
  base::test::TestFuture<Profile*, bool> future;
  disclaimer_service->EnsureManagedProfileForAccount(
      primary_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
      future.GetCallback());
  ASSERT_TRUE(future.Wait());
  Profile* new_profile = future.Get<Profile*>();
  ASSERT_EQ(new_profile, GetProfile());

  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(
      identity_manager()
          ->FindExtendedAccountInfo(primary_account_info.GetCoreAccountInfo())
          .IsManaged(),
      signin::TriboolFromBool(true));
  ASSERT_TRUE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
  // There should be no failure info in the pref since the registration
  // succeeded because the result was cached.
  ASSERT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());
}

// Regression test for crbug.com/449662629. It is possible for the disclaimer to
// be disabled while waiting for the policy registration to complete. In this
// case, it should not crash.
IN_PROC_BROWSER_TEST_F(
    ProfileManagementDisclaimerServiceBrowserTest,
    ManagementDisclaimerDisabledWhileWaitingForPolicyRegistration) {
  SetMockTime(base::Time::Now());
  base::subtle::ScopedTimeClockOverrides time_override(
      &GetMockTime,  // Override for base::Time::Now()
      nullptr,       // No override for base::TimeTicks::Now()
      nullptr        // No override for base::ThreadTicks::Now()
  );
  auto* disclaimer_service = GetDisclaimerService();

  // User accepts the disclaimer.
  disclaimer_service->SetUserChoiceForTesting(
      signin::SigninChoice::SIGNIN_CHOICE_CONTINUE);
  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies());

  // Ensure registration fails.
  static_cast<policy::FakeUserPolicySigninService*>(
      policy::UserPolicySigninServiceFactory::GetForProfile(GetProfile()))
      ->UpdateDMTokenAndClientId("", "");

  // This should trigger the failure to register.
  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));

  SigninPrefs signin_prefs(*GetProfile()->GetPrefs());
  // The failure info should be in the pref since the registration failed.
  ASSERT_TRUE(signin_prefs
                  .GetPolicyDisclaimerLastRegistrationFailureTime(
                      primary_account_info.GetGaiaId())
                  .has_value());
  ASSERT_EQ(signin_prefs
                .GetPolicyDisclaimerLastRegistrationFailureTime(
                    primary_account_info.GetGaiaId())
                .value(),
            base::Time::Now());

  // Move the time to pass the retry delay.
  SetMockTime(
      base::Time::Now() +
      ProfileManagementDisclaimerService::kPolicyRegistrationRetryDelay +
      base::Seconds(1));

  {
    base::test::TestFuture<Profile*, bool> future;
    disclaimer_service->EnsureManagedProfileForAccount(
        primary_account_info.GetAccountId(),
        signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
        future.GetCallback());

    // Disable the management disclaimer while waiting for the policy
    // registration to complete.
    auto resetter = disclaimer_service->DisableManagementDisclaimerUntilReset();
    ASSERT_TRUE(future.Wait());
    Profile* new_profile = future.Get<Profile*>();
    ASSERT_FALSE(new_profile);
  }
  {
    // Here there should be no crash
    base::test::TestFuture<Profile*, bool> future;
    disclaimer_service->EnsureManagedProfileForAccount(
        primary_account_info.GetAccountId(),
        signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
        future.GetCallback());
    ASSERT_TRUE(future.Wait());
    Profile* new_profile = future.Get<Profile*>();
    ASSERT_FALSE(new_profile);
  }
}

// Regression test for crbug.com/449662629. It is possible for the disclaimer to
// be disabled while waiting for the policy registration to complete. In this
// case, it should not crash.
IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceBrowserTest,
                       BrowserSigninDisabledProfileSeparationSuggested) {
  auto* disclaimer_service = GetDisclaimerService();

  // User accepts the disclaimer.
  disclaimer_service->SetUserChoiceForTesting(
      signin::SigninChoice::SIGNIN_CHOICE_CONTINUE);
  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies());

  // Ensure registration succeeds.
  static_cast<policy::FakeUserPolicySigninService*>(
      policy::UserPolicySigninServiceFactory::GetForProfile(GetProfile()))
      ->UpdateDMTokenAndClientId("dm_token", "client_id");

  GetProfile()->GetPrefs()->SetBoolean(prefs::kSigninAllowed, false);
  AccountInfo account_info =
      MakeValidAccountInfoForAccount("bob@example.com", "example.com");
  base::RunLoop().RunUntilIdle();

  {
    base::test::TestFuture<Profile*, bool> future;
    disclaimer_service->EnsureManagedProfileForAccount(
        account_info.GetAccountId(),
        signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
        future.GetCallback());

    ASSERT_TRUE(future.Wait());
    Profile* new_profile = future.Get<Profile*>();
    ASSERT_FALSE(new_profile);
    EXPECT_TRUE(GetIdentityManager(GetProfile())
                    ->HasAccountWithRefreshToken(account_info.GetAccountId()));
  }
}

IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceBrowserTest,
                       BrowserSigninDisabledProfileSeparationEnforced) {
  auto* disclaimer_service = GetDisclaimerService();

  // User accepts the disclaimer.
  disclaimer_service->SetUserChoiceForTesting(
      signin::SigninChoice::SIGNIN_CHOICE_CONTINUE);
  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(
          /*profile_separation_settings=*/policy::ProfileSeparationSettings::
              ENFORCED,
          /*profile_separation_data_migration_settings=*/std::nullopt));

  // Ensure registration succeeds.
  static_cast<policy::FakeUserPolicySigninService*>(
      policy::UserPolicySigninServiceFactory::GetForProfile(GetProfile()))
      ->UpdateDMTokenAndClientId("dm_token", "client_id");

  // This should trigger the failure to register.
  AccountInfo account_info =
      MakeValidAccountInfoForAccount("bob@example.com", "example.com");
  base::RunLoop().RunUntilIdle();
  GetProfile()->GetPrefs()->SetBoolean(prefs::kSigninAllowed, false);

  {
    base::test::TestFuture<Profile*, bool> future;
    disclaimer_service->EnsureManagedProfileForAccount(
        account_info.GetAccountId(),
        signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
        future.GetCallback());

    ASSERT_TRUE(future.Wait());
    Profile* new_profile = future.Get<Profile*>();
    ASSERT_FALSE(new_profile);
    EXPECT_FALSE(GetIdentityManager(GetProfile())
                     ->HasAccountWithRefreshToken(account_info.GetAccountId()));
  }
}

IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceBrowserTest,
                       CancelFlowOnAccountRemoval) {
  auto* disclaimer_service = GetDisclaimerService();

  // User accepts the disclaimer.
  disclaimer_service->SetProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies());

  // Set primary account.
  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");

  base::test::TestFuture<Profile*, bool> future;
  disclaimer_service->EnsureManagedProfileForAccount(
      primary_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
      future.GetCallback());

  base::RunLoop().RunUntilIdle();

  SigninViewController* signin_view_controller =
      SigninViewController::From(browser());
  ASSERT_TRUE(signin_view_controller->ShowsModalDialog());
  content::WebContents* dialog_web_contents =
      signin_view_controller->GetModalDialogWebContentsForTesting();

  ManagedUserProfileNoticeHandler* handler =
      dialog_web_contents->GetWebUI()
          ->GetController()
          ->GetAs<ManagedUserProfileNoticeUI>()
          ->GetHandlerForTesting();

  ASSERT_TRUE(handler);

  base::test::TestFuture<void> javascript_allowed_future;
  handler->SetJavaScriptAllowedCallbackForTesting(
      javascript_allowed_future.GetCallback());
  ASSERT_TRUE(javascript_allowed_future.Wait());

  // Remove the account while the flow is in progress.
  identity_test_env()->ClearPrimaryAccount();

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<Profile*>(), nullptr);
}

IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceBrowserTest,
                       OpenPrivacyPolicyArticlePopUpSkipsUnsuitableProfile) {
  base::HistogramTester histogram_tester;
  auto* disclaimer_service = GetDisclaimerService();
  auto* browser_collection =
      ProfileBrowserCollection::GetForProfile(GetProfile());
  ASSERT_EQ(1u, browser_collection->GetSize());

  IncognitoModePrefs::SetAvailability(
      GetProfile()->GetPrefs(), policy::IncognitoModeAvailability::kForced);

  disclaimer_service->OpenPrivacyPolicyArticlePopUp(/*is_modal_dialog=*/true);
  EXPECT_EQ(1u, browser_collection->GetSize());
  histogram_tester.ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerModalLearnMoreClicked, true, 1);

  // Re-enabling regular browser windows allows the privacy policy popup to
  // open.
  IncognitoModePrefs::SetAvailability(
      GetProfile()->GetPrefs(), policy::IncognitoModeAvailability::kEnabled);
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  disclaimer_service->OpenPrivacyPolicyArticlePopUp(/*is_modal_dialog=*/true);
  BrowserWindowInterface* popup_browser = browser_created_observer.Wait();
  ASSERT_TRUE(popup_browser);
  EXPECT_EQ(BrowserWindowInterface::Type::TYPE_POPUP, popup_browser->GetType());
  EXPECT_EQ(2u, browser_collection->GetSize());
  histogram_tester.ExpectUniqueSample(
      kEnterpriseSignalsDisclaimerModalLearnMoreClicked, true, 2);
}

// Tests for the `kMigrateSecureConnectApiToDmServer` flow, where the management
// status comes from a DM Server request instead of a policy registration.
// `embedded_test_server()` plays the DM Server.
//
// Threading and synchronization: All fixture lifecycle overrides, helpers,
// `feature_list_`, and `tick_clock_` are accessed only on the main test thread.
// Only `HandleManagementStatusRequest()` runs on the `embedded_test_server()`
// IO thread. Cross-thread access to `server_behavior_` and
// `management_status_request_count_` is synchronized via `std::atomic`, and
// `BrowserTestBase` shuts down `embedded_test_server()` and browser contexts
// (including keyed services) before fixture destruction.
class ProfileManagementDisclaimerServiceDmServerBrowserTest
    : public ProfileManagementDisclaimerServiceBrowserTest {
 public:
  static constexpr char kFetchResultHistogram[] =
      "Enterprise.UserCloudManagementStatusFetcher."
      "ProfileManagementDisclaimer.Result";

  ProfileManagementDisclaimerServiceDmServerBrowserTest()
      : ProfileManagementDisclaimerServiceDmServerBrowserTest(
            base::FieldTrialParams()) {}

  void SetUp() override {
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &ProfileManagementDisclaimerServiceDmServerBrowserTest::
            HandleManagementStatusRequest,
        base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    ProfileManagementDisclaimerServiceBrowserTest::SetUp();
  }

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    ProfileManagementDisclaimerServiceBrowserTest::
        OnWillCreateBrowserContextServices(context);
    ProfileManagementDisclaimerServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](const base::TickClock* tick_clock,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              return std::make_unique<ProfileManagementDisclaimerService>(
                  Profile::FromBrowserContext(context), tick_clock);
            },
            &tick_clock_));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ProfileManagementDisclaimerServiceBrowserTest::SetUpCommandLine(
        command_line);
    command_line->AppendSwitchASCII(
        policy::switches::kDeviceManagementUrl,
        embedded_test_server()->GetURL("/devicemanagement").spec());
    policy::ChromeBrowserPolicyConnector::EnableCommandLineSupportForTesting();
  }

  void SetUpOnMainThread() override {
    ProfileManagementDisclaimerServiceBrowserTest::SetUpOnMainThread();
    embedded_test_server()->StartAcceptingConnections();
    identity_test_env()->SetAutomaticIssueOfAccessTokens(true);
  }

 protected:
  // How the fake DM Server answers management status requests.
  enum class ServerBehavior {
    // The account belongs to a managed domain where Chrome profile management
    // is disabled, so it cannot be subjected to enterprise policies.
    kAnswerUnmanaged,
    // The request fails with an HTTP error.
    kFail,
    // The request never gets an answer.
    kHang,
  };

  // `feature_params` are the parameters of
  // `kMigrateSecureConnectApiToDmServer`.
  explicit ProfileManagementDisclaimerServiceDmServerBrowserTest(
      const base::FieldTrialParams& feature_params) {
    tick_clock_.SetNowTicks(base::TimeTicks::Now());
    feature_list_.InitAndEnableFeatureWithParameters(
        policy::features::kMigrateSecureConnectApiToDmServer, feature_params);
  }

  void set_server_behavior(ServerBehavior behavior) {
    server_behavior_ = behavior;
  }

  void AdvanceTickClock(base::TimeDelta delta) { tick_clock_.Advance(delta); }

  // Number of management status requests that reached the fake DM Server.
  int management_status_request_count() const {
    return management_status_request_count_;
  }

  // Number of management status fetches that ended with `result`.
  static int FetchResultCount(
      const base::HistogramTester& histogram_tester,
      policy::UserCloudManagementStatusFetchResult result) {
    return histogram_tester.GetBucketCount(kFetchResultHistogram,
                                           static_cast<int>(result));
  }

  // Waits until `count` management status fetches have ended with `result`.
  [[nodiscard]] static bool WaitForFetchResults(
      const base::HistogramTester& histogram_tester,
      policy::UserCloudManagementStatusFetchResult result,
      int count) {
    return base::test::RunUntil([&histogram_tester, result, count]() {
      return FetchResultCount(histogram_tester, result) >= count;
    });
  }

 private:
  // Runs on the `embedded_test_server()` IO thread.
  std::unique_ptr<net::test_server::HttpResponse> HandleManagementStatusRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url.find(
            policy::dm_protocol::
                kValueRequestUserManagementStatusAndPolicies) ==
        std::string::npos) {
      return nullptr;
    }
    ++management_status_request_count_;

    switch (server_behavior_.load()) {
      case ServerBehavior::kHang:
        return std::make_unique<net::test_server::HungResponse>();
      case ServerBehavior::kFail: {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_INTERNAL_SERVER_ERROR);
        return response;
      }
      case ServerBehavior::kAnswerUnmanaged: {
        enterprise_management::DeviceManagementResponse dm_response;
        auto* status =
            dm_response.mutable_user_management_status_and_policies_response();
        status->set_is_account_managed(true);
        status->set_is_chrome_profile_management_enabled(false);
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("application/x-protobuffer");
        response->set_content(dm_response.SerializeAsString());
        return response;
      }
    }
  }

  base::test::ScopedFeatureList feature_list_;
  base::SimpleTestTickClock tick_clock_;
  std::atomic<ServerBehavior> server_behavior_ =
      ServerBehavior::kAnswerUnmanaged;
  std::atomic<int> management_status_request_count_ = 0;
};

// Same as `ProfileManagementDisclaimerServiceDmServerBrowserTest`, with a fetch
// timeout short enough for a test to wait for it.
class ProfileManagementDisclaimerServiceDmServerTimeoutBrowserTest
    : public ProfileManagementDisclaimerServiceDmServerBrowserTest {
 public:
  ProfileManagementDisclaimerServiceDmServerTimeoutBrowserTest()
      : ProfileManagementDisclaimerServiceDmServerBrowserTest(
            {{"fetch_timeout", "100ms"}}) {}
};

// A management status fetch that fails is not an answer from the server. It
// must not start the retry delay: the next explicit request asks the server
// again.
IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceDmServerBrowserTest,
                       FailedFetchDoesNotDelayNextAttempt) {
  base::HistogramTester histogram_tester;
  set_server_behavior(ServerBehavior::kFail);

  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");
  ASSERT_TRUE(WaitForFetchResults(
      histogram_tester,
      policy::UserCloudManagementStatusFetchResult::kDmServerError, 1));

  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
  SigninPrefs signin_prefs(*GetProfile()->GetPrefs());
  EXPECT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());

  base::test::TestFuture<Profile*, bool> future;
  GetDisclaimerService()->EnsureManagedProfileForAccount(
      primary_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // Every attempt reached the server, and none of them got an answer.
  EXPECT_GE(management_status_request_count(), 2);
  EXPECT_EQ(
      FetchResultCount(histogram_tester,
                       policy::UserCloudManagementStatusFetchResult::kSuccess),
      0);
  EXPECT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());
}

// A management status fetch that times out does not start the retry delay
// either.
IN_PROC_BROWSER_TEST_F(
    ProfileManagementDisclaimerServiceDmServerTimeoutBrowserTest,
    FetchTimeoutDoesNotDelayNextAttempt) {
  base::HistogramTester histogram_tester;
  set_server_behavior(ServerBehavior::kHang);

  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");
  ASSERT_TRUE(WaitForFetchResults(
      histogram_tester, policy::UserCloudManagementStatusFetchResult::kTimeout,
      1));

  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
  SigninPrefs signin_prefs(*GetProfile()->GetPrefs());
  EXPECT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());

  base::test::TestFuture<Profile*, bool> future;
  GetDisclaimerService()->EnsureManagedProfileForAccount(
      primary_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // The explicit request started a second fetch, which timed out as well.
  EXPECT_GE(
      FetchResultCount(histogram_tester,
                       policy::UserCloudManagementStatusFetchResult::kTimeout),
      2);
  EXPECT_FALSE(signin_prefs
                   .GetPolicyDisclaimerLastRegistrationFailureTime(
                       primary_account_info.GetGaiaId())
                   .has_value());
}

// After a failed fetch, automatic attempts for the account wait for
// `kManagementStatusFetchRetryDelay` before asking the server again, so that a
// server outage is not retried on every trigger.
IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceDmServerBrowserTest,
                       FailedFetchDelaysAutomaticAttempts) {
  base::HistogramTester histogram_tester;
  set_server_behavior(ServerBehavior::kFail);
  auto* disclaimer_service = GetDisclaimerService();

  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");
  ASSERT_TRUE(WaitForFetchResults(
      histogram_tester,
      policy::UserCloudManagementStatusFetchResult::kDmServerError, 1));
  EXPECT_EQ(management_status_request_count(), 1);

  // A refresh token update is an automatic attempt. It is too early to ask the
  // server again, so the account is not considered for management.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  EXPECT_TRUE(disclaimer_service->GetAccountBeingConsideredForManagementIfAny()
                  .empty());
  EXPECT_EQ(management_status_request_count(), 1);

  // Once the delay has passed, an automatic attempt asks the server again.
  AdvanceTickClock(
      ProfileManagementDisclaimerService::kManagementStatusFetchRetryDelay +
      base::Seconds(1));
  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  ASSERT_TRUE(WaitForFetchResults(
      histogram_tester,
      policy::UserCloudManagementStatusFetchResult::kDmServerError, 2));
  EXPECT_EQ(management_status_request_count(), 2);
}

// When the server answers that the account cannot be managed, the account is
// not checked again until the retry delay has passed.
IN_PROC_BROWSER_TEST_F(ProfileManagementDisclaimerServiceDmServerBrowserTest,
                       UnmanagedAnswerDelaysNextAttempt) {
  base::HistogramTester histogram_tester;

  AccountInfo primary_account_info =
      MakeValidPrimaryAccountInfoAvailableAndUpdate("bob@example.com",
                                                    "example.com");
  ASSERT_TRUE(WaitForFetchResults(
      histogram_tester, policy::UserCloudManagementStatusFetchResult::kSuccess,
      1));

  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
  SigninPrefs signin_prefs(*GetProfile()->GetPrefs());
  EXPECT_TRUE(signin_prefs
                  .GetPolicyDisclaimerLastRegistrationFailureTime(
                      primary_account_info.GetGaiaId())
                  .has_value());

  base::test::TestFuture<Profile*, bool> future;
  GetDisclaimerService()->EnsureManagedProfileForAccount(
      primary_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup,
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // The second attempt was answered from the stored result.
  EXPECT_EQ(management_status_request_count(), 1);
  histogram_tester.ExpectUniqueSample(
      kFetchResultHistogram,
      policy::UserCloudManagementStatusFetchResult::kSuccess, 1);
  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(GetProfile()));
}
