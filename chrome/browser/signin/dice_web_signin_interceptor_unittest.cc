// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/dice_web_signin_interceptor.h"

#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/buildflag.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/chrome_signin_pref_names.h"
#include "chrome/browser/signin/dice_intercepted_session_startup_helper.h"
#include "chrome/browser/signin/dice_web_signin_interceptor_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/web_signin_interceptor.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/browser/cloud/user_cloud_management_status_fetcher.h"
#include "components/policy/core/browser/signin/profile_separation_policies.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/browser/test_account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/base/net_errors.h"
#include "net/base/network_change_notifier.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

class MockDiceWebSigninInterceptorDelegate
    : public WebSigninInterceptor::Delegate {
 public:
  base::WeakPtr<MockDiceWebSigninInterceptorDelegate> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  bool IsSigninInterceptionSupported(
      const content::WebContents& web_contents) override {
    return true;
  }

  MOCK_METHOD(std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>,
              ShowSigninInterceptionBubble,
              (content::WebContents * web_contents,
               const WebSigninInterceptor::Delegate::BubbleParameters&
                   bubble_parameters,
               base::OnceCallback<void(SigninInterceptionResult)> callback),
              (override));
  MOCK_METHOD(std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>,
              ShowOidcInterceptionDialog,
              (content::WebContents*,
               const WebSigninInterceptor::Delegate::BubbleParameters&,
               signin::SigninChoiceWithConfirmAndRetryCallback,
               base::OnceClosure,
               base::RepeatingClosure),
              (override));
  void ShowFirstRunExperienceInNewProfile(
      BrowserWindowInterface* browser,
      const CoreAccountId& account_id,
      WebSigninInterceptor::SigninInterceptionType interception_type) override {
  }
  void ShowSigninError(content::WebContents* web_contents,
                       const SigninUIError& error) override {}

 private:
  base::WeakPtrFactory<MockDiceWebSigninInterceptorDelegate> weak_factory_{
      this};
};

MATCHER_P(HasSameAccountIdAs, other, "") {
  return arg.GetAccountId() == other.GetAccountId();
}

// Matches BubbleParameters fields excepting the color. This is useful in the
// test because the color is randomly generated.
testing::Matcher<const WebSigninInterceptor::Delegate::BubbleParameters&>
MatchBubbleParameters(
    const WebSigninInterceptor::Delegate::BubbleParameters& parameters) {
  return testing::AllOf(
      testing::Field(
          "interception_type",
          &WebSigninInterceptor::Delegate::BubbleParameters::interception_type,
          parameters.interception_type),
      testing::Field("intercepted_account",
                     &WebSigninInterceptor::Delegate::BubbleParameters::
                         intercepted_account,
                     HasSameAccountIdAs(parameters.intercepted_account)),
      testing::Field(
          "primary_account",
          &WebSigninInterceptor::Delegate::BubbleParameters::primary_account,
          HasSameAccountIdAs(parameters.primary_account)),
      testing::Field("show_link_data_option",
                     &WebSigninInterceptor::Delegate::BubbleParameters::
                         show_link_data_option,
                     parameters.show_link_data_option),
      testing::Field("show_managed_disclaimer",
                     &WebSigninInterceptor::Delegate::BubbleParameters::
                         show_managed_disclaimer,
                     parameters.show_managed_disclaimer),
      testing::Field("account_preview_preference",
                     &WebSigninInterceptor::Delegate::BubbleParameters::
                         account_preview_preference,
                     parameters.account_preview_preference),
      testing::Field("account_preview_fetch_duration",
                     &WebSigninInterceptor::Delegate::BubbleParameters::
                         account_preview_fetch_duration,
                     parameters.account_preview_fetch_duration));
}

void MakeValidAccountCapabilities(AccountInfo* info) {
  AccountCapabilitiesTestMutator mutator(info);
  mutator.set_is_subject_to_parental_controls(false);
  bool is_managed = info->IsManaged() == signin::Tribool::kTrue;
  mutator.set_is_subject_to_enterprise_features(is_managed);
  mutator.set_is_subject_to_account_level_enterprise_policies(is_managed);
}

void MakeValidAccountInfoWithoutCapabilities(
    AccountInfo* info,
    const std::string& hosted_domain = std::string()) {
  if (info->IsValid()) {
    return;
  }
  *info = AccountInfo::Builder(*info)
              .SetFullName("fullname")
              .SetGivenName("givenname")
              .SetHostedDomain(hosted_domain)
              .SetLocale("en")
              .SetAvatarUrl("https://example.com")
              .Build();
  DCHECK(info->IsValid());
}

// If the account info is valid, does nothing. Otherwise fills the extended
// fields with default values.
void MakeValidAccountInfo(AccountInfo* info,
                          const std::string& hosted_domain = std::string()) {
  if (info->IsValid()) {
    return;
  }
  MakeValidAccountInfoWithoutCapabilities(info, hosted_domain);
  MakeValidAccountCapabilities(info);
}

std::string ParamToTestSuffixForInterceptionAndSyncPromo(
    const ::testing::TestParamInfo<bool> info) {
  bool interception_enabled = info.param;
  return interception_enabled ? "Intercept" : "NoIntercept";
}

class TestScopedWebSigninInterceptionBubbleHandle
    : public ScopedWebSigninInterceptionBubbleHandle {
 public:
  ~TestScopedWebSigninInterceptionBubbleHandle() override = default;

  base::WeakPtr<TestScopedWebSigninInterceptionBubbleHandle> AsWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<TestScopedWebSigninInterceptionBubbleHandle>
      weak_factory_{this};
};

// Mirrors `ForcedEnterpriseSigninInterceptionHandle`'s destructor by
// synchronously invoking the interception callback with `kDeclined` if it has
// not yet run.
class DeclineOnDestroyBubbleHandle
    : public ScopedWebSigninInterceptionBubbleHandle {
 public:
  explicit DeclineOnDestroyBubbleHandle(
      base::OnceCallback<void(SigninInterceptionResult)> callback)
      : callback_(std::move(callback)) {}

  ~DeclineOnDestroyBubbleHandle() override {
    if (callback_) {
      std::move(callback_).Run(SigninInterceptionResult::kDeclined);
    }
  }

 private:
  base::OnceCallback<void(SigninInterceptionResult)> callback_;
};

}  // namespace

class DiceWebSigninInterceptorTest : public testing::Test {
 public:
  DiceWebSigninInterceptorTest() = default;
  ~DiceWebSigninInterceptorTest() override = default;

  DiceWebSigninInterceptor* interceptor() {
    return DiceWebSigninInterceptorFactory::GetForProfile(profile());
  }

  MockDiceWebSigninInterceptorDelegate* mock_delegate() {
    return mock_delegate_.get();
  }

  TestingProfile* profile() { return profile_; }
  TestingProfileManager* profile_manager() { return &profile_manager_; }
  content::BrowserTaskEnvironment* task_environment() {
    return &task_environment_;
  }

  content::WebContents* web_contents() { return web_contents_.get(); }

  ProfileAttributesStorage* profile_attributes_storage() {
    return profile_manager()->profile_attributes_storage();
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_profile_adaptor_->identity_test_env();
  }
  network::TestURLLoaderFactory& test_url_loader_factory() {
    return test_url_loader_factory_;
  }

  Profile* CreateTestingProfile(const std::string& name) {
    return profile_manager()->CreateTestingProfile(name);
  }

  // Helper function that calls MaybeInterceptWebSignin with parameters
  // compatible with interception.
  void MaybeIntercept(
      CoreAccountId account_id,
      signin::Tribool primary_is_connected = signin::Tribool::kUnknown) {
    interceptor()->MaybeInterceptWebSignin(
        web_contents(), account_id, signin_metrics::AccessPoint::kWebSignin,
        /*is_new_account=*/true, /*is_chrome_signin=*/false,
        primary_is_connected);
  }

  // Calls MaybeInterceptWebSignin and verifies the heuristic outcome, the
  // histograms and whether the interception is in progress.
  // This function only works if the interception decision can be made
  // synchronously (GetHeuristicOutcome() returns a value).
  void TestSingleAccountSynchronousInterception(
      AccountInfo account_info,
      bool is_new_account,
      bool is_chrome_signin,
      SigninInterceptionHeuristicOutcome expected_outcome) {
    TestSynchronousInterceptionImpl(
        account_info, is_new_account, is_chrome_signin,
        /*primary_is_connected=*/signin::Tribool::kUnknown, expected_outcome);
  }

  void TestLinkedAccountsSynchronousInterception(
      AccountInfo account_info,
      bool is_new_account,
      bool is_chrome_signin,
      signin::Tribool primary_is_connected,
      SigninInterceptionHeuristicOutcome expected_outcome) {
    TestSynchronousInterceptionImpl(account_info, is_new_account,
                                    is_chrome_signin, primary_is_connected,
                                    expected_outcome);
  }

  void TestSingleAccountAsynchronousInterception(
      AccountInfo account_info,
      bool is_new_account,
      bool is_chrome_signin,
      SigninInterceptionHeuristicOutcome expected_outcome) {
    TestAsynchronousInterceptionImpl(
        account_info, is_new_account, is_chrome_signin,
        /*primary_is_connected=*/signin::Tribool::kUnknown, expected_outcome);
  }

  void TestLinkedAccountsAsynchronousInterception(
      AccountInfo account_info,
      bool is_new_account,
      bool is_chrome_signin,
      signin::Tribool primary_is_connected,
      SigninInterceptionHeuristicOutcome expected_outcome) {
    TestAsynchronousInterceptionImpl(account_info, is_new_account,
                                     is_chrome_signin, primary_is_connected,
                                     expected_outcome);
  }

 private:
  void TestSynchronousInterceptionImpl(
      AccountInfo account_info,
      bool is_new_account,
      bool is_chrome_signin,
      signin::Tribool primary_is_connected,
      SigninInterceptionHeuristicOutcome expected_outcome) {
    ASSERT_EQ(interceptor()->GetHeuristicOutcome(
                  is_new_account, is_chrome_signin, account_info.GetEmail(),
                  account_info.GetGaiaId(), nullptr, primary_is_connected),
              expected_outcome);
    base::HistogramTester histogram_tester;
    interceptor()->MaybeInterceptWebSignin(
        web_contents(), account_info.GetAccountId(),
        signin_metrics::AccessPoint::kWebSignin, is_new_account,
        is_chrome_signin, primary_is_connected);
    testing::Mock::VerifyAndClearExpectations(mock_delegate());
    histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                        expected_outcome, 1);

    EXPECT_EQ(interceptor()->is_interception_in_progress(),
              SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
  }

  void TestAsynchronousInterceptionImpl(
      AccountInfo account_info,
      bool is_new_account,
      bool is_chrome_signin,
      signin::Tribool primary_is_connected,
      SigninInterceptionHeuristicOutcome expected_outcome) {
    ASSERT_EQ(interceptor()->GetHeuristicOutcome(
                  is_new_account, is_chrome_signin, account_info.GetEmail(),
                  account_info.GetGaiaId(), nullptr, primary_is_connected),
              std::nullopt);
    base::HistogramTester histogram_tester;
    interceptor()->MaybeInterceptWebSignin(
        web_contents(), account_info.GetAccountId(),
        signin_metrics::AccessPoint::kWebSignin, is_new_account,
        is_chrome_signin, primary_is_connected);
    testing::Mock::VerifyAndClearExpectations(mock_delegate());
    histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                        expected_outcome, 1);
    EXPECT_EQ(interceptor()->is_interception_in_progress(),
              SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
  }

 protected:
  // testing::Test:
  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    TestingProfile::Builder profile_builder;
    profile_builder.SetProfileName("Default");
    profile_builder.AddTestingFactories(GetTestingFactories());
    profile_builder.DisallowBrowserWindows();
    profile_ = profile_manager_.CreateTestingProfile(
        std::move(profile_builder), u"Default",
        profiles::GetPlaceholderAvatarIndex());

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

    identity_test_env_profile_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    identity_test_env_profile_adaptor_->identity_test_env()
        ->SetTestURLLoaderFactory(&test_url_loader_factory_);

    disclaimer_service_resetter_ =
        enterprise_util::DisableAutomaticManagementDisclaimerUntilReset(
            profile());

    // Creating the interceptor is necessary for setting the
    // mock_delegate_, so we can't rely on it being lazily initialized.
    DiceWebSigninInterceptorFactory::GetForProfile(profile());
  }

 private:
  void TearDown() override {
    identity_test_env_profile_adaptor_.reset();
    web_contents_.reset();
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

  std::unique_ptr<KeyedService> BuildDiceWebSigninInterceptor(
      content::BrowserContext* browser_context) {
    Profile* input_profile = Profile::FromBrowserContext(browser_context);
    CHECK_EQ(input_profile, profile());
    auto delegate = std::make_unique<
        testing::StrictMock<MockDiceWebSigninInterceptorDelegate>>();
    mock_delegate_ = delegate->GetWeakPtr();
    return std::make_unique<DiceWebSigninInterceptor>(
        profile(), std::move(delegate), &profile_metrics_service_);
  }

  TestingProfile::TestingFactories GetTestingFactories() {
    TestingProfile::TestingFactories factories =
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories();
    factories.push_back(
        {ChromeSigninClientFactory::GetInstance(),
         base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                             &test_url_loader_factory_)});

    // TemplateURLService is required by DiceSignedInProfileCreator which copies
    // search engine choice data for newly created profiles.
    factories.push_back(
        {TemplateURLServiceFactory::GetInstance(),
         base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor)});

    factories.push_back(
        {DiceWebSigninInterceptorFactory::GetInstance(),
         base::BindRepeating(
             &DiceWebSigninInterceptorTest::BuildDiceWebSigninInterceptor,
             base::Unretained(this))});

    return factories;
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;

  // Force local machine to be unmanaged, so that variations in try bots and
  // developer machines don't affect the tests. See https://crbug.com/40268091.
  policy::ScopedManagementServiceOverrideForTesting platform_browser_mgmt_ = {
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::NONE};
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_profile_adaptor_;
  base::WeakPtr<MockDiceWebSigninInterceptorDelegate> mock_delegate_;
  base::ScopedClosureRunner disclaimer_service_resetter_;
  metrics::ProfileMetricsService profile_metrics_service_;
};

TEST_F(DiceWebSigninInterceptorTest, ShouldShowProfileSwitchBubble) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  const GaiaId& gaia = account_info.GetGaiaId();
  std::string_view email = account_info.GetEmail();
  EXPECT_FALSE(interceptor()->ShouldShowProfileSwitchBubble(
      gaia, email, profile_attributes_storage()));

  // Add another profile with no account.
  Profile* profile_1 = CreateTestingProfile("Profile 1");
  ProfileAttributesEntry* entry_1 =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_1->GetPath());
  ASSERT_NE(entry_1, nullptr);
  EXPECT_FALSE(interceptor()->ShouldShowProfileSwitchBubble(
      gaia, email, profile_attributes_storage()));

  // Add another profile with a different account.
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  const GaiaId kOtherGaiaID("SomeOtherGaiaID");
  ASSERT_NE(kOtherGaiaID, gaia);
  entry->SetAuthInfo(kOtherGaiaID, u"alice@gmail.com",
                     /*is_consented_primary_account=*/true);
  EXPECT_FALSE(interceptor()->ShouldShowProfileSwitchBubble(
      gaia, email, profile_attributes_storage()));

  // Change email to match.
  entry->SetAuthInfo(kOtherGaiaID, base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  // With empty GaiaID, fall back to email: this is a match.
  EXPECT_EQ(entry, interceptor()->ShouldShowProfileSwitchBubble(
                       GaiaId(), email, profile_attributes_storage()));
  // When passing the GaiaID, it does not match.
  EXPECT_FALSE(interceptor()->ShouldShowProfileSwitchBubble(
      gaia, email, profile_attributes_storage()));

  // Change the gaia ID to match.
  entry->SetAuthInfo(gaia, base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  EXPECT_EQ(entry, interceptor()->ShouldShowProfileSwitchBubble(
                       gaia, email, profile_attributes_storage()));
  // Email is ignored when the GaiaId is here. This is a match even if the email
  // is different.
  EXPECT_EQ(entry, interceptor()->ShouldShowProfileSwitchBubble(
                       gaia, "alice@gmail.com", profile_attributes_storage()));

  // A storage entry with the account's email but no GaiaId still matches when
  // the intercepted GaiaId is known.
  entry->SetAuthInfo(GaiaId(), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  EXPECT_EQ(entry, interceptor()->ShouldShowProfileSwitchBubble(
                       gaia, email, profile_attributes_storage()));
  EXPECT_EQ(entry, interceptor()->ShouldShowProfileSwitchBubble(
                       GaiaId(), email, profile_attributes_storage()));

  // Omitted profiles are never matched. Only ephemeral profiles can be omitted.
  entry->SetIsEphemeral(true);
  entry->SetIsOmitted(true);
  EXPECT_FALSE(interceptor()->ShouldShowProfileSwitchBubble(
      gaia, email, profile_attributes_storage()));
  EXPECT_FALSE(interceptor()->ShouldShowProfileSwitchBubble(
      GaiaId(), email, profile_attributes_storage()));
  entry->SetIsOmitted(false);
  entry->SetIsEphemeral(false);

  // An empty email never matches, even entries without an account.
  entry->SetAuthInfo(GaiaId(), std::u16string(),
                     /*is_consented_primary_account=*/false);
  EXPECT_FALSE(interceptor()->ShouldShowProfileSwitchBubble(
      GaiaId(), "", profile_attributes_storage()));

  // An exact GaiaId match takes precedence over an email-only match. The
  // storage iteration order is unspecified, so check both assignments.
  entry_1->SetAuthInfo(GaiaId(), base::UTF8ToUTF16(email),
                       /*is_consented_primary_account=*/false);
  entry->SetAuthInfo(gaia, base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  EXPECT_EQ(entry, interceptor()->ShouldShowProfileSwitchBubble(
                       gaia, email, profile_attributes_storage()));
  entry_1->SetAuthInfo(gaia, base::UTF8ToUTF16(email),
                       /*is_consented_primary_account=*/false);
  entry->SetAuthInfo(GaiaId(), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  EXPECT_EQ(entry_1, interceptor()->ShouldShowProfileSwitchBubble(
                         gaia, email, profile_attributes_storage()));
}

TEST_F(DiceWebSigninInterceptorTest, NoBubbleWithSingleAccount) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Without Primary account.
  EXPECT_FALSE(interceptor()->ShouldShowEnterpriseBubble(account_info));

  // With UPA.
  identity_test_env()->SetPrimaryAccount("bob@example.com",
                                         signin::ConsentLevel::kSignin);
  EXPECT_FALSE(interceptor()->ShouldShowEnterpriseBubble(account_info));
}

TEST_F(DiceWebSigninInterceptorTest, ShouldShowEnterpriseBubble) {
  // Setup 3 accounts in the profile:
  // - primary account
  // - other enterprise account that is not primary (should be ignored)
  // - intercepted account.
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  AccountInfo other_account_info =
      identity_test_env()->MakeAccountAvailable("dummy@example.com");
  other_account_info = AccountInfo::Builder(other_account_info)
                           .SetHostedDomain("example.com")
                           .Build();
  AccountCapabilitiesTestMutator(&other_account_info)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(other_account_info);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  ASSERT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            primary_account_info.GetAccountId());

  // The primary account does not have full account info (empty domain).
  ASSERT_EQ(
      identity_test_env()
          ->identity_manager()
          ->FindExtendedAccountInfo(primary_account_info.GetCoreAccountInfo())
          .GetHostedDomain(),
      std::nullopt);
  EXPECT_FALSE(interceptor()->ShouldShowEnterpriseBubble(account_info));
  account_info =
      AccountInfo::Builder(account_info).SetHostedDomain("example.com").Build();
  AccountCapabilitiesTestMutator(&account_info)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  EXPECT_TRUE(interceptor()->ShouldShowEnterpriseBubble(account_info));

  // The primary account has full info.
  MakeValidAccountInfo(&primary_account_info);
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);
  // The intercepted account is enterprise.
  EXPECT_TRUE(interceptor()->ShouldShowEnterpriseBubble(account_info));
  // Two consumer accounts.
  account_info =
      AccountInfo::Builder(account_info).SetHostedDomain(std::string()).Build();
  AccountCapabilitiesTestMutator(&account_info)
      .set_is_subject_to_account_level_enterprise_policies(false);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  EXPECT_FALSE(interceptor()->ShouldShowEnterpriseBubble(account_info));
  // The primary account is enterprise.
  primary_account_info = AccountInfo::Builder(primary_account_info)
                             .SetHostedDomain("example.com")
                             .Build();
  AccountCapabilitiesTestMutator(&account_info)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);
  EXPECT_TRUE(interceptor()->ShouldShowEnterpriseBubble(account_info));
}

TEST_F(DiceWebSigninInterceptorTest, ShouldEnforceEnterpriseProfileSeparation) {
  profile()->GetPrefs()->SetBoolean(
      prefs::kManagedAccountsSigninRestrictionScopeMachine, true);
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict");

  // Setup 3 accounts in the profile:
  // - primary account
  // - other enterprise account that is not primary (should be ignored)
  // - intercepted account.
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@gmail.com", signin::ConsentLevel::kSignin);

  AccountInfo other_account_info =
      identity_test_env()->MakeAccountAvailable("dummy@example.com");
  other_account_info = AccountInfo::Builder(other_account_info)
                           .SetHostedDomain("example.com")
                           .Build();
  AccountCapabilitiesTestMutator(&other_account_info)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(other_account_info);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  ASSERT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            primary_account_info.GetAccountId());
  interceptor()->state_->new_account_interception_ = true;
  // Consumer account not intercepted.
  EXPECT_FALSE(
      interceptor()->ShouldEnforceEnterpriseProfileSeparation(account_info));
  account_info =
      AccountInfo::Builder(account_info).SetHostedDomain("example.com").Build();
  AccountCapabilitiesTestMutator(&account_info)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  // Managed account intercepted.
  EXPECT_TRUE(
      interceptor()->ShouldEnforceEnterpriseProfileSeparation(account_info));
}

TEST_F(DiceWebSigninInterceptorTest,
       ShouldEnforceEnterpriseProfileSeparationWithoutUPA) {
  profile()->GetPrefs()->SetBoolean(
      prefs::kManagedAccountsSigninRestrictionScopeMachine, true);
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict");
  AccountInfo account_info_1 =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info_1, "example.com");
  AccountCapabilitiesTestMutator(&account_info_1)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(account_info_1);

  interceptor()->state_->new_account_interception_ = true;
  // Primary account is not set.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  EXPECT_TRUE(
      interceptor()->ShouldEnforceEnterpriseProfileSeparation(account_info_1));
}

TEST_F(DiceWebSigninInterceptorTest,
       ShouldEnforceEnterpriseProfileSeparationReauth) {
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict");
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  AccountCapabilitiesTestMutator(&primary_account_info)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  // Primary account is set.
  ASSERT_TRUE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  ASSERT_EQ(primary_account_info.CanApplyAccountLevelEnterprisePolicies(),
            signin::Tribool::kTrue);
  EXPECT_TRUE(interceptor()->ShouldEnforceEnterpriseProfileSeparation(
      primary_account_info));

  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile()->GetPath());
  entry->SetUserAcceptedAccountManagement(true);

  EXPECT_FALSE(interceptor()->ShouldEnforceEnterpriseProfileSeparation(
      primary_account_info));
}

TEST_F(DiceWebSigninInterceptorTest, ShouldShowEnterpriseDialog_AlwaysAsk) {
  // The enterprise dialog should be shown for a managed account when no account
  // is in the profile, even if the user previously declined.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  ASSERT_EQ(account_info.CanApplyAccountLevelEnterprisePolicies(),
            signin::Tribool::kTrue);

  // Simulate that the user declined profile creation twice.
  const int kMaxProfileCreationDeclinedCount = 2;
  for (int i = 0; i < kMaxProfileCreationDeclinedCount; ++i) {
    interceptor()->IncrementEmailToCountDictionaryPref(
        prefs::kProfileCreationInterceptionDeclined, account_info.GetEmail());
  }
  ASSERT_TRUE(
      interceptor()->HasUserDeclinedProfileCreation(account_info.GetEmail()));

  // The dialog is not shown by default after being declined.
  EXPECT_FALSE(interceptor()->ShouldShowEnterpriseDialog(account_info));

  // The dialog is shown if the user choice is `kAlwaysAsk`.
  SigninPrefs(*profile()->GetPrefs())
      .SetChromeSigninInterceptionUserChoice(
          account_info.GetGaiaId(), ChromeSigninUserChoice::kAlwaysAsk);
  EXPECT_TRUE(interceptor()->ShouldShowEnterpriseDialog(account_info));
}

class DiceWebSigninInterceptorManagedAccountTest
    : public DiceWebSigninInterceptorTest,
      public testing::WithParamInterface<bool> {
 public:
  DiceWebSigninInterceptorManagedAccountTest()
      : signin_interception_enabled_(GetParam()) {}

 protected:
  void SetUp() override {
    DiceWebSigninInterceptorTest::SetUp();
    profile()->GetPrefs()->SetBoolean(prefs::kSigninInterceptionEnabled,
                                      signin_interception_enabled_);
  }

  bool signin_interception_enabled_;
};

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       NoForcedInterceptionShowsDialog) {
  // Reauth intercepted if enterprise confirmation not shown yet for forced
  // managed separation.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(""));

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseAcceptManagement,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/true, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountAsynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterprise);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       NoForcedInterceptionShowsDialogForReauth) {
  // Reauth intercepted if enterprise confirmation not shown yet for forced
  // managed separation.
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(""));

  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(testing::_, testing::_, testing::_))
      .Times(0);
  TestSingleAccountAsynchronousInterception(
      account_info, /*is_new_account=*/false, /*is_chrome_signin=*/false,
      signin_interception_enabled_
          ? SigninInterceptionHeuristicOutcome::kAbortAccountNotNew
          : SigninInterceptionHeuristicOutcome::kAbortInterceptionDisabled);
}

TEST_P(
    DiceWebSigninInterceptorManagedAccountTest,
    NoForcedInterceptionShowsNoDialogIfFeatureEnabledButDisabledDialogByPolicy) {
  // Reauth intercepted if enterprise confirmation not shown yet for forced
  // managed separation.
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(
          policy::ProfileSeparationSettings::DISABLED, std::nullopt));

  if (signin_interception_enabled_) {
    TestSingleAccountAsynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        SigninInterceptionHeuristicOutcome::kAbortAccountInfoNotCompatible);
  } else {
    TestSingleAccountAsynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        SigninInterceptionHeuristicOutcome::kAbortInterceptionDisabled);
  }
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       NoForcedInterceptionShowsNoBubble) {
  // Reauth intercepted if enterprise confirmation not shown yet for forced
  // managed separation.
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(""));

  if (signin_interception_enabled_) {
    TestSingleAccountAsynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        SigninInterceptionHeuristicOutcome::kAbortAccountInfoNotCompatible);
  } else {
    TestSingleAccountAsynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        SigninInterceptionHeuristicOutcome::kAbortInterceptionDisabled);
  }
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountAsPrimaryReauth) {
  profile()->GetPrefs()->SetBoolean(
      prefs::kManagedAccountsSigninRestrictionScopeMachine, true);
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account");

  // Reauth intercepted if enterprise confirmation not shown yet for forced
  // managed separation.
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account");

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/false, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountAsPrimaryManaged) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict");

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountAsPrimaryManagedLinkData) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies("primary_account_keep_existing_data"));

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/true, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountAsynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountAsPrimaryManagedLinkDataSecondaryAccount) {
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  profile()->GetPrefs()->SetBoolean(
      prefs::kManagedAccountsSigninRestrictionScopeMachine, true);
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_keep_existing_data");

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountAsPrimaryManagedStrictLinkData) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict_keep_existing_data");

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/true, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountAsPrimaryManagedStrictLinkDataSecondaryAccount) {
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict_keep_existing_data");

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountAsPrimaryProfileSwitch) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  profile()->GetPrefs()->SetBoolean(
      prefs::kManagedAccountsSigninRestrictionScopeMachine, true);
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict");

  // Setup for profile switch interception.
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(account_info.GetGaiaId(),
                     base::UTF8ToUTF16(account_info.GetEmail()),
                     /*is_consented_primary_account=*/false);
  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitchForced,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::
          kInterceptEnterpriseForcedProfileSwitch);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountSecondaryAccountNotAllowed) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("notexample.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountSecondaryAccountAllowedReauth) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("notexample.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  TestSingleAccountSynchronousInterception(
      primary_account_info, /*is_new_account=*/false,
      /*is_chrome_signin=*/false,
      profile()->GetPrefs()->GetBoolean(prefs::kSigninInterceptionEnabled)
          ? SigninInterceptionHeuristicOutcome::kAbortAccountNotNew
          : SigninInterceptionHeuristicOutcome::kAbortInterceptionDisabled);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountSecondaryAccountNotAllowedReauth) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("notexample.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/false, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountSecondaryConsumerAccountNotAllowed) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("example.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  std::string email = "bob@gmail.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/false);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_P(DiceWebSigninInterceptorManagedAccountTest,
       EnforceManagedAccountSecondaryAccountAllowed) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("gmail.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  std::string email = "bob@gmail.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  if (!profile()->GetPrefs()->GetBoolean(prefs::kSigninInterceptionEnabled)) {
    TestSingleAccountSynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        SigninInterceptionHeuristicOutcome::kAbortInterceptionDisabled);
    return;
  }
  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/false);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  TestSingleAccountAsynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterprise);
}

INSTANTIATE_TEST_SUITE_P(All,
                         DiceWebSigninInterceptorManagedAccountTest,
                         ::testing::Bool(),
                         &ParamToTestSuffixForInterceptionAndSyncPromo);

TEST_F(DiceWebSigninInterceptorTest, ShouldShowEnterpriseBubbleWithoutUPA) {
  AccountInfo account_info_1 =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info_1);
  account_info_1 = AccountInfo::Builder(account_info_1)
                       .SetHostedDomain("example.com")
                       .Build();
  {
    AccountCapabilitiesTestMutator(&account_info_1)
        .set_is_subject_to_account_level_enterprise_policies(true);
  }
  identity_test_env()->UpdateAccountInfoForAccount(account_info_1);
  AccountInfo account_info_2 =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info_2);
  account_info_2 = AccountInfo::Builder(account_info_2)
                       .SetHostedDomain("example.com")
                       .Build();
  AccountCapabilitiesTestMutator(&account_info_2)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(account_info_2);

  // Primary account is not set.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  EXPECT_FALSE(interceptor()->ShouldShowEnterpriseBubble(account_info_1));
}

TEST_F(DiceWebSigninInterceptorTest, ShouldShowMultiUserBubble) {
  // Setup two accounts in the profile.
  AccountInfo account_info_1 = identity_test_env()->MakePrimaryAccountAvailable(
      "bob@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&account_info_1);
  account_info_1 =
      AccountInfo::Builder(account_info_1).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_1);
  AccountInfo account_info_2 =
      identity_test_env()->MakeAccountAvailable("alice@example.com");

  // The other account does not have full account info (empty name).
  ASSERT_FALSE(account_info_2.GetGivenName().has_value());
  EXPECT_TRUE(interceptor()->ShouldShowMultiUserBubble(account_info_1));

  // Accounts with different names.
  account_info_1 =
      AccountInfo::Builder(account_info_1).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_1);
  MakeValidAccountInfo(&account_info_2);
  account_info_2 =
      AccountInfo::Builder(account_info_2).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_2);
  EXPECT_TRUE(interceptor()->ShouldShowMultiUserBubble(account_info_1));

  // Accounts with same names.
  account_info_1 =
      AccountInfo::Builder(account_info_1).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_1);
  EXPECT_FALSE(interceptor()->ShouldShowMultiUserBubble(account_info_1));

  // Comparison is case insensitive.
  account_info_1 =
      AccountInfo::Builder(account_info_1).SetGivenName("alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_1);
  EXPECT_FALSE(interceptor()->ShouldShowMultiUserBubble(account_info_1));
}

TEST_F(DiceWebSigninInterceptorTest,
       ShouldShowMultiUserBubbleNoPrimaryAccount) {
  // Setup two accounts in the profile.
  AccountInfo account_info_1 =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info_1);
  account_info_1 =
      AccountInfo::Builder(account_info_1).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_1);
  AccountInfo account_info_2 =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  account_info_2 =
      AccountInfo::Builder(account_info_2).SetGivenName("Alice").Build();
  EXPECT_FALSE(interceptor()->ShouldShowMultiUserBubble(account_info_1));

  identity_test_env()->SetPrimaryAccount("bob@example.com",
                                         signin::ConsentLevel::kSignin);
  EXPECT_TRUE(interceptor()->ShouldShowMultiUserBubble(account_info_1));
}

TEST_F(DiceWebSigninInterceptorTest, NoInterception) {
  // Setup for profile switch interception.
  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(account_info.GetGaiaId(), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);

  // Suppress the signin bubble.
  SigninPrefs(*profile()->GetPrefs())
      .SetChromeSigninInterceptionUserChoice(
          account_info.GetGaiaId(), ChromeSigninUserChoice::kDoNotSignin);

  // Check that Sync signin is not intercepted.
  {
    SCOPED_TRACE("Sync signin is not intercepted");
    TestSingleAccountSynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/true,
        SigninInterceptionHeuristicOutcome::kAbortChromeSignin);
  }

  // Check that reauth is not intercepted.
  {
    SCOPED_TRACE("Reauth is not intercepted");
    TestSingleAccountSynchronousInterception(
        account_info, /*is_new_account=*/false, /*is_chrome_signin=*/false,
        SigninInterceptionHeuristicOutcome::kAbortAccountNotNew);
  }

  // Check that primary_is_connected == kTrue is not intercepted.
  {
    SCOPED_TRACE(
        "Connected account (primary_is_connected == kTrue) is not intercepted");
    TestLinkedAccountsSynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        /*primary_is_connected=*/signin::Tribool::kTrue,
        SigninInterceptionHeuristicOutcome::kAbortAccountConnected);
  }

  // Check that interception works otherwise, as a sanity check.
  {
    SCOPED_TRACE("Sanity check: normal profile switch interception");
    WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
        WebSigninInterceptor::SigninInterceptionType::kProfileSwitch,
        account_info, AccountInfo());
    EXPECT_CALL(*mock_delegate(),
                ShowSigninInterceptionBubble(
                    web_contents(), MatchBubbleParameters(expected_parameters),
                    testing::_));
    TestSingleAccountSynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        SigninInterceptionHeuristicOutcome::kInterceptProfileSwitch);
  }
}

// Checks that the heuristic still works if the account was not added to Chrome
// yet.
TEST_F(DiceWebSigninInterceptorTest, HeuristicAccountNotAdded) {
  // Setup for profile switch interception.
  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(GaiaId("dummy_gaia_id"), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true, /*is_chrome_signin=*/false, email),
            SigninInterceptionHeuristicOutcome::kInterceptProfileSwitch);
}

// Checks that the heuristic defaults to gmail.com when no domain is specified.
TEST_F(DiceWebSigninInterceptorTest, HeuristicDefaultsToGmail) {
  // Setup for profile switch interception.
  std::string email = "bob@gmail.com";
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(GaiaId("dummy_gaia_id"), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  // No domain defaults to gmail.com
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true, /*is_chrome_signin=*/false, "bob"),
            SigninInterceptionHeuristicOutcome::kInterceptProfileSwitch);
}

// Checks that no heuristic is returned if signin interception is disabled.
TEST_F(DiceWebSigninInterceptorTest, InterceptionDisabled) {
  // Setup for profile switch interception.
  std::string email = "bob@gmail.com";
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  profile()->GetPrefs()->SetBoolean(prefs::kSigninInterceptionEnabled, false);
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(GaiaId("dummy_gaia_id"), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true, /*is_chrome_signin=*/false, "bob"),
            SigninInterceptionHeuristicOutcome::kAbortInterceptionDisabled);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true, /*is_chrome_signin=*/false,
                "bob@example.com"),
            std::nullopt);

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true, /*is_chrome_signin=*/false,
                "bob@example.com", GaiaId(), nullptr,
                /*primary_is_connected=*/signin::Tribool::kFalse),
            SigninInterceptionHeuristicOutcome::kAbortInterceptionDisabled);
}

TEST_F(DiceWebSigninInterceptorTest, TabClosed) {
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      /*web_contents=*/nullptr, CoreAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortTabClosed, 1);
}

TEST_F(DiceWebSigninInterceptorTest, InterceptionInProgress) {
  // Setup for profile switch interception.
  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(account_info.GetGaiaId(), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);

  // Start an interception.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch,
      account_info, AccountInfo());
  base::OnceCallback<void(SigninInterceptionResult)> delegate_callback;
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_))
      .WillOnce(testing::WithArg<2>(
          [&delegate_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            delegate_callback = std::move(callback);
            return nullptr;
          }));
  MaybeIntercept(account_info.GetAccountId());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // Check that there is no interception while another one is in progress.
  base::HistogramTester histogram_tester;
  MaybeIntercept(account_info.GetAccountId());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortInterceptInProgress, 1);

  // Complete the interception that was in progress.
  std::move(delegate_callback).Run(SigninInterceptionResult::kDeclined);
  EXPECT_FALSE(interceptor()->is_interception_in_progress());

  // A new interception can now start.
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
}

TEST_F(DiceWebSigninInterceptorTest, DeclineCreationRepeatedly) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  const int kMaxProfileCreationDeclinedCount = 2;
  // Decline the interception kMaxProfileCreationDeclinedCount times.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  for (int i = 0; i < kMaxProfileCreationDeclinedCount; ++i) {
    EXPECT_CALL(*mock_delegate(),
                ShowSigninInterceptionBubble(
                    web_contents(), MatchBubbleParameters(expected_parameters),
                    testing::_))
        .WillOnce(testing::WithArg<2>(
            [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
              std::move(callback).Run(SigninInterceptionResult::kDeclined);
              return nullptr;
            }));
    MaybeIntercept(account_info.GetAccountId());
    EXPECT_EQ(interceptor()->is_interception_in_progress(), false);
    histogram_tester.ExpectUniqueSample(
        "Signin.Intercept.HeuristicOutcome",
        SigninInterceptionHeuristicOutcome::kInterceptEnterprise, i + 1);
  }

  // Next time the interception is not shown again.
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_EQ(interceptor()->is_interception_in_progress(), false);
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortUserDeclinedProfileForAccount,
      1);
  EXPECT_EQ(
      interceptor()->GetHeuristicOutcome(
          /*is_new_account=*/true, /*is_chrome_signin=*/false,
          account_info.GetEmail(), account_info.GetGaiaId(), nullptr,
          /*primary_is_connected=*/signin::Tribool::kFalse),
      SigninInterceptionHeuristicOutcome::kAbortUserDeclinedProfileForAccount);

  // Another account can still be intercepted.
  account_info =
      AccountInfo::Builder(account_info).SetEmail("oscar@example.com").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  expected_parameters.intercepted_account = account_info;
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptEnterprise,
      kMaxProfileCreationDeclinedCount + 1);
  EXPECT_EQ(interceptor()->is_interception_in_progress(), true);
}

// Regression test for https://crbug.com/40829908
TEST_F(DiceWebSigninInterceptorTest,
       DeclineCreationRepeatedlyWithPolicyFetcher) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(""));

  const int kMaxProfileCreationDeclinedCount = 2;
  // Decline the interception kMaxProfileCreationDeclinedCount times.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  for (int i = 0; i < kMaxProfileCreationDeclinedCount; ++i) {
    EXPECT_CALL(*mock_delegate(),
                ShowSigninInterceptionBubble(
                    web_contents(), MatchBubbleParameters(expected_parameters),
                    testing::_))
        .WillOnce(testing::WithArg<2>(
            [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
              std::move(callback).Run(SigninInterceptionResult::kDeclined);
              return nullptr;
            }));
    MaybeIntercept(account_info.GetAccountId());
    EXPECT_EQ(interceptor()->is_interception_in_progress(), false);
    histogram_tester.ExpectUniqueSample(
        "Signin.Intercept.HeuristicOutcome",
        SigninInterceptionHeuristicOutcome::kInterceptEnterprise, i + 1);
  }

  // Next time the interception is not shown again.
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_EQ(interceptor()->is_interception_in_progress(), false);
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortUserDeclinedProfileForAccount,
      1);
  EXPECT_EQ(
      interceptor()->GetHeuristicOutcome(
          /*is_new_account=*/true, /*is_chrome_signin=*/false,
          account_info.GetEmail(), account_info.GetGaiaId(), nullptr,
          /*primary_is_connected=*/signin::Tribool::kFalse),
      SigninInterceptionHeuristicOutcome::kAbortUserDeclinedProfileForAccount);

  // Another account can still be intercepted.
  account_info =
      AccountInfo::Builder(account_info).SetEmail("oscar@example.com").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  expected_parameters.intercepted_account = account_info;
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptEnterprise,
      kMaxProfileCreationDeclinedCount + 1);
  EXPECT_EQ(interceptor()->is_interception_in_progress(), true);
}

TEST_F(DiceWebSigninInterceptorTest, DeclineSwitchRepeatedly_NoLimit) {
  base::HistogramTester histogram_tester;
  // Setup for profile switch interception.
  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(account_info.GetGaiaId(), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);

  // Test that the profile switch can be declined multiple times.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch,
      account_info, AccountInfo());
  for (int i = 0; i < 10; ++i) {
    EXPECT_CALL(*mock_delegate(),
                ShowSigninInterceptionBubble(
                    web_contents(), MatchBubbleParameters(expected_parameters),
                    testing::_))
        .WillOnce(testing::WithArg<2>(
            [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
              std::move(callback).Run(SigninInterceptionResult::kDeclined);
              return nullptr;
            }));
    MaybeIntercept(account_info.GetAccountId());
    EXPECT_EQ(interceptor()->is_interception_in_progress(), false);
    histogram_tester.ExpectUniqueSample(
        "Signin.Intercept.HeuristicOutcome",
        SigninInterceptionHeuristicOutcome::kInterceptProfileSwitch, i + 1);
  }
}

TEST_F(DiceWebSigninInterceptorTest, PersistentHash) {
  // The hash is persistent (the value should never change).
  EXPECT_EQ("email_174",
            interceptor()->GetPersistentEmailHash("alice@example.com"));
  // Different email get another hash.
  EXPECT_NE(interceptor()->GetPersistentEmailHash("bob@gmail.com"),
            interceptor()->GetPersistentEmailHash("alice@example.com"));
  // Equivalent emails get the same hash.
  EXPECT_EQ(interceptor()->GetPersistentEmailHash("bob"),
            interceptor()->GetPersistentEmailHash("bob@gmail.com"));
  EXPECT_EQ(interceptor()->GetPersistentEmailHash("bo.b@gmail.com"),
            interceptor()->GetPersistentEmailHash("bob@gmail.com"));
  // Dots are removed only for gmail accounts.
  EXPECT_NE(interceptor()->GetPersistentEmailHash("alice@example.com"),
            interceptor()->GetPersistentEmailHash("al.ice@example.com"));
}

// Interception other than the profile switch require at least 2 accounts.
TEST_F(DiceWebSigninInterceptorTest, NoInterceptionWithOneAccount) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@gmail.com");
  // Interception aborts even if the account info is not available.
  ASSERT_FALSE(
      identity_test_env()
          ->identity_manager()
          ->FindExtendedAccountInfoByAccountId(account_info.GetAccountId())
          .IsValid());
  // Suppress the signin bubble.
  SigninPrefs(*profile()->GetPrefs())
      .SetChromeSigninInterceptionUserChoice(
          account_info.GetGaiaId(), ChromeSigninUserChoice::kDoNotSignin);

  TestSingleAccountSynchronousInterception(
      account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kAbortSingleAccount);
}

// When profile creation is disallowed, profile switch interception is still
// enabled, but others are disabled.
TEST_F(DiceWebSigninInterceptorTest, ProfileCreationDisallowed) {
  base::HistogramTester histogram_tester;
  g_browser_process->local_state()->SetBoolean(prefs::kBrowserAddPersonEnabled,
                                               false);
  // Setup for profile switch interception.
  std::string email = "bob@example.com";
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(email);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  AccountInfo other_account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&other_account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(other_account_info);
  Profile* profile_2 = CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* entry =
      profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_2->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->SetAuthInfo(account_info.GetGaiaId(), base::UTF8ToUTF16(email),
                     /*is_consented_primary_account=*/false);

  // Suppress the signin bubble.
  SigninPrefs(*profile()->GetPrefs())
      .SetChromeSigninInterceptionUserChoice(
          other_account_info.GetGaiaId(), ChromeSigninUserChoice::kDoNotSignin);

  // Interception that would offer creating a new profile does not work,
  // even when primary_is_connected == kFalse explicitly demands separation.
  TestLinkedAccountsSynchronousInterception(
      other_account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kFalse,
      SigninInterceptionHeuristicOutcome::kAbortProfileCreationDisallowed);

  // Profile switch interception still works.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch,
      account_info, AccountInfo());
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
}

TEST_F(DiceWebSigninInterceptorTest, WaitForAccountInfoAvailable) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  EXPECT_FALSE(interceptor()
                   ->GetHeuristicOutcome(/*is_new_account=*/true,
                                         /*is_chrome_signin=*/false,
                                         account_info.GetEmail())
                   .has_value());
  MaybeIntercept(account_info.GetAccountId());
  // Delegate was not called yet.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Account info becomes available, interception happens.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
}

TEST_F(DiceWebSigninInterceptorTest, AccountInfoAlreadyAvailable) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account info is already available, interception happens immediately.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptEnterprise, 1);
}

TEST_F(DiceWebSigninInterceptorTest, MultiUserInterception) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account info is already available, interception happens immediately.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kMultiUser, account_info,
      primary_account_info);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptMultiUser, 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiUserInterceptionPrimaryNotConnectedSameName) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&primary_account_info);
  primary_account_info =
      AccountInfo::Builder(primary_account_info).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob.work@example.com");
  MakeValidAccountInfo(&account_info);
  account_info = AccountInfo::Builder(account_info).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // When primary_is_connected is kUnknown (default), same given names abort
  // interception with kAbortAccountInfoNotCompatible after waiting for info.
  {
    SCOPED_TRACE("kUnknown aborts when given names match");
    TestLinkedAccountsAsynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        /*primary_is_connected=*/signin::Tribool::kUnknown,
        SigninInterceptionHeuristicOutcome::kAbortAccountInfoNotCompatible);
  }

  interceptor()->Reset();

  // When primary_is_connected is kFalse, GetHeuristicOutcome synchronously
  // returns kInterceptMultiUser and interception is enforced despite same given
  // name.
  // Note: Asynchronous heuristic evaluation cannot occur for
  // signin::Tribool::kFalse because GetHeuristicOutcome() synchronously returns
  // kInterceptMultiUser (bypassing given-name check).
  {
    SCOPED_TRACE(
        "kFalse enforces multi-user interception despite matching given names");
    WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
        WebSigninInterceptor::SigninInterceptionType::kMultiUser, account_info,
        primary_account_info);
    EXPECT_CALL(*mock_delegate(),
                ShowSigninInterceptionBubble(
                    web_contents(), MatchBubbleParameters(expected_parameters),
                    testing::_));
    TestLinkedAccountsSynchronousInterception(
        account_info, /*is_new_account=*/true, /*is_chrome_signin=*/false,
        /*primary_is_connected=*/signin::Tribool::kFalse,
        SigninInterceptionHeuristicOutcome::kInterceptMultiUser);
  }
}

TEST_F(DiceWebSigninInterceptorTest,
       InterceptionPrimaryNotConnectedNoPrimaryAccount) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account is valid and primary account is not set (Chrome is unsigned in).
  ASSERT_TRUE(account_info.IsValid());
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kChromeSignin,
      /*intercepted_account=*/account_info,
      /*primary_account=*/AccountInfo());
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  auto expected_outcome =
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin;
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kFalse);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true, /*is_chrome_signin=*/false,
                account_info.GetEmail(), account_info.GetGaiaId(), nullptr,
                /*primary_is_connected=*/signin::Tribool::kFalse),
            expected_outcome);
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                      expected_outcome, 1);

  EXPECT_EQ(interceptor()->is_interception_in_progress(),
            SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
}

TEST_F(DiceWebSigninInterceptorTest,
       AccountInfoAndCapabilitiesAlreadyAvailable) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account info is already available, interception happens immediately.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptEnterprise, 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       AccountInfoAlreadyAvailableWaitForCapabilities) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfoWithoutCapabilities(&account_info, "example.com");
  EXPECT_FALSE(interceptor()
                   ->GetHeuristicOutcome(/*is_new_account=*/true,
                                         /*is_chrome_signin=*/false,
                                         account_info.GetEmail())
                   .has_value());
  MaybeIntercept(account_info.GetAccountId());
  // Delegate was not called yet.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Account capabilities become available, interception happens.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MakeValidAccountCapabilities(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
}

TEST_F(DiceWebSigninInterceptorTest,
       AccountCapabilitiesAlreadyAvailableWaitForInfo) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountCapabilities(&account_info);
  EXPECT_FALSE(interceptor()
                   ->GetHeuristicOutcome(/*is_new_account=*/true,
                                         /*is_chrome_signin=*/false,
                                         account_info.GetEmail())
                   .has_value());
  MaybeIntercept(account_info.GetAccountId());
  // Delegate was not called yet.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Account info becomes available, interception happens.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
}

TEST_F(DiceWebSigninInterceptorTest, WaitForAccountInfoTimeout) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  EXPECT_FALSE(interceptor()
                   ->GetHeuristicOutcome(/*is_new_account=*/true,
                                         /*is_chrome_signin=*/false,
                                         account_info.GetEmail())
                   .has_value());
  MaybeIntercept(account_info.GetAccountId());
  // Delegate was not called yet.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // No interception happens, as we time out without the required info.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  task_environment()->FastForwardBy(base::Seconds(5));
}

TEST_F(DiceWebSigninInterceptorTest, AccountInfoRemovedWhileWaiting) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  EXPECT_FALSE(interceptor()
                   ->GetHeuristicOutcome(/*is_new_account=*/true,
                                         /*is_chrome_signin=*/false,
                                         account_info.GetEmail())
                   .has_value());
  MaybeIntercept(account_info.GetAccountId());
  // Delegate was not called yet, interception is in progress.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // Clear primary account.
  identity_test_env()->EnableRemovalOfExtendedAccountInfo();
  identity_test_env()->RemoveRefreshTokenForAccount(
      account_info.GetAccountId());

  // Interception is cancelled.
  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortSignedOut, 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       RefreshTokenRemovedWithoutExtendedInfoRemovalWhileWaiting) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MaybeIntercept(account_info.GetAccountId());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // Remove the refresh token without enabling extended account info removal.
  // `OnRefreshTokenRemovedForAccount` should immediately abort interception and
  // cancel the 5s timeout so it does not later look up a missing account.
  identity_test_env()->RemoveRefreshTokenForAccount(
      account_info.GetAccountId());

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  task_environment()->FastForwardBy(base::Seconds(5));
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortSignedOut, 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       MaybeInterceptAfterAccountRemovedAbortsSignedOut) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  CoreAccountId account_id = account_info.GetAccountId();

  identity_test_env()->EnableRemovalOfExtendedAccountInfo();
  identity_test_env()->RemoveRefreshTokenForAccount(account_id);

  MaybeIntercept(account_id);
  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  task_environment()->FastForwardBy(base::Seconds(5));
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortSignedOut, 1);
}

TEST_F(DiceWebSigninInterceptorTest, WaitForAccountCapabilitiesTimeout) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfoWithoutCapabilities(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  EXPECT_FALSE(interceptor()
                   ->GetHeuristicOutcome(/*is_new_account=*/true,
                                         /*is_chrome_signin=*/false,
                                         account_info.GetEmail())
                   .has_value());
  MaybeIntercept(account_info.GetAccountId());

  // Delegate was not called yet.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Interception happens, as capabilities are not required.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise, account_info,
      primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  task_environment()->FastForwardBy(base::Seconds(5));
}

TEST_F(DiceWebSigninInterceptorTest,
       ConsumerAccountForcedEnterpriseInterceptionOnEmptyProfile) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("notexample.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@gmail.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account info is already available, interception happens immediately.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/true, /*show_managed_disclaimer=*/false);
  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced, 1);

  // Signin.SignIn.Offered should be recorded for enterprise.
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Offered",
      signin_metrics::AccessPoint::kEnterpriseDialogAfterSigninInterception, 1);

  ASSERT_TRUE(bubble_callback);
  // Signin.SignIn.Started should not be recorded yet.
  histogram_tester.ExpectTotalCount("Signin.SignIn.Started", 0);

  // Simulate user accepting the bubble.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);

  // Signin.SignIn.Started should now be recorded.
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Started",
      signin_metrics::AccessPoint::kEnterpriseDialogAfterSigninInterception, 1);
}

TEST_F(
    DiceWebSigninInterceptorTest,
    ConsumerAccountForcedEnterpriseInterceptionOnEmptyProfile_AcceptWithExistingProfile) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("notexample.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@gmail.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account info is already available, interception happens immediately.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/true, /*show_managed_disclaimer=*/false);
  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced, 1);

  // Signin.SignIn.Offered should be recorded for enterprise.
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Offered",
      signin_metrics::AccessPoint::kEnterpriseDialogAfterSigninInterception, 1);

  ASSERT_TRUE(bubble_callback);
  // Signin.SignIn.Started should not be recorded yet.
  histogram_tester.ExpectTotalCount("Signin.SignIn.Started", 0);

  // Simulate user accepting the bubble with existing profile.
  std::move(bubble_callback)
      .Run(SigninInterceptionResult::kAcceptedWithExistingProfile);

  // Signin.SignIn.Started should now be recorded under
  // kEnterpriseDialogAfterSigninInterception.
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Started",
      signin_metrics::AccessPoint::kEnterpriseDialogAfterSigninInterception, 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       ConsumerAccountForcedEnterpriseInterceptionOnEmptyProfile_Declined) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("notexample.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@gmail.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, AccountInfo(), SkColor(),
      /*show_link_data_option=*/true, /*show_managed_disclaimer=*/false);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_))
      .WillOnce(testing::WithArg<2>(
          [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
            std::move(callback).Run(SigninInterceptionResult::kDeclined);
            return nullptr;
          }));

  MaybeIntercept(account_info.GetAccountId());
  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_FALSE(profile()
                   ->GetPrefs()
                   ->GetDict(prefs::kProfileCreationInterceptionDeclined)
                   .empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.Enterprise.WorkProfile.ProfileCreatedwithPolicyUnset", false, 1);

  // Account removal is deferred via `PostTask()` and does not happen
  // synchronously.
  EXPECT_TRUE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
        account_info.GetAccountId());
  }));
}

TEST_F(DiceWebSigninInterceptorTest,
       ForcedEnterpriseInterceptionBubbleNotDisplayedDuringCapabilitiesUpdate) {
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict");
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfoWithoutCapabilities(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  policy::UserManagementStatus management_status;
  management_status.is_account_managed = true;
  management_status.is_chrome_profile_management_enabled = true;
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      management_status);

  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // Simulate the delegate synchronously reporting `kNotDisplayed` (for example,
  // when the `WebContents` is no longer attached to a browser tab) when the
  // account capabilities update arrives.
  EXPECT_CALL(
      *mock_delegate(),
      ShowSigninInterceptionBubble(
          web_contents(),
          testing::Field(
              &WebSigninInterceptor::Delegate::BubbleParameters::
                  interception_type,
              WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced),
          testing::_))
      .WillOnce(testing::WithArg<2>(
          [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
            std::move(callback).Run(SigninInterceptionResult::kNotDisplayed);
            return nullptr;
          }));

  MakeValidAccountCapabilities(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetDict(prefs::kProfileCreationInterceptionDeclined)
                  .empty());
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedWithPolicySet", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedwithPolicyUnset", 0);

  // Account removal is deferred via `PostTask()` and does not happen
  // synchronously.
  EXPECT_TRUE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
        account_info.GetAccountId());
  }));
}

TEST_F(DiceWebSigninInterceptorTest,
       ForcedEnterpriseInterceptionResetRemovesAccountViaPostTask) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  policy::UserManagementStatus management_status;
  management_status.is_account_managed = true;
  management_status.is_chrome_profile_management_enabled = true;
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      management_status);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies("primary_account"));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(
      *mock_delegate(),
      ShowSigninInterceptionBubble(
          web_contents(),
          testing::Field(
              &WebSigninInterceptor::Delegate::BubbleParameters::
                  interception_type,
              WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced),
          testing::_))
      .WillOnce(testing::WithArg<2>(
          [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
            return std::make_unique<DeclineOnDestroyBubbleHandle>(
                std::move(callback));
          }));

  MaybeIntercept(account_info.GetAccountId());
  ASSERT_TRUE(interceptor()->is_interception_in_progress());
  ASSERT_TRUE(interceptor()->has_interception_bubble_handle_for_testing());

  // Destroying the bubble handle inside `Reset()` must not re-enter the
  // interceptor; user-choice metrics and the decline count pref are skipped,
  // while the automatic cleanup still schedules account removal.
  interceptor()->Reset();

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetDict(prefs::kProfileCreationInterceptionDeclined)
                  .empty());
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedwithPolicyUnset", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedWithPolicySet", 0);

  // Outside profile destruction, account removal remains deferred via
  // `PostTask()`.
  EXPECT_TRUE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
        account_info.GetAccountId());
  }));
}

TEST_F(
    DiceWebSigninInterceptorTest,
    ForcedEnterpriseInterceptionProfileDestroyedRemovesAccountSynchronously) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  policy::UserManagementStatus management_status;
  management_status.is_account_managed = true;
  management_status.is_chrome_profile_management_enabled = true;
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      management_status);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies("primary_account"));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(
      *mock_delegate(),
      ShowSigninInterceptionBubble(
          web_contents(),
          testing::Field(
              &WebSigninInterceptor::Delegate::BubbleParameters::
                  interception_type,
              WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced),
          testing::_))
      .WillOnce(testing::WithArg<2>(
          [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
            return std::make_unique<DeclineOnDestroyBubbleHandle>(
                std::move(callback));
          }));

  MaybeIntercept(account_info.GetAccountId());
  ASSERT_TRUE(interceptor()->is_interception_in_progress());
  ASSERT_TRUE(interceptor()->has_interception_bubble_handle_for_testing());

  // On profile destruction (before `KeyedService::Shutdown()` runs), account
  // removal must happen synchronously so peer `IdentityManager` observers
  // still receive notifications before teardown.
  profile()->MaybeSendDestroyedNotification();

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_FALSE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetDict(prefs::kProfileCreationInterceptionDeclined)
                  .empty());
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedwithPolicyUnset", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedWithPolicySet", 0);

  // Subsequent `KeyedService::Shutdown()` is a clean no-op.
  interceptor()->Shutdown();
  EXPECT_FALSE(interceptor()->is_interception_in_progress());
}

TEST_F(
    DiceWebSigninInterceptorTest,
    ForcedEnterpriseInterceptionReauthProfileDestroyedClearsPrimaryAndRemovesAccount) {
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  policy::UserManagementStatus management_status;
  management_status.is_account_managed = true;
  management_status.is_chrome_profile_management_enabled = true;
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      management_status);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies("primary_account"));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(
      *mock_delegate(),
      ShowSigninInterceptionBubble(
          web_contents(),
          testing::Field(
              &WebSigninInterceptor::Delegate::BubbleParameters::
                  interception_type,
              WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced),
          testing::_))
      .WillOnce(testing::WithArg<2>(
          [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
            return std::make_unique<DeclineOnDestroyBubbleHandle>(
                std::move(callback));
          }));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/false,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());
  ASSERT_TRUE(interceptor()->has_interception_bubble_handle_for_testing());
  ASSERT_TRUE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  profile()->MaybeSendDestroyedNotification();

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  EXPECT_FALSE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetDict(prefs::kProfileCreationInterceptionDeclined)
                  .empty());
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedwithPolicyUnset", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedWithPolicySet", 0);
}

TEST_F(
    DiceWebSigninInterceptorTest,
    ForcedEnterpriseInterceptionAcceptedProfileDestroyedBeforeProfileCreated) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  policy::UserManagementStatus management_status;
  management_status.is_account_managed = true;
  management_status.is_chrome_profile_management_enabled = true;
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      management_status);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies("primary_account"));

  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(
      *mock_delegate(),
      ShowSigninInterceptionBubble(
          web_contents(),
          testing::Field(
              &WebSigninInterceptor::Delegate::BubbleParameters::
                  interception_type,
              WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced),
          testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  MaybeIntercept(account_info.GetAccountId());
  ASSERT_TRUE(bubble_callback);

  // User accepts new profile creation, but profile destruction occurs before
  // the new profile finishes creating and moving the account. The automatic
  // cleanup must still remove the forced account synchronously.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);
  interceptor()->OnDiceSigninSessionComplete(account_info.GetAccountId(), {});
  ASSERT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  ASSERT_TRUE(interceptor()->is_interception_in_progress());
  ASSERT_TRUE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));

  profile()->MaybeSendDestroyedNotification();

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_FALSE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  EXPECT_FALSE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));
}

TEST_F(DiceWebSigninInterceptorTest,
       EnterpriseAcceptManagementProfileDestroyedDoesNotClearOrRemoveAccount) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  policy::UserManagementStatus management_status;
  management_status.is_account_managed = true;
  management_status.is_chrome_profile_management_enabled = true;
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      management_status);
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(""));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(),
                  testing::Field(&WebSigninInterceptor::Delegate::
                                     BubbleParameters::interception_type,
                                 WebSigninInterceptor::SigninInterceptionType::
                                     kEnterpriseAcceptManagement),
                  testing::_))
      .WillOnce(testing::WithArg<2>(
          [](base::OnceCallback<void(SigninInterceptionResult)> callback) {
            return std::make_unique<DeclineOnDestroyBubbleHandle>(
                std::move(callback));
          }));

  MaybeIntercept(account_info.GetAccountId());
  ASSERT_TRUE(interceptor()->is_interception_in_progress());
  ASSERT_TRUE(interceptor()->has_interception_bubble_handle_for_testing());

  // Even if the account signs in via another flow while the accept-management
  // dialog is open, teardown must not sign out the profile or remove the
  // account.
  identity_test_env()->SetPrimaryAccount(account_info.GetEmail(),
                                         signin::ConsentLevel::kSignin);

  profile()->MaybeSendDestroyedNotification();
  interceptor()->Shutdown();
  // Drain any tasks already posted to the current sequence to confirm no
  // deferred account removal or sign-out was scheduled either.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  EXPECT_TRUE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          account_info.GetAccountId()));
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetDict(prefs::kProfileCreationInterceptionDeclined)
                  .empty());
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedWithPolicySet", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.Enterprise.WorkProfile.ProfileCreatedwithPolicyUnset", 0);
}

TEST_F(DiceWebSigninInterceptorTest, ConsumerAccountAllowedOnEmptyProfile) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("gmail.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@gmail.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Suppress the signin bubble.
  SigninPrefs(*profile()->GetPrefs())
      .SetChromeSigninInterceptionUserChoice(
          account_info.GetGaiaId(), ChromeSigninUserChoice::kDoNotSignin);

  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortSingleAccount, 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       ConsumerAccountForcedEnterpriseInterceptionOnManagedProfile) {
  base::ListValue profile_separation_exception_list;
  profile_separation_exception_list.Append(base::Value("notexample.com"));
  profile()->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                 std::move(profile_separation_exception_list));

  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "bob@example.com", signin::ConsentLevel::kSignin);
  primary_account_info = AccountInfo::Builder(primary_account_info)
                             .SetHostedDomain("example.com")
                             .Build();
  AccountCapabilitiesTestMutator(&primary_account_info)
      .set_is_subject_to_account_level_enterprise_policies(true);
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_info);

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@gmail.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account info is already available, interception happens immediately.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, primary_account_info, SkColor(),
      /*show_link_data_option=*/false, /*show_managed_disclaimer=*/false);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(account_info.GetAccountId());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced, 1);
}

TEST_F(DiceWebSigninInterceptorTest, StateResetTest) {
  // This is a simplification of the equality check. There is no need to
  // implement a full exhaustive check for the test.
  auto AreStatesEqual =
      [](const DiceWebSigninInterceptor::ResetableState* state1,
         const DiceWebSigninInterceptor::ResetableState* state2) {
        return state1->is_interception_in_progress_ ==
               state2->is_interception_in_progress_;
      };

  // Create the default values to be compared to.
  DiceWebSigninInterceptor::ResetableState default_values;

  DiceWebSigninInterceptor::ResetableState* state_ =
      interceptor()->state_.get();
  // Ensure initial default values.
  EXPECT_TRUE(AreStatesEqual(state_, &default_values));

  // Simulate default state value modifications
  state_->is_interception_in_progress_ = true;

  ASSERT_FALSE(AreStatesEqual(state_, &default_values));

  // Reset and check the default values equality.
  interceptor()->Reset();

  // Values should be properly reset to default values.
  EXPECT_TRUE(AreStatesEqual(interceptor()->state_.get(), &default_values));
}

// Tests the recording of metrics relating to the supervised user capability.
class DiceWebSigninInterceptorTestSupervisionMetrics
    : public DiceWebSigninInterceptorTest,
      public testing::WithParamInterface<
          std::tuple<signin::Tribool,
                     WebSigninInterceptor::SigninInterceptionType>> {
 public:
  signin::Tribool IsSupervisedUser() { return std::get<0>(GetParam()); }
  WebSigninInterceptor::SigninInterceptionType GetInterceptionType() {
    return std::get<1>(GetParam());
  }
};

// helper
std::string InterceptionTypeString(
    WebSigninInterceptor::SigninInterceptionType interception_type) {
  switch (interception_type) {
    case WebSigninInterceptor::SigninInterceptionType::kChromeSignin:
      return "ChromeSignin";
    case WebSigninInterceptor::SigninInterceptionType::kMultiUser:
      return "MultiUser";
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitch:
      return "ProfileSwitch";
    default:
      return "";
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DiceWebSigninInterceptorTestSupervisionMetrics,
    testing::Combine(
        testing::Values(signin::Tribool::kTrue,
                        signin::Tribool::kFalse,
                        signin::Tribool::kUnknown),
        testing::Values(
            WebSigninInterceptor::SigninInterceptionType::kChromeSignin,
            WebSigninInterceptor::SigninInterceptionType::kMultiUser,
            WebSigninInterceptor::SigninInterceptionType::kProfileSwitch)),
    [](const auto& info) {
      std::string name = "";
      switch (std::get<0>(info.param)) {
        case signin::Tribool::kTrue:
          name += "ForSupervisedUser";
          break;
        case signin::Tribool::kFalse:
          name += "ForRegularUser";
          break;
        case signin::Tribool::kUnknown:
          name += "ForUnknownSupervision";
          break;
      }
      name += InterceptionTypeString(std::get<1>(info.param));
      return name;
    });

TEST_P(DiceWebSigninInterceptorTestSupervisionMetrics, RecordMetrics) {
  base::HistogramTester histogram_tester;

  std::string intercepted_account_email = "alice@example.com";
  std::string other_account_email = "bob@example.com";

  AccountInfo other_account_info;
  if (GetInterceptionType() ==
      WebSigninInterceptor::SigninInterceptionType::kMultiUser) {
    // For the multi-use case, set the other account as the primary account.
    other_account_info = identity_test_env()->MakePrimaryAccountAvailable(
        other_account_email, signin::ConsentLevel::kSignin);
  }

  AccountInfo intercepted_account_info =
      identity_test_env()->MakeAccountAvailable(intercepted_account_email);
  MakeValidAccountInfoWithoutCapabilities(&intercepted_account_info);

  // Set supervised user capabilities and expectations.
  AccountCapabilitiesTestMutator mutator(&intercepted_account_info);
  mutator.set_is_subject_to_account_level_enterprise_policies(false);
  SinginInterceptSupervisionState expected_state;
  switch (IsSupervisedUser()) {
    case (signin::Tribool::kTrue):
      mutator.set_is_subject_to_parental_controls(true);
      expected_state = SinginInterceptSupervisionState::kSupervisedUser;
      break;
    case (signin::Tribool::kFalse):
      mutator.set_is_subject_to_parental_controls(false);
      expected_state = SinginInterceptSupervisionState::kRegularUser;
      break;
    case (signin::Tribool::kUnknown):
      expected_state = SinginInterceptSupervisionState::kUnknownSupervision;
      break;
  }
  identity_test_env()->UpdateAccountInfoForAccount(intercepted_account_info);

  if (GetInterceptionType() ==
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch) {
    // For the profile switch case, create an existing profile for the account
    // to be intercepted.
    Profile* profile_2 = CreateTestingProfile("Profile 2");
    ProfileAttributesEntry* entry =
        profile_attributes_storage()->GetProfileAttributesWithPath(
            profile_2->GetPath());
    ASSERT_NE(entry, nullptr);
    entry->SetAuthInfo(intercepted_account_info.GetGaiaId(),
                       base::UTF8ToUTF16(intercepted_account_email),
                       /*is_consented_primary_account=*/false);
  }

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      GetInterceptionType(), intercepted_account_info, other_account_info);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MaybeIntercept(intercepted_account_info.GetAccountId());

  if (IsSupervisedUser() == signin::Tribool::kUnknown) {
    // Timeout the capabilities and account info fetching, as this is the case
    // the supervised user capability is still unknown.
    task_environment()->FastForwardBy(base::Seconds(5));
  }

  int expected_count_multiuser =
      GetInterceptionType() ==
              WebSigninInterceptor::SigninInterceptionType::kMultiUser
          ? 1
          : 0;
  int expected_count_signin =
      GetInterceptionType() ==
              WebSigninInterceptor::SigninInterceptionType::kChromeSignin
          ? 1
          : 0;
  int expected_count_switch =
      GetInterceptionType() ==
              WebSigninInterceptor::SigninInterceptionType::kProfileSwitch
          ? 1
          : 0;
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.Heuristic.SupervisionState.ChromeSignin",
      expected_state, expected_count_signin);
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.Heuristic.SupervisionState.MultiUser", expected_state,
      expected_count_multiuser);
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.Heuristic.SupervisionState.Switch", expected_state,
      expected_count_switch);
}

TEST_F(DiceWebSigninInterceptorTest,
       InterceptShouldShowChromeSigninBubbleOnAccountSigninAndChromeSignOut) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account is valid.
  ASSERT_TRUE(account_info.IsValid());
  // Primary account is not set, Chrome is not signed in.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kChromeSignin,
      /*intercepted_account=*/account_info,
      /*primary_account=*/AccountInfo());
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  auto expected_outcome =
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin;
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true,
                /*is_chrome_signin=*/false, account_info.GetEmail(),
                account_info.GetGaiaId()),
            expected_outcome);
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                      expected_outcome, 1);

  EXPECT_EQ(interceptor()->is_interception_in_progress(),
            SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
}

TEST_F(DiceWebSigninInterceptorTest,
       InterceptShouldShowChromeSigninReauthAccountInfoAvailable) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account is valid.
  ASSERT_TRUE(account_info.IsValid());
  // Primary account is not set, Chrome is not signed in.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kChromeSignin,
      /*intercepted_account=*/account_info,
      /*primary_account=*/AccountInfo());
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  auto expected_outcome =
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin;
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/false, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true,
                /*is_chrome_signin=*/false, account_info.GetEmail(),
                account_info.GetGaiaId()),
            expected_outcome);
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                      expected_outcome, 1);

  EXPECT_EQ(interceptor()->is_interception_in_progress(),
            SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
}

TEST_F(DiceWebSigninInterceptorTest, EnforceManagedAccountAsPrimaryReauth) {
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies(
          policy::ProfileSeparationSettings::ENFORCED, std::nullopt));

  // Reauth intercepted if enterprise confirmation not shown yet for forced
  // managed separation.
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  MakeValidAccountInfo(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Check that interception works otherwise, as a sanity check.
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced,
      account_info, account_info, SkColor(),
      /*show_link_data_option=*/true, /*show_managed_disclaimer=*/true);
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  TestSingleAccountAsynchronousInterception(
      account_info, /*is_new_account=*/false, /*is_chrome_signin=*/false,
      SigninInterceptionHeuristicOutcome::kInterceptEnterpriseForced);
}

TEST_F(DiceWebSigninInterceptorTest,
       InterceptShouldShowChromeSigninReauthWaitOnAccountInfo) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  // Primary account is not set, Chrome is not signed in.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  auto expected_outcome =
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin;
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_EQ(interceptor()->is_interception_in_progress(), true);
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kChromeSignin,
      /*intercepted_account=*/account_info,
      /*primary_account=*/AccountInfo());
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                      expected_outcome, 1);

  EXPECT_EQ(interceptor()->is_interception_in_progress(),
            SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
}

TEST_F(DiceWebSigninInterceptorTest,
       InterceptShouldShowChromeSigninBubbleSecondaryAccount) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  // Account is valid.
  ASSERT_TRUE(account_info.IsValid());
  // Primary account is not set, Chrome is not signed in.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      WebSigninInterceptor::SigninInterceptionType::kChromeSignin,
      /*intercepted_account=*/account_info,
      /*primary_account=*/AccountInfo());
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  auto expected_outcome =
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin;
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true,
                /*is_chrome_signin=*/false, account_info.GetEmail(),
                account_info.GetGaiaId()),
            expected_outcome);
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                      expected_outcome, 1);

  EXPECT_EQ(interceptor()->is_interception_in_progress(),
            SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
}

class DiceWebSigninInterceptorTestWithAccountPreview
    : public DiceWebSigninInterceptorTest,
      public testing::WithParamInterface<
          WebSigninInterceptor::SigninInterceptionType> {
 public:
  DiceWebSigninInterceptorTestWithAccountPreview() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {switches::kEnableAccountPreviewPreferredAccount,
         switches::kEnableAccountPreviewPreferredAccountIntercept},
        /*disabled_features=*/{});
  }

  WebSigninInterceptor::SigninInterceptionType GetInterceptionType() const {
    return GetParam();
  }

  AccountInfo SetUpPrimaryAccountIfNeeded() {
    if (GetInterceptionType() ==
        WebSigninInterceptor::SigninInterceptionType::kMultiUser) {
      return identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
    }
    return AccountInfo();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(DiceWebSigninInterceptorTestWithAccountPreview,
       InterceptBubbleWithAccountPreviewData) {
  base::HistogramTester histogram_tester;
  auto fake_service = std::make_unique<signin::TestAccountPreviewDataService>();
  fake_service->set_defer_callbacks(true);
  signin::TestAccountPreviewDataService* raw_fake_service = fake_service.get();
  AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting(
          [&](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::move(fake_service);
          }));

  AccountInfo primary_account_info = SetUpPrimaryAccountIfNeeded();
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  signin::AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::BOOKMARKS, signin::SyncDataQuartile::kAboveQ3});
  pref.other_device_info = signin::PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE};

  constexpr base::TimeDelta kFetchDuration = base::Milliseconds(150);
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      GetInterceptionType(),
      /*intercepted_account=*/account_info,
      /*primary_account=*/primary_account_info,
      /*profile_highlight_color=*/SkColor(),
      /*show_link_data_option=*/false,
      /*show_managed_disclaimer=*/false,
      /*account_preview_preference=*/pref,
      /*account_preview_fetch_duration=*/kFetchDuration);

  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  EXPECT_TRUE(raw_fake_service->has_pending_callback());
  task_environment()->FastForwardBy(kFetchDuration);
  raw_fake_service->TriggerCallback(pref);

  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.AccountPreview.TimedOut", false, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.Intercept.AccountPreview.ResponseTime", 1);
}

TEST_P(DiceWebSigninInterceptorTestWithAccountPreview,
       InterceptBubbleWithAccountPreviewDataSupervisedAccount) {
  base::HistogramTester histogram_tester;
  auto fake_service = std::make_unique<signin::TestAccountPreviewDataService>();
  fake_service->set_defer_callbacks(true);
  signin::TestAccountPreviewDataService* raw_fake_service = fake_service.get();
  AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting(
          [&](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::move(fake_service);
          }));

  AccountInfo primary_account_info = SetUpPrimaryAccountIfNeeded();
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfoWithoutCapabilities(&account_info);
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_is_subject_to_parental_controls(true);
  mutator.set_is_subject_to_account_level_enterprise_policies(false);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      GetInterceptionType(),
      /*intercepted_account=*/account_info,
      /*primary_account=*/primary_account_info,
      /*profile_highlight_color=*/SkColor(),
      /*show_link_data_option=*/false,
      /*show_managed_disclaimer=*/false,
      /*account_preview_preference=*/std::nullopt);

  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  // For supervised accounts, account preview data is not fetched, so no
  // callback should be pending, and the bubble is shown immediately.
  EXPECT_FALSE(raw_fake_service->has_pending_callback());

  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectTotalCount("Signin.Intercept.AccountPreview.TimedOut",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Signin.Intercept.AccountPreview.ResponseTime", 0);
}

TEST_P(DiceWebSigninInterceptorTestWithAccountPreview,
       InterceptBubbleWithAccountPreviewDataTimeout) {
  base::HistogramTester histogram_tester;
  auto fake_service = std::make_unique<signin::TestAccountPreviewDataService>();
  fake_service->set_defer_callbacks(true);
  signin::TestAccountPreviewDataService* raw_fake_service = fake_service.get();
  AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting(
          [&](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::move(fake_service);
          }));

  AccountInfo primary_account_info = SetUpPrimaryAccountIfNeeded();
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  const base::TimeDelta kTimeout =
      switches::kAccountPreviewPreferredAccountInterceptFetchTimeout.Get();
  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      GetInterceptionType(),
      /*intercepted_account=*/account_info,
      /*primary_account=*/primary_account_info,
      /*profile_highlight_color=*/SkColor(),
      /*show_link_data_option=*/false,
      /*show_managed_disclaimer=*/false,
      /*account_preview_preference=*/std::nullopt,
      /*account_preview_fetch_duration=*/kTimeout);

  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  EXPECT_TRUE(raw_fake_service->has_pending_callback());
  task_environment()->FastForwardBy(kTimeout);

  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.AccountPreview.TimedOut", true, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.Intercept.AccountPreview.ResponseTime", 1);
}

TEST_P(DiceWebSigninInterceptorTestWithAccountPreview,
       InterceptBubbleWithAccountPreviewDataZeroTimeout) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewPreferredAccountIntercept,
      {{switches::kAccountPreviewPreferredAccountInterceptFetchTimeout.name,
        "0s"}});

  base::HistogramTester histogram_tester;
  auto fake_service = std::make_unique<signin::TestAccountPreviewDataService>();
  fake_service->set_defer_callbacks(true);
  signin::TestAccountPreviewDataService* raw_fake_service = fake_service.get();
  AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([&fake_service](content::BrowserContext*)
                                     -> std::unique_ptr<KeyedService> {
        return std::move(fake_service);
      }));

  AccountInfo primary_account_info = SetUpPrimaryAccountIfNeeded();
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      GetInterceptionType(),
      /*intercepted_account=*/account_info,
      /*primary_account=*/primary_account_info,
      /*profile_highlight_color=*/SkColor(),
      /*show_link_data_option=*/false,
      /*show_managed_disclaimer=*/false,
      /*account_preview_preference=*/std::nullopt,
      /*account_preview_fetch_duration=*/base::Seconds(0));

  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  EXPECT_TRUE(raw_fake_service->has_pending_callback());
  task_environment()->FastForwardBy(base::Seconds(0));

  // Even if the service returns data later, the bubble was already shown
  // without preview data.
  signin::AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::BOOKMARKS, signin::SyncDataQuartile::kAboveQ3});
  raw_fake_service->TriggerCallback(pref);

  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.AccountPreview.TimedOut", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Signin.Intercept.AccountPreview.ResponseTime", base::Seconds(0), 1);
}

TEST_P(DiceWebSigninInterceptorTestWithAccountPreview,
       InterceptBubbleWithAccountPreviewDataDelayedCallbackAfterReset) {
  auto fake_service = std::make_unique<signin::TestAccountPreviewDataService>();
  fake_service->set_defer_callbacks(true);
  signin::TestAccountPreviewDataService* raw_fake_service = fake_service.get();
  AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting(
          [&](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::move(fake_service);
          }));

  AccountInfo primary_account_info = SetUpPrimaryAccountIfNeeded();
  AccountInfo account_info_a =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info_a);
  account_info_a =
      AccountInfo::Builder(account_info_a).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_a);

  AccountInfo account_info_b =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&account_info_b);
  account_info_b =
      AccountInfo::Builder(account_info_b).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info_b);

  signin::AccountPreviewDataService::AccountPreviewPreference pref_a;
  pref_a.preferred_data_types.push_back(
      {syncer::BOOKMARKS, signin::SyncDataQuartile::kAboveQ3});
  pref_a.other_device_info = signin::PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE};

  signin::AccountPreviewDataService::AccountPreviewPreference pref_b;
  pref_b.preferred_data_types.push_back(
      {syncer::PASSWORDS, signin::SyncDataQuartile::kAboveQ3});
  pref_b.other_device_info = signin::PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP};

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters_b(
      GetInterceptionType(),
      /*intercepted_account=*/account_info_b,
      /*primary_account=*/primary_account_info,
      /*profile_highlight_color=*/SkColor(),
      /*show_link_data_option=*/false,
      /*show_managed_disclaimer=*/false,
      /*account_preview_preference=*/pref_b,
      /*account_preview_fetch_duration=*/base::Milliseconds(0));

  // Interception 1 starts for Account A.
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info_a.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  EXPECT_TRUE(raw_fake_service->has_pending_callback());
  auto delayed_callback_a = raw_fake_service->TakePendingCallback();

  // Interception 1 is reset while the fetch is in progress.
  interceptor()->Reset();

  // Interception 2 starts for Account B.
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info_b.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  EXPECT_TRUE(raw_fake_service->has_pending_callback());

  // Bubble should only be shown for Account B, not Account A.
  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters_b),
                  testing::_));

  // The delayed callback for Account A finally fires. Since the weak pointer
  // was invalidated during Reset(), this should NOT show the bubble for Account
  // A.
  std::move(delayed_callback_a).Run(pref_a);

  // The callback for Account B fires and displays the bubble for Account B.
  raw_fake_service->TriggerCallback(pref_b);

  testing::Mock::VerifyAndClearExpectations(mock_delegate());
}

TEST_P(DiceWebSigninInterceptorTestWithAccountPreview,
       InterceptBubbleWithAccountPreviewDataPreferredAccountDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kEnableAccountPreviewPreferredAccount);

  base::HistogramTester histogram_tester;
  auto fake_service = std::make_unique<signin::TestAccountPreviewDataService>();
  fake_service->set_defer_callbacks(true);
  signin::TestAccountPreviewDataService* raw_fake_service = fake_service.get();
  AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([&fake_service](content::BrowserContext*)
                                     -> std::unique_ptr<KeyedService> {
        return std::move(fake_service);
      }));

  AccountInfo primary_account_info = SetUpPrimaryAccountIfNeeded();
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      GetInterceptionType(),
      /*intercepted_account=*/account_info,
      /*primary_account=*/primary_account_info,
      /*profile_highlight_color=*/SkColor(),
      /*show_link_data_option=*/false,
      /*show_managed_disclaimer=*/false,
      /*account_preview_preference=*/std::nullopt);

  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  // `kEnableAccountPreviewPreferredAccountIntercept` has no effect if
  // `kEnableAccountPreviewPreferredAccount` is disabled.
  EXPECT_FALSE(raw_fake_service->has_pending_callback());

  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectTotalCount("Signin.Intercept.AccountPreview.TimedOut",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Signin.Intercept.AccountPreview.ResponseTime", 0);
}

TEST_P(DiceWebSigninInterceptorTestWithAccountPreview,
       InterceptBubbleWithAccountPreviewDataInterceptDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kEnableAccountPreviewPreferredAccountIntercept);

  base::HistogramTester histogram_tester;
  auto fake_service = std::make_unique<signin::TestAccountPreviewDataService>();
  fake_service->set_defer_callbacks(true);
  signin::TestAccountPreviewDataService* raw_fake_service = fake_service.get();
  AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([&fake_service](content::BrowserContext*)
                                     -> std::unique_ptr<KeyedService> {
        return std::move(fake_service);
      }));

  AccountInfo primary_account_info = SetUpPrimaryAccountIfNeeded();
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  WebSigninInterceptor::Delegate::BubbleParameters expected_parameters(
      GetInterceptionType(),
      /*intercepted_account=*/account_info,
      /*primary_account=*/primary_account_info,
      /*profile_highlight_color=*/SkColor(),
      /*show_link_data_option=*/false,
      /*show_managed_disclaimer=*/false,
      /*account_preview_preference=*/std::nullopt);

  EXPECT_CALL(*mock_delegate(),
              ShowSigninInterceptionBubble(
                  web_contents(), MatchBubbleParameters(expected_parameters),
                  testing::_));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  EXPECT_FALSE(raw_fake_service->has_pending_callback());

  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectTotalCount("Signin.Intercept.AccountPreview.TimedOut",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Signin.Intercept.AccountPreview.ResponseTime", 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    DiceWebSigninInterceptorTestWithAccountPreview,
    testing::Values(WebSigninInterceptor::SigninInterceptionType::kChromeSignin,
                    WebSigninInterceptor::SigninInterceptionType::kMultiUser),
    [](const testing::TestParamInfo<
        WebSigninInterceptor::SigninInterceptionType>& info) {
      switch (info.param) {
        case WebSigninInterceptor::SigninInterceptionType::kChromeSignin:
          return "ChromeSignin";
        case WebSigninInterceptor::SigninInterceptionType::kMultiUser:
          return "MultiUser";
        default:
          NOTREACHED();
      }
    });

TEST_F(DiceWebSigninInterceptorTest,
       InterceptShouldNotShowWaitForAccountInfoAvailableMetricRecorded) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  EXPECT_FALSE(interceptor()
                   ->GetHeuristicOutcome(/*is_new_account=*/true,
                                         /*is_chrome_signin=*/false,
                                         account_info.GetEmail())
                   .has_value());
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .Times(0);
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kSettings,
      /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  // Delegate was not called yet.
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  MakeValidAccountInfo(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  auto expected_outcome =
      SigninInterceptionHeuristicOutcome::kAbortAccountInfoNotCompatible;
  EXPECT_EQ(interceptor()->is_interception_in_progress(),
            SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
  histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                      expected_outcome, 1);
}

TEST_F(DiceWebSigninInterceptorTest, NoInterceptionIfPrimaryAccountAlreadySet) {
  // Set up first account.
  const std::string primary_email = "alice@example.com";
  AccountInfo first_account_info =
      identity_test_env()->MakeAccountAvailable(primary_email);
  MakeValidAccountInfo(&first_account_info);
  identity_test_env()->UpdateAccountInfoForAccount(first_account_info);

  // Set up second account.
  AccountInfo second_account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&second_account_info);
  identity_test_env()->UpdateAccountInfoForAccount(second_account_info);

  // Accounts are valid.
  ASSERT_TRUE(first_account_info.IsValid());
  ASSERT_TRUE(second_account_info.IsValid());

  // Set the primary account.
  identity_test_env()->SetPrimaryAccount(primary_email,
                                         signin::ConsentLevel::kSignin);
  ASSERT_TRUE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  // Sign in interception bubble should not be shown because this is not the
  // first account but there is no primary account.
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .Times(0);

  auto expected_outcome =
      SigninInterceptionHeuristicOutcome::kAbortAccountInfoNotCompatible;
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), second_account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin,
      /*is_new_account=*/true, /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_EQ(interceptor()->GetHeuristicOutcome(
                /*is_new_account=*/true,
                /*is_chrome_signin=*/false, second_account_info.GetEmail()),
            std::nullopt);
  testing::Mock::VerifyAndClearExpectations(mock_delegate());
  histogram_tester.ExpectUniqueSample("Signin.Intercept.HeuristicOutcome",
                                      expected_outcome, 1);

  EXPECT_EQ(interceptor()->is_interception_in_progress(),
            SigninInterceptionHeuristicOutcomeIsSuccess(expected_outcome));
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiAccountInterception_UserAcceptsBeforeCompletion) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&initiator_info);
  initiator_info =
      AccountInfo::Builder(initiator_info).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_info);

  AccountInfo secondary_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&secondary_info);
  secondary_info =
      AccountInfo::Builder(secondary_info).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(secondary_info);

  // Setup mock delegate to capture the bubble callback.
  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  // Start interception.
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  ASSERT_TRUE(bubble_callback);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  // Simulate user accepting the bubble.
  // Since the background multi-account token fetches (DICE session) are not yet
  // complete, this should not trigger the profile creator yet.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);
  EXPECT_FALSE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // Now simulate session completion.
  // This should trigger ProceedWithProfileCreation and create the creator.
  std::vector<CoreAccountId> secondary_ids = {secondary_info.GetAccountId()};
  interceptor()->OnDiceSigninSessionComplete(initiator_info.GetAccountId(),
                                             secondary_ids);
  EXPECT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  EXPECT_THAT(
      interceptor()->dice_signed_in_profile_creator_accounts_for_testing(),
      testing::ElementsAre(initiator_info.GetAccountId(),
                           secondary_info.GetAccountId()));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiAccountInterception_UserAcceptsAfterCompletion) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&initiator_info);
  initiator_info =
      AccountInfo::Builder(initiator_info).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_info);

  AccountInfo secondary_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&secondary_info);
  secondary_info =
      AccountInfo::Builder(secondary_info).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(secondary_info);

  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  ASSERT_TRUE(bubble_callback);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  // Simulate session completion first.
  // This should NOT trigger profile creator because user hasn't accepted yet.
  std::vector<CoreAccountId> secondary_ids = {secondary_info.GetAccountId()};
  interceptor()->OnDiceSigninSessionComplete(initiator_info.GetAccountId(),
                                             secondary_ids);
  EXPECT_FALSE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // Now simulate user accepting.
  // This should immediately trigger ProceedWithProfileCreation.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);
  EXPECT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());

  EXPECT_THAT(
      interceptor()->dice_signed_in_profile_creator_accounts_for_testing(),
      testing::ElementsAre(initiator_info.GetAccountId(),
                           secondary_info.GetAccountId()));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiAccountInterception_SecondaryFailure) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&initiator_info);
  initiator_info =
      AccountInfo::Builder(initiator_info).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_info);

  // Secondary 1: Bob has no refresh token in the source profile (simulates a
  // failed background fetch of a new account).
  // We only need a valid CoreAccountId for him, no extended setup needed.
  CoreAccountId secondary_bob_id = CoreAccountId::FromString("bob_id");

  // Secondary 2: Charlie has a valid refresh token in the source profile
  // (simulates an account with a pre-existing token).
  AccountInfo secondary_charlie =
      identity_test_env()->MakeAccountAvailable("charlie@example.com");
  MakeValidAccountInfo(&secondary_charlie);
  secondary_charlie =
      AccountInfo::Builder(secondary_charlie).SetGivenName("Charlie").Build();
  identity_test_env()->UpdateAccountInfoForAccount(secondary_charlie);
  identity_test_env()->SetRefreshTokenForAccount(
      secondary_charlie.GetAccountId());

  // Setup mock delegate.
  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  // Start interception.
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  ASSERT_TRUE(bubble_callback);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  // User accepts immediately.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);
  EXPECT_FALSE(interceptor()->has_dice_signed_in_profile_creator_for_testing());

  // Simulate session completion.
  // Bob has no refresh token, while Charlie has a valid token.
  // Expected: Both are passed to the creator, which will filter out Bob.
  std::vector<CoreAccountId> secondary_ids = {secondary_bob_id,
                                              secondary_charlie.GetAccountId()};

  interceptor()->OnDiceSigninSessionComplete(initiator_info.GetAccountId(),
                                             secondary_ids);

  EXPECT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());

  // Alice, Bob, and Charlie are passed to the creator. Only Alice and Charlie
  // are actually moved, while Bob is skipped inside the creator.
  // Note: The actual moving of tokens and verification of the target profile's
  // database is tested in `dice_signed_in_profile_creator_unittest.cc`. In this
  // file, we verify that the interceptor correctly gathers and delegates the
  // expected list of accounts to the creator.
  EXPECT_THAT(
      interceptor()->dice_signed_in_profile_creator_accounts_for_testing(),
      testing::ElementsAre(initiator_info.GetAccountId(), secondary_bob_id,
                           secondary_charlie.GetAccountId()));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiAccountInterception_LateSignalFromDifferentAccountIsIgnored) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);

  // Account 1: Alice (Initiator 1)
  AccountInfo initiator_alice =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&initiator_alice);
  initiator_alice =
      AccountInfo::Builder(initiator_alice).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_alice);

  // Account 2: Bob (Initiator 2)
  AccountInfo initiator_bob =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&initiator_bob);
  initiator_bob =
      AccountInfo::Builder(initiator_bob).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_bob);

  // 1. Start Alice's interception.
  base::OnceCallback<void(SigninInterceptionResult)> alice_bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&alice_bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            alice_bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_alice.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  ASSERT_TRUE(alice_bubble_callback);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  // 2. Alice's interception is declined (Reset is called).
  std::move(alice_bubble_callback).Run(SigninInterceptionResult::kDeclined);
  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_FALSE(interceptor()->has_dice_signed_in_profile_creator_for_testing());

  // 3. Start Bob's interception.
  base::OnceCallback<void(SigninInterceptionResult)> bob_bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bob_bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bob_bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_bob.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  ASSERT_TRUE(bob_bubble_callback);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  // 4. Now, Alice's late session completion signal arrives!
  // This must be safely ignored because the active interception is for Bob.
  std::vector<CoreAccountId> alice_secondaries = {};
  interceptor()->OnDiceSigninSessionComplete(initiator_alice.GetAccountId(),
                                             alice_secondaries);

  // Verify that Alice's late signal did NOT trigger profile creation or change
  // the active state.
  EXPECT_FALSE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // 5. Bob's session completion signal arrives.
  std::vector<CoreAccountId> bob_secondaries = {};
  interceptor()->OnDiceSigninSessionComplete(initiator_bob.GetAccountId(),
                                             bob_secondaries);

  // User accepts Bob's bubble.
  std::move(bob_bubble_callback).Run(SigninInterceptionResult::kAccepted);

  // Verify profile creator was successfully started for Bob!
  EXPECT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  EXPECT_THAT(
      interceptor()->dice_signed_in_profile_creator_accounts_for_testing(),
      testing::ElementsAre(initiator_bob.GetAccountId()));
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiAccountInterception_DeferralLatency_UserWaits) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&initiator_info);
  initiator_info =
      AccountInfo::Builder(initiator_info).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_info);

  AccountInfo secondary_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&secondary_info);
  secondary_info =
      AccountInfo::Builder(secondary_info).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(secondary_info);

  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kFalse);

  ASSERT_TRUE(bubble_callback);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  // User accepts bubble before session completion.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);
  EXPECT_FALSE(interceptor()->has_dice_signed_in_profile_creator_for_testing());

  // Fast forward time by 200 ms while waiting.
  task_environment()->FastForwardBy(base::Milliseconds(200));

  // Session completion arrives.
  std::vector<CoreAccountId> secondary_ids = {secondary_info.GetAccountId()};
  interceptor()->OnDiceSigninSessionComplete(initiator_info.GetAccountId(),
                                             secondary_ids);

  EXPECT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());
  histogram_tester.ExpectTimeBucketCount(
      "Signin.Dice.LinkedAccounts.Latency.InterceptionDeferral",
      base::Milliseconds(200), 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiAccountInterception_DeferralLatency_ZeroWait) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&initiator_info);
  initiator_info =
      AccountInfo::Builder(initiator_info).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_info);

  AccountInfo secondary_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  MakeValidAccountInfo(&secondary_info);
  secondary_info =
      AccountInfo::Builder(secondary_info).SetGivenName("Bob").Build();
  identity_test_env()->UpdateAccountInfoForAccount(secondary_info);

  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kFalse);

  ASSERT_TRUE(bubble_callback);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  // Session completion arrives before user acceptance.
  std::vector<CoreAccountId> secondary_ids = {secondary_info.GetAccountId()};
  interceptor()->OnDiceSigninSessionComplete(initiator_info.GetAccountId(),
                                             secondary_ids);

  // User accepts bubble.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);
  EXPECT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());

  // 0 ms should be recorded for immediate/frictionless profile creation.
  histogram_tester.ExpectTimeBucketCount(
      "Signin.Dice.LinkedAccounts.Latency.InterceptionDeferral",
      base::Milliseconds(0), 1);
}

TEST_F(DiceWebSigninInterceptorTest,
       MultiAccountInterception_DeferralLatency_SingleAccountNoOp) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_account_info =
      identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  MakeValidAccountInfo(&initiator_info);
  initiator_info =
      AccountInfo::Builder(initiator_info).SetGivenName("Alice").Build();
  identity_test_env()->UpdateAccountInfoForAccount(initiator_info);

  base::OnceCallback<void(SigninInterceptionResult)> bubble_callback;
  EXPECT_CALL(*mock_delegate(), ShowSigninInterceptionBubble(
                                    web_contents(), testing::_, testing::_))
      .WillOnce(testing::WithArg<2>(
          [&bubble_callback](
              base::OnceCallback<void(SigninInterceptionResult)> callback) {
            bubble_callback = std::move(callback);
            return std::make_unique<
                TestScopedWebSigninInterceptionBubbleHandle>();
          }));

  interceptor()->MaybeInterceptWebSignin(
      web_contents(), initiator_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);

  ASSERT_TRUE(bubble_callback);

  // Single-account completion arrives with empty secondaries.
  interceptor()->OnDiceSigninSessionComplete(initiator_info.GetAccountId(),
                                             /*secondary_accounts=*/{});

  // User accepts bubble.
  std::move(bubble_callback).Run(SigninInterceptionResult::kAccepted);
  EXPECT_TRUE(interceptor()->has_dice_signed_in_profile_creator_for_testing());

  // No InterceptionDeferral metric should be recorded for single account
  // sign-in.
  histogram_tester.ExpectTotalCount(
      "Signin.Dice.LinkedAccounts.Latency.InterceptionDeferral", 0);
}

// Tests for the `kMigrateSecureConnectApiToDmServer` flow, where the management
// status of the intercepted account is fetched from the DM Server.
class DiceWebSigninInterceptorDmServerTest
    : public DiceWebSigninInterceptorTest {
 protected:
  // Empty hosted domain, stored as `kNoHostedDomainFound` (unmanaged).
  static constexpr char kNoHostedDomain[] = "";

  // Enables live `UserCloudManagementStatusFetcher` execution against a
  // `FakeDeviceManagementService` and resets test overrides on scope exit.
  class ScopedLiveDmServerFetcher {
   public:
    // `interceptor` must be non-null and outlive this scope.
    ScopedLiveDmServerFetcher(
        DiceWebSigninInterceptor* interceptor,
        network::TestURLLoaderFactory& test_url_loader_factory,
        content::BrowserTaskEnvironment& task_environment)
        : interceptor_(CHECK_DEREF(interceptor)),
          fake_dm_service_(&job_creation_handler_) {
      fake_dm_service_.ScheduleInitialization(0);
      task_environment.FastForwardBy(base::TimeDelta());
      policy::BrowserPolicyConnector::SetDeviceManagementServiceForTesting(
          &fake_dm_service_);
      TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(
          test_url_loader_factory.GetSafeWeakWrapper());
    }

    ScopedLiveDmServerFetcher(const ScopedLiveDmServerFetcher&) = delete;
    ScopedLiveDmServerFetcher& operator=(const ScopedLiveDmServerFetcher&) =
        delete;

    ~ScopedLiveDmServerFetcher() {
      // Cancel any in-flight `UserCloudManagementStatusFetcher` before tearing
      // down `fake_dm_service_` (for example, on an early `ASSERT_*` failure).
      interceptor_->Shutdown();
      policy::BrowserPolicyConnector::SetDeviceManagementServiceForTesting(
          nullptr);
      TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(nullptr);
    }

    policy::MockJobCreationHandler& job_creation_handler() {
      return job_creation_handler_;
    }

    policy::FakeDeviceManagementService& fake_dm_service() {
      return fake_dm_service_;
    }

   private:
    const raw_ref<DiceWebSigninInterceptor> interceptor_;
    testing::StrictMock<policy::MockJobCreationHandler> job_creation_handler_;
    policy::FakeDeviceManagementService fake_dm_service_;
  };

  static enterprise_management::DeviceManagementResponse MakeDmStatusResponse(
      bool is_account_managed,
      bool is_chrome_profile_management_enabled) {
    enterprise_management::DeviceManagementResponse response;
    auto* status_response =
        response.mutable_user_management_status_and_policies_response();
    status_response->set_is_account_managed(is_account_managed);
    status_response->set_is_chrome_profile_management_enabled(
        is_chrome_profile_management_enabled);
    return response;
  }

  // Makes a valid account available. `is_subject_to_enterprise_features` and
  // `is_subject_to_parental_controls` are left unknown if `std::nullopt`.
  AccountInfo MakeAccount(
      const std::string& email,
      const std::string& hosted_domain,
      std::optional<bool> is_subject_to_enterprise_features,
      bool is_primary = false,
      std::optional<bool> is_subject_to_parental_controls = false) {
    AccountInfo account_info =
        is_primary ? identity_test_env()->MakePrimaryAccountAvailable(
                         email, signin::ConsentLevel::kSignin)
                   : identity_test_env()->MakeAccountAvailable(email);
    MakeValidAccountInfoWithoutCapabilities(&account_info, hosted_domain);
    SetAccountCapabilities(account_info, is_subject_to_enterprise_features,
                           is_subject_to_parental_controls);
    return account_info;
  }

  void SetAccountCapabilities(
      AccountInfo& account_info,
      std::optional<bool> is_subject_to_enterprise_features,
      std::optional<bool> is_subject_to_parental_controls = false) {
    AccountCapabilitiesTestMutator mutator(&account_info);
    if (is_subject_to_parental_controls.has_value()) {
      mutator.set_is_subject_to_parental_controls(
          *is_subject_to_parental_controls);
    }
    if (is_subject_to_enterprise_features.has_value()) {
      mutator.set_is_subject_to_enterprise_features(
          *is_subject_to_enterprise_features);
    }
    identity_test_env()->UpdateAccountInfoForAccount(account_info);
  }

  void SetEnterpriseCapability(
      AccountInfo& account_info,
      std::optional<bool> is_subject_to_enterprise_features) {
    SetAccountCapabilities(account_info, is_subject_to_enterprise_features,
                           /*is_subject_to_parental_controls=*/false);
  }

  // The primary account has a different given name than the accounts created
  // by `MakeAccount()`, so that the multi-user bubble can be shown.
  void MakeUnmanagedPrimaryAccount() {
    AccountInfo account_info =
        MakeAccount("primary@gmail.com", kNoHostedDomain,
                    /*is_subject_to_enterprise_features=*/false,
                    /*is_primary=*/true);
    account_info =
        AccountInfo::Builder(account_info).SetGivenName("Bob").Build();
    identity_test_env()->UpdateAccountInfoForAccount(account_info);
  }

  void ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType interception_type) {
    EXPECT_CALL(*mock_delegate(),
                ShowSigninInterceptionBubble(
                    web_contents(),
                    testing::Field(&WebSigninInterceptor::Delegate::
                                       BubbleParameters::interception_type,
                                   interception_type),
                    testing::_))
        .WillOnce(testing::Return(testing::ByMove(
            std::make_unique<TestScopedWebSigninInterceptionBubbleHandle>())));
  }

  void SetLocalStrictProfileSeparation() {
    profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                     "primary_account_strict");
  }

  static policy::UserManagementStatus MakeManagementStatus(
      bool is_account_managed,
      bool is_chrome_profile_management_enabled) {
    policy::UserManagementStatus status;
    status.is_account_managed = is_account_managed;
    status.is_chrome_profile_management_enabled =
        is_chrome_profile_management_enabled;
    return status;
  }

  static policy::ProfileSeparationPolicies EnforcedCloudPolicies() {
    return policy::ProfileSeparationPolicies(
        policy::ProfileSeparationSettings::ENFORCED,
        /*profile_separation_data_migration_settings=*/std::nullopt);
  }

  void ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource source) {
    histogram_tester_.ExpectUniqueSample(
        "Signin.Intercept.EnterprisePolicyDecisionSource", source, 1);
  }

  base::HistogramTester histogram_tester_;

 private:
  base::test::ScopedFeatureList feature_list_{
      policy::features::kMigrateSecureConnectApiToDmServer};
};

// Accounts that are not subject to enterprise features are treated as
// unmanaged without fetching the DM Server status, even if the hosted domain
// is set and profile separation is enforced by policy.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       NotSubjectToEnterpriseFeatures_SkipsFetch) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", "example.com",
                  /*is_subject_to_enterprise_features=*/false);
  SetLocalStrictProfileSeparation();
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      EnforcedCloudPolicies());

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kMultiUser);
  MaybeIntercept(account_info.GetAccountId());

  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  // The fetch was not started, so the testing override was not consumed.
  EXPECT_FALSE(interceptor()
                   ->intercepted_account_profile_separation_policies()
                   .has_value());
  ExpectDecisionSource(SigninInterceptEnterprisePolicyDecisionSource::
                           kNotSubjectToEnterpriseFeatures);
}

// If the enterprise capability is still unknown at timeout, the DM Server
// status is not fetched and the interception fails open: the account is treated
// as unmanaged even if it has a hosted domain and separation is enforced
// locally.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       EnterpriseCapabilityUnknownAtTimeout_FailsOpen) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", "example.com",
                  /*is_subject_to_enterprise_features=*/std::nullopt);
  SetLocalStrictProfileSeparation();

  base::HistogramTester histogram_tester;
  MaybeIntercept(account_info.GetAccountId());
  // Waiting for the enterprise capability.
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kMultiUser);
  task_environment()->FastForwardBy(base::Seconds(5));
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptMultiUser, 1);
  ExpectDecisionSource(SigninInterceptEnterprisePolicyDecisionSource::
                           kFailOpenCapabilityUnknown);
}

// When the enterprise capability arrives, the DM Server status is fetched and
// the interception proceeds without waiting for the timeout.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       EnterpriseCapabilityArrivesLater_FetchesStatus) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/std::nullopt);
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      MakeManagementStatus(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      EnforcedCloudPolicies());

  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  SetEnterpriseCapability(account_info,
                          /*is_subject_to_enterprise_features=*/true);
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// If the DM Server fetch fails, the interception fails open: the account is
// treated as unmanaged even if it has a hosted domain and separation is
// enforced locally.
TEST_F(DiceWebSigninInterceptorDmServerTest, FetchFailure_FailsOpen) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", "example.com",
                  /*is_subject_to_enterprise_features=*/true);
  SetLocalStrictProfileSeparation();
  // Simulate a DM Server fetch failure: the management status is
  // `std::nullopt`.
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      policy::ProfileSeparationPolicies());

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kMultiUser);
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  ExpectDecisionSource(SigninInterceptEnterprisePolicyDecisionSource::
                           kFailOpenNoManagementStatus);
}

// The DM Server status is authoritative over the hosted domain.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ManagedStatusAndEnforcedCloudPolicy_ForcesSeparation) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true);
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      MakeManagementStatus(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));
  interceptor()->SetInterceptedAccountProfileSeparationPoliciesForTesting(
      EnforcedCloudPolicies());

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

TEST_F(DiceWebSigninInterceptorDmServerTest,
       ManagedStatusAndLocalStrictPolicy_ForcesSeparation) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", "example.com",
                  /*is_subject_to_enterprise_features=*/true);
  SetLocalStrictProfileSeparation();
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      MakeManagementStatus(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Without separation policies, a managed account gets the (optional)
// enterprise bubble.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ManagedStatusWithoutSeparationPolicy_ShowsEnterpriseBubble) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true);
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      MakeManagementStatus(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterprise);
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// A managed account without Chrome profile management is treated as a consumer
// account, even if the hosted domain is set and separation is enforced locally.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ManagedWithoutChromeProfileManagement_TreatedAsConsumer) {
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", "example.com",
                  /*is_subject_to_enterprise_features=*/true);
  SetLocalStrictProfileSeparation();
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      MakeManagementStatus(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/false));

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kMultiUser);
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Reauth of a managed primary account is intercepted if the user has not
// accepted management yet.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ReauthPrimaryAccount_ManagementNotAccepted_ForcesSeparation) {
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true,
                  /*is_primary=*/true);
  SetLocalStrictProfileSeparation();
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      MakeManagementStatus(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/false,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Reauth of a managed primary account is not intercepted if the user already
// accepted management.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ReauthPrimaryAccount_ManagementAccepted_NotIntercepted) {
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true,
                  /*is_primary=*/true);
  SetLocalStrictProfileSeparation();
  profile_attributes_storage()
      ->GetProfileAttributesWithPath(profile()->GetPath())
      ->SetUserAcceptedAccountManagement(true);
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      MakeManagementStatus(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));

  base::HistogramTester histogram_tester;
  // The strict mock delegate fails the test if a bubble is shown.
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/false,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortAccountNotNew, 1);
}

// The decision source is only recorded with
// `kMigrateSecureConnectApiToDmServer`.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       FeatureDisabled_DecisionSourceNotRecorded) {
  base::test::ScopedFeatureList disable_feature;
  disable_feature.InitAndDisableFeature(
      policy::features::kMigrateSecureConnectApiToDmServer);
  MakeUnmanagedPrimaryAccount();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/false);

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kMultiUser);
  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  histogram_tester_.ExpectTotalCount(
      "Signin.Intercept.EnterprisePolicyDecisionSource", 0);
}

// Verifies that when `is_subject_to_enterprise_features` arrives at 4s, the DM
// Server fetch starts only after capabilities are complete and keeps its full
// 10s fetcher timeout even after the initial 5s interception mark passes.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       LateCapabilityAndSlowDmServer_CompletesBeforeFetcherTimeout) {
  ScopedLiveDmServerFetcher dm_server_scope(
      interceptor(), test_url_loader_factory(), *task_environment());
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  MakeUnmanagedPrimaryAccount();
  SetLocalStrictProfileSeparation();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/std::nullopt);

  MaybeIntercept(account_info.GetAccountId());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Advance 4s while waiting for `is_subject_to_enterprise_features`;
  // `StrictMock` ensures no DM Server request is started while capabilities are
  // incomplete.
  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  policy::DeviceManagementService::JobForTesting captured_job;
  EXPECT_CALL(dm_server_scope.job_creation_handler(), OnJobCreation(testing::_))
      .WillOnce(testing::SaveArg<0>(&captured_job));
  SetEnterpriseCapability(account_info,
                          /*is_subject_to_enterprise_features=*/true);
  // Pump the posted automatic OAuth token issuance task without advancing time.
  task_environment()->FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(captured_job.IsActive());

  // Advance another 4s (8s total > 5s initial wait): the DM Server fetcher must
  // still be active after the capability wait timer was stopped.
  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(captured_job.IsActive());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  dm_server_scope.fake_dm_service().SendJobResponseNow(
      &captured_job, net::OK, policy::DeviceManagementService::kSuccess,
      MakeDmStatusResponse(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));

  histogram_tester_.ExpectUniqueSample(
      "Enterprise.UserCloudManagementStatusFetcher.SigninInterceptor.Result",
      policy::UserCloudManagementStatusFetchResult::kSuccess, 1);
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Verifies that when the DM Server request never responds,
// `UserCloudManagementStatusFetcher::OnTimeout()` fires at
// `kMigrateSecureConnectApiToDmServerFetchTimeout`, records `kTimeout`, and
// interception fails open.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       SlowDmServerTimeout_RecordsFetcherTimeoutAndFailsOpen) {
  ScopedLiveDmServerFetcher dm_server_scope(
      interceptor(), test_url_loader_factory(), *task_environment());
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  MakeUnmanagedPrimaryAccount();
  SetLocalStrictProfileSeparation();
  AccountInfo account_info =
      MakeAccount("alice@example.com", "example.com",
                  /*is_subject_to_enterprise_features=*/true);

  policy::DeviceManagementService::JobForTesting captured_job;
  EXPECT_CALL(dm_server_scope.job_creation_handler(), OnJobCreation(testing::_))
      .WillOnce(testing::SaveArg<0>(&captured_job));
  MaybeIntercept(account_info.GetAccountId());
  task_environment()->FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(captured_job.IsActive());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Just before the 10s fetcher timeout, the fetch is still active.
  const base::TimeDelta fetch_timeout =
      policy::features::kMigrateSecureConnectApiToDmServerFetchTimeout.Get();
  task_environment()->FastForwardBy(fetch_timeout - base::Milliseconds(1));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(captured_job.IsActive());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // At `fetch_timeout`, the fetcher's own timeout fires, recording `kTimeout`
  // and failing open.
  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kMultiUser);
  task_environment()->FastForwardBy(base::Milliseconds(1));

  EXPECT_FALSE(captured_job.IsActive());
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.UserCloudManagementStatusFetcher.SigninInterceptor.Result",
      policy::UserCloudManagementStatusFetchResult::kTimeout, 1);
  ExpectDecisionSource(SigninInterceptEnterprisePolicyDecisionSource::
                           kFailOpenNoManagementStatus);
}

// Verifies that when `is_subject_to_enterprise_features` is `kTrue` while
// `is_subject_to_parental_controls` never arrives, DM Server starts immediately
// (without waiting 5s), is not cancelled when the 5s capability wait times out,
// and proceeds once DM Server responds.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ParentalControlsUnknown_StartsDmServerImmediatelyAndSurvivesTimeout) {
  ScopedLiveDmServerFetcher dm_server_scope(
      interceptor(), test_url_loader_factory(), *task_environment());
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  MakeUnmanagedPrimaryAccount();
  SetLocalStrictProfileSeparation();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true,
                  /*is_primary=*/false,
                  /*is_subject_to_parental_controls=*/std::nullopt);

  policy::DeviceManagementService::JobForTesting captured_job;
  EXPECT_CALL(dm_server_scope.job_creation_handler(), OnJobCreation(testing::_))
      .WillOnce(testing::SaveArg<0>(&captured_job));
  MaybeIntercept(account_info.GetAccountId());
  task_environment()->FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  ASSERT_TRUE(captured_job.IsActive());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // The 5s capability wait timer expires without cancelling the in-flight DM
  // Server fetch or starting a second one.
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(captured_job.IsActive());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Completing DM Server after the 5s capability timeout proceeds immediately.
  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  dm_server_scope.fake_dm_service().SendJobResponseNow(
      &captured_job, net::OK, policy::DeviceManagementService::kSuccess,
      MakeDmStatusResponse(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Verifies that when DM Server finishes while `is_subject_to_parental_controls`
// is still unknown, interception still waits for parental controls and proceeds
// as soon as it arrives.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ParentalControlsUnknown_DmServerFinishesBeforeParentalControlsArrives) {
  ScopedLiveDmServerFetcher dm_server_scope(
      interceptor(), test_url_loader_factory(), *task_environment());
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  MakeUnmanagedPrimaryAccount();
  SetLocalStrictProfileSeparation();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true,
                  /*is_primary=*/false,
                  /*is_subject_to_parental_controls=*/std::nullopt);

  policy::DeviceManagementService::JobForTesting captured_job;
  EXPECT_CALL(dm_server_scope.job_creation_handler(), OnJobCreation(testing::_))
      .WillOnce(testing::SaveArg<0>(&captured_job));
  MaybeIntercept(account_info.GetAccountId());
  task_environment()->FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(captured_job.IsActive());

  // DM Server finishes at 1s, but interception waits for parental controls.
  task_environment()->FastForwardBy(base::Seconds(1));
  dm_server_scope.fake_dm_service().SendJobResponseNow(
      &captured_job, net::OK, policy::DeviceManagementService::kSuccess,
      MakeDmStatusResponse(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Parental controls arrives before the 5s timeout, triggering the bubble with
  // the already-fetched DM Server status.
  task_environment()->FastForwardBy(base::Seconds(2));
  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  SetAccountCapabilities(account_info,
                         /*is_subject_to_enterprise_features=*/true,
                         /*is_subject_to_parental_controls=*/false);
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Verifies that when DM Server finishes while `is_subject_to_parental_controls`
// never arrives, the 5s capability wait timeout proceeds using the preserved DM
// Server status.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ParentalControlsUnknown_DmServerFinishesThenCapabilityTimeoutFires) {
  ScopedLiveDmServerFetcher dm_server_scope(
      interceptor(), test_url_loader_factory(), *task_environment());
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  MakeUnmanagedPrimaryAccount();
  SetLocalStrictProfileSeparation();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true,
                  /*is_primary=*/false,
                  /*is_subject_to_parental_controls=*/std::nullopt);

  policy::DeviceManagementService::JobForTesting captured_job;
  EXPECT_CALL(dm_server_scope.job_creation_handler(), OnJobCreation(testing::_))
      .WillOnce(testing::SaveArg<0>(&captured_job));
  MaybeIntercept(account_info.GetAccountId());
  task_environment()->FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(captured_job.IsActive());

  task_environment()->FastForwardBy(base::Seconds(1));
  dm_server_scope.fake_dm_service().SendJobResponseNow(
      &captured_job, net::OK, policy::DeviceManagementService::kSuccess,
      MakeDmStatusResponse(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // At 5s total, the capability wait timer expires and proceeds with the cached
  // DM Server status.
  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  task_environment()->FastForwardBy(base::Seconds(4));
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Verifies that when `is_subject_to_parental_controls` arrives while the DM
// Server fetch is already in flight, the 5s capability wait timer is stopped
// without cancelling or duplicating the DM Server fetch.
TEST_F(DiceWebSigninInterceptorDmServerTest,
       ParentalControlsArrivesWhileDmServerPending_StopsTimerOnly) {
  ScopedLiveDmServerFetcher dm_server_scope(
      interceptor(), test_url_loader_factory(), *task_environment());
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  MakeUnmanagedPrimaryAccount();
  SetLocalStrictProfileSeparation();
  AccountInfo account_info =
      MakeAccount("alice@example.com", kNoHostedDomain,
                  /*is_subject_to_enterprise_features=*/true,
                  /*is_primary=*/false,
                  /*is_subject_to_parental_controls=*/std::nullopt);

  policy::DeviceManagementService::JobForTesting captured_job;
  EXPECT_CALL(dm_server_scope.job_creation_handler(), OnJobCreation(testing::_))
      .WillOnce(testing::SaveArg<0>(&captured_job));
  MaybeIntercept(account_info.GetAccountId());
  task_environment()->FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(captured_job.IsActive());

  // Parental controls arrives at 2s; `StrictMock` verifies no second DM Server
  // job is started.
  task_environment()->FastForwardBy(base::Seconds(2));
  SetAccountCapabilities(account_info,
                         /*is_subject_to_enterprise_features=*/true,
                         /*is_subject_to_parental_controls=*/false);
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(captured_job.IsActive());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  // Advancing past the 5s capability mark (6s total) leaves DM Server active.
  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(captured_job.IsActive());
  testing::Mock::VerifyAndClearExpectations(mock_delegate());

  ExpectInterceptionBubble(
      WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced);
  dm_server_scope.fake_dm_service().SendJobResponseNow(
      &captured_job, net::OK, policy::DeviceManagementService::kSuccess,
      MakeDmStatusResponse(/*is_account_managed=*/true,
                           /*is_chrome_profile_management_enabled=*/true));
  ExpectDecisionSource(
      SigninInterceptEnterprisePolicyDecisionSource::kDmServerStatus);
}

// Parameterized by whether `kMigrateSecureConnectApiToDmServer` is enabled.
class DiceWebSigninInterceptorTabClosedTest
    : public DiceWebSigninInterceptorTest,
      public testing::WithParamInterface<bool> {
 public:
  DiceWebSigninInterceptorTabClosedTest() {
    feature_list_.InitWithFeatureState(
        policy::features::kMigrateSecureConnectApiToDmServer, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DiceWebSigninInterceptorTabClosedTest,
                         testing::Bool());

// The interception is aborted if the tab is closed while waiting for
// asynchronous information, in a case where separation would be enforced.
TEST_P(DiceWebSigninInterceptorTabClosedTest,
       TabClosedWhileWaiting_EnforcedSeparation) {
  profile()->GetPrefs()->SetString(prefs::kManagedAccountsSigninRestriction,
                                   "primary_account_strict");
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("alice@example.com");
  // No capabilities: the interception waits for them.
  MakeValidAccountInfoWithoutCapabilities(&account_info, "example.com");
  identity_test_env()->UpdateAccountInfoForAccount(account_info);
  // Only used when `kMigrateSecureConnectApiToDmServer` is enabled.
  policy::UserManagementStatus management_status;
  management_status.is_account_managed = true;
  management_status.is_chrome_profile_management_enabled = true;
  interceptor()->SetInterceptedAccountManagementStatusForTesting(
      management_status);

  std::unique_ptr<content::WebContents> closing_web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  base::HistogramTester histogram_tester;
  interceptor()->MaybeInterceptWebSignin(
      closing_web_contents.get(), account_info.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/true,
      /*is_chrome_signin=*/false,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  EXPECT_TRUE(interceptor()->is_interception_in_progress());

  // Close the tab, then make the capabilities available. The strict mock
  // delegate fails the test if a bubble or an error is shown.
  closing_web_contents.reset();
  MakeValidAccountCapabilities(&account_info);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortTabClosed, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.Intercept.EnterprisePolicyDecisionSource", 0);
}

class DiceWebSigninInterceptorSessionStartupTest
    : public DiceWebSigninInterceptorTest {
 public:
  DiceWebSigninInterceptorSessionStartupTest() {
    // Ensure `GaiaCookieManagerService` sees an online connection so
    // `SetCookieAccounts()` is not parked behind `DelayNetworkCall()`.
    network::TestNetworkConnectionTracker::GetInstance()->SetConnectionType(
        net::NetworkChangeNotifier::CONNECTION_WIFI);
  }
};

// Verifies that a second `CreateBrowserAfterSigninInterception()` call arriving
// while a session startup is already pending keeps both bubble handles alive
// until the first startup completes without starting a second timeout timer.
TEST_F(DiceWebSigninInterceptorSessionStartupTest,
       CoalescesSecondStartupOntoPendingStartup) {
  constexpr base::TimeDelta kTimeout =
      DiceInterceptedSessionStartupHelper::kCookieUpdateTimeout;
  constexpr base::TimeDelta kSecondCallDelay = kTimeout / 3;
  static_assert(kSecondCallDelay + base::Seconds(1) < kTimeout);

  const AccountInfo alice = identity_test_env()->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);

  auto bubble1 =
      std::make_unique<TestScopedWebSigninInterceptionBubbleHandle>();
  base::WeakPtr<TestScopedWebSigninInterceptionBubbleHandle> weak_bubble1 =
      bubble1->AsWeakPtr();
  auto bubble2 =
      std::make_unique<TestScopedWebSigninInterceptionBubbleHandle>();
  base::WeakPtr<TestScopedWebSigninInterceptionBubbleHandle> weak_bubble2 =
      bubble2->AsWeakPtr();

  interceptor()->CreateBrowserAfterSigninInterception(
      alice.GetAccountId(), /*intercepted_contents=*/nullptr,
      std::move(bubble1), /*is_new_profile=*/false,
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch);
  task_environment()->FastForwardBy(kSecondCallDelay);
  interceptor()->CreateBrowserAfterSigninInterception(
      alice.GetAccountId(), /*intercepted_contents=*/nullptr,
      std::move(bubble2), /*is_new_profile=*/false,
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch);

  // Before the first startup's timeout expires, both handles stay alive.
  task_environment()->FastForwardBy(kTimeout - kSecondCallDelay -
                                    base::Seconds(1));
  ASSERT_TRUE(weak_bubble1);
  ASSERT_TRUE(weak_bubble2);

  // Once `kTimeout` elapses, the single pending startup completes and closes
  // both handles.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(weak_bubble1.WasInvalidated());
  EXPECT_TRUE(weak_bubble2.WasInvalidated());

  // Advancing past `kTimeout + kSecondCallDelay` confirms no second startup
  // helper was left running.
  task_environment()->FastForwardBy(kTimeout);
}

// Verifies that incoming session startups live outside `state_`: an aborted
// outgoing interception (`Reset()`) does not cancel a pending incoming startup,
// and an incoming startup does not clobber an active outgoing interception.
TEST_F(DiceWebSigninInterceptorSessionStartupTest,
       IncomingStartupIsolatedFromOutgoingInterception) {
  const AccountInfo primary_account =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  const AccountInfo outgoing_account =
      identity_test_env()->MakeAccountAvailable("bob@example.com");

  auto bubble1 =
      std::make_unique<TestScopedWebSigninInterceptionBubbleHandle>();
  base::WeakPtr<TestScopedWebSigninInterceptionBubbleHandle> weak_bubble1 =
      bubble1->AsWeakPtr();
  interceptor()->CreateBrowserAfterSigninInterception(
      primary_account.GetAccountId(), /*intercepted_contents=*/nullptr,
      std::move(bubble1), /*is_new_profile=*/false,
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch);

  // Trigger an outgoing interception that synchronously aborts (calling
  // `Reset()`); `bubble1` and the pending startup must remain active.
  interceptor()->MaybeInterceptWebSignin(
      web_contents(), primary_account.GetAccountId(),
      signin_metrics::AccessPoint::kWebSignin, /*is_new_account=*/false,
      /*is_chrome_signin=*/true,
      /*primary_is_connected=*/signin::Tribool::kUnknown);
  ASSERT_FALSE(interceptor()->is_interception_in_progress());
  ASSERT_TRUE(weak_bubble1);

  // Start an asynchronous outgoing interception waiting for extended account
  // info, then coalesce a second incoming startup; the outgoing interception
  // must stay active and keep its intercepted account.
  MaybeIntercept(outgoing_account.GetAccountId());
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  auto bubble2 =
      std::make_unique<TestScopedWebSigninInterceptionBubbleHandle>();
  base::WeakPtr<TestScopedWebSigninInterceptionBubbleHandle> weak_bubble2 =
      bubble2->AsWeakPtr();
  interceptor()->CreateBrowserAfterSigninInterception(
      primary_account.GetAccountId(), /*intercepted_contents=*/nullptr,
      std::move(bubble2), /*is_new_profile=*/false,
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch);
  ASSERT_TRUE(interceptor()->is_interception_in_progress());
  ASSERT_EQ(interceptor()->intercepted_account_info().GetAccountId(),
            outgoing_account.GetAccountId());

  // Completing the incoming startup closes both incoming bubbles while leaving
  // the outgoing interception in progress.
  identity_test_env()->SetCookieAccounts(
      {{std::string(primary_account.GetEmail()), primary_account.GetGaiaId()}});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return weak_bubble1.WasInvalidated() && weak_bubble2.WasInvalidated();
  }));
  EXPECT_TRUE(interceptor()->is_interception_in_progress());
  EXPECT_EQ(interceptor()->intercepted_account_info().GetAccountId(),
            outgoing_account.GetAccountId());
}

// Verifies that `Shutdown()` cleans up a pending incoming session startup and
// all coalesced bubble handles.
TEST_F(DiceWebSigninInterceptorSessionStartupTest,
       ShutdownCancelsPendingSessionStartup) {
  base::HistogramTester histogram_tester;
  const AccountInfo primary_account =
      identity_test_env()->MakePrimaryAccountAvailable(
          "alice@example.com", signin::ConsentLevel::kSignin);
  const AccountInfo pending_outgoing_account =
      identity_test_env()->MakeAccountAvailable("bob@example.com");

  MaybeIntercept(pending_outgoing_account.GetAccountId());
  ASSERT_TRUE(interceptor()->is_interception_in_progress());

  auto bubble1 =
      std::make_unique<TestScopedWebSigninInterceptionBubbleHandle>();
  base::WeakPtr<TestScopedWebSigninInterceptionBubbleHandle> weak_bubble1 =
      bubble1->AsWeakPtr();
  auto bubble2 =
      std::make_unique<TestScopedWebSigninInterceptionBubbleHandle>();
  base::WeakPtr<TestScopedWebSigninInterceptionBubbleHandle> weak_bubble2 =
      bubble2->AsWeakPtr();
  interceptor()->CreateBrowserAfterSigninInterception(
      primary_account.GetAccountId(), /*intercepted_contents=*/nullptr,
      std::move(bubble1), /*is_new_profile=*/false,
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch);
  interceptor()->CreateBrowserAfterSigninInterception(
      primary_account.GetAccountId(), /*intercepted_contents=*/nullptr,
      std::move(bubble2), /*is_new_profile=*/false,
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitch);

  interceptor()->Shutdown();

  EXPECT_FALSE(interceptor()->is_interception_in_progress());
  EXPECT_TRUE(weak_bubble1.WasInvalidated());
  EXPECT_TRUE(weak_bubble2.WasInvalidated());
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortShutdown, 1);

  // Subsequent cookie updates and firing the startup timeout must be no-ops now
  // that the startup helper has been destroyed.
  identity_test_env()->SetCookieAccounts(
      {{std::string(primary_account.GetEmail()), primary_account.GetGaiaId()}});
  task_environment()->FastForwardBy(
      DiceInterceptedSessionStartupHelper::kCookieUpdateTimeout +
      base::Seconds(1));
}
