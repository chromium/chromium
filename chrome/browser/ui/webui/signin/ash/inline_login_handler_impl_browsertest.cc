// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/ash/inline_login_handler_impl.h"

#include <vector>

#include "ash/constants/ash_features.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/repeating_test_future.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/ash/account_manager/account_apps_availability.h"
#include "chrome/browser/ash/account_manager/account_apps_availability_factory.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ash/test/child_logged_in_browser_test_mixin.h"
#include "chrome/browser/ash/test/regular_logged_in_browser_test_mixin.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/signin_promo.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/ash/edu_coexistence/edu_coexistence_login_handler.h"
#include "chrome/browser/ui/webui/ash/edu_coexistence/edu_coexistence_state_tracker.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chromeos/ash/components/account_manager/account_manager_factory.h"
#include "components/account_manager_core/account_addition_options.h"
#include "components/account_manager_core/account_manager_facade.h"
#include "components/account_manager_core/account_manager_metrics.h"
#include "components/account_manager_core/account_upsertion_result.h"
#include "components/account_manager_core/chromeos/account_manager.h"
#include "components/account_manager_core/mock_account_manager_facade.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/supervised_user/core/common/pref_names.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"
#include "components/user_manager/known_user.h"
#include "components/user_manager/user_type.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_web_ui.h"
#include "google_apis/gaia/fake_gaia.h"
#include "google_apis/gaia/gaia_auth_test_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_switches.h"
#include "google_apis/gaia/gaia_urls.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::Eq;
using testing::IsEmpty;
using testing::IsNull;
using testing::Ne;
using testing::Not;
using testing::UnorderedElementsAre;

namespace ash {

namespace {

constexpr char kEmailKey[] = "email";
constexpr char kPasswordKey[] = "password";
constexpr char kGaiaIdKey[] = "gaiaId";
constexpr char kIsAvailableInArcKey[] = "isAvailableInArc";
constexpr char kSecondaryAccount1Email[] = "secondary1@gmail.com";
constexpr char kSecondaryAccount2Email[] = "secondary2@gmail.com";
constexpr char kSecondaryAccountOAuthCode[] = "fake_oauth_code";
constexpr char kSecondaryAccountRefreshToken[] = "fake_refresh_token";
constexpr char kCompleteLoginMessage[] = "completeLogin";
constexpr char kGetAccountsMessage[] = "getAccounts";
constexpr char kGetAccountsNotAvailableInArcMessage[] =
    "getAccountsNotAvailableInArc";
constexpr char kGetDeviceIdMessage[] = "getDeviceId";
constexpr char kHandleFunctionName[] = "handleFunctionName";
constexpr char kConsentLoggedCallback[] = "consent-logged-callback";
constexpr char kToSVersion[] = "12345678";
constexpr char kFakeDeviceId[] = "fake-device-id";
constexpr char kCrosAddAccountFlow[] = "crosAddAccount";
constexpr char kCrosAddAccountEduFlow[] = "crosAddAccountEdu";
constexpr char kIdTokenGaiaIdVerificationResultHistogramName[] =
    "AccountManager.InlineLogin.IdTokenGaiaIdVerificationResult";

struct DeviceAccountInfo {
  std::string id;
  std::string email;

  user_manager::UserType user_type;
  account_manager::AccountType account_type;
  std::string token;

  friend std::ostream& operator<<(std::ostream& stream,
                                  const DeviceAccountInfo& device_account_info);
};

std::ostream& operator<<(std::ostream& stream,
                         const DeviceAccountInfo& device_account_info) {
  return stream << "{email: " << device_account_info.email
                << ", user_type: " << device_account_info.user_type << "}";
}

DeviceAccountInfo GetGaiaDeviceAccountInfo() {
  return {signin::GetTestGaiaIdForEmail("primary@gmail.com").ToString() /*id*/,
          "primary@gmail.com" /*email*/,
          user_manager::UserType::kRegular /*user_type*/,
          account_manager::AccountType::kGaia /*account_type*/,
          "device-account-token" /*token*/};
}

DeviceAccountInfo GetChildDeviceAccountInfo() {
  return {supervised_user::kChildAccountSUID /*id*/,
          "child@gmail.com" /*email*/,
          user_manager::UserType::kChild /*user_type*/,
          account_manager::AccountType::kGaia /*account_type*/,
          "device-account-token" /*token*/};
}

base::Value GetCompleteLoginArgs(const std::string& email) {
  base::DictValue dict;
  dict.Set(kEmailKey, base::Value(email));
  dict.Set(kPasswordKey, base::Value("fake password"));
  dict.Set(kGaiaIdKey,
           base::Value(signin::GetTestGaiaIdForEmail(email).ToString()));
  dict.Set(kIsAvailableInArcKey, base::Value(true));
  return base::Value(std::move(dict));
}

account_manager::Account CreateGaiaAccount(const AccountInfo& account_info) {
  return {account_manager::AccountKey::FromGaiaId(account_info.GetGaiaId()),
          std::string(account_info.GetEmail())};
}

bool IsAccountAvailableInArc(AccountAppsAvailability* account_apps_availability,
                             const account_manager::Account& account) {
  base::test::TestFuture<const base::flat_set<account_manager::Account>&>
      future;
  account_apps_availability->GetAccountsAvailableInArc(future.GetCallback());
  return future.Get().contains(account);
}

MATCHER_P(AccountEmailEq, expected_email, "") {
  return testing::ExplainMatchResult(
      testing::Field(&account_manager::Account::raw_email,
                     testing::StrEq(expected_email)),
      arg, result_listener);
}

class TestInlineLoginHandler : public InlineLoginHandlerImpl {
 public:
  TestInlineLoginHandler(const base::RepeatingClosure& close_dialog_closure,
                         content::WebUI* web_ui)
      : InlineLoginHandlerImpl(close_dialog_closure) {
    set_web_ui(web_ui);
  }

  TestInlineLoginHandler(const TestInlineLoginHandler&) = delete;
  TestInlineLoginHandler& operator=(const TestInlineLoginHandler&) = delete;

  void SetExtraInitParams(base::DictValue& params) override {
    InlineLoginHandlerImpl::SetExtraInitParams(params);
  }
};

class MockAccountAppsAvailabilityObserver
    : public AccountAppsAvailability::Observer {
 public:
  MockAccountAppsAvailabilityObserver() = default;
  ~MockAccountAppsAvailabilityObserver() override = default;

  MOCK_METHOD(void,
              OnAccountAvailableInArc,
              (const account_manager::Account&),
              (override));
  MOCK_METHOD(void,
              OnAccountUnavailableInArc,
              (const account_manager::Account&),
              (override));
};

std::unique_ptr<InProcessBrowserTestMixin> CreateLoginMixin(
    const DeviceAccountInfo& info,
    InProcessBrowserTestMixinHost* host) {
  switch (info.user_type) {
    case user_manager::UserType::kRegular:
      return std::make_unique<ash::RegularLoggedInBrowserTestMixin>(
          host, AccountId::FromUserEmailGaiaId(info.email, GaiaId(info.id)));
    case user_manager::UserType::kChild:
      return std::make_unique<ash::ChildLoggedInBrowserTestMixin>(
          host, AccountId::FromUserEmailGaiaId(info.email, GaiaId(info.id)));
    case user_manager::UserType::kGuest:
    case user_manager::UserType::kPublicAccount:
    case user_manager::UserType::kKioskChromeApp:
    case user_manager::UserType::kKioskWebApp:
    case user_manager::UserType::kKioskIWA:
    case user_manager::UserType::kKioskArcvmApp:
      NOTREACHED();
  }
}

}  // namespace

class InlineLoginHandlerTest
    : public MixinBasedInProcessBrowserTest,
      public testing::WithParamInterface<DeviceAccountInfo> {
 public:
  InlineLoginHandlerTest()
      : login_mixin_(CreateLoginMixin(GetDeviceAccountInfo(), &mixin_host_)),
        embedded_test_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    embedded_test_server_.RegisterRequestHandler(base::BindRepeating(
        &FakeGaia::HandleRequest, base::Unretained(&fake_gaia_)));
  }
  ~InlineLoginHandlerTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(embedded_test_server_.InitializeAndListen());
    MixinBasedInProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    MixinBasedInProcessBrowserTest::SetUpCommandLine(command_line);

    // Configure embedded test server.
    const GURL& base_url = embedded_test_server_.base_url();
    command_line->AppendSwitchASCII(::switches::kGaiaUrl, base_url.spec());
    command_line->AppendSwitchASCII(::switches::kLsoUrl, base_url.spec());
    command_line->AppendSwitchASCII(::switches::kGoogleApisUrl,
                                    base_url.spec());
    fake_gaia_.Initialize();
  }

  void SetUpLocalStatePrefService(PrefService* local_state) override {
    MixinBasedInProcessBrowserTest::SetUpLocalStatePrefService(local_state);

    // Setup a default device id for the primary user.
    const auto& info = GetDeviceAccountInfo();
    user_manager::KnownUser known_user(local_state);
    known_user.SetDeviceId(
        AccountId::FromUserEmailGaiaId(info.email, GaiaId(info.id)),
        kFakeDeviceId);
  }

  void SetUpOnMainThread() override {
    MixinBasedInProcessBrowserTest::SetUpOnMainThread();

    embedded_test_server_.StartAcceptingConnections();

    identity_test_env_profile_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    AccountInfo account_info =
        identity_test_env_profile_adaptor_->identity_test_env()
            ->MakePrimaryAccountAvailable(GetDeviceAccountInfo().email,
                                          signin::ConsentLevel::kSignin);

    if (GetDeviceAccountInfo().user_type == user_manager::UserType::kChild) {
      profile()->GetPrefs()->SetString(prefs::kSupervisedUserId,
                                       supervised_user::kChildAccountSUID);
      // This is required for Child users, otherwise an account cannot be added.
      edu_handler_ = std::make_unique<EduCoexistenceLoginHandler>(
          g_browser_process->GetFeatures()->application_locale_storage(),
          identity_test_env_profile_adaptor_->identity_test_env()
              ->identity_manager(),
          base::DoNothing());
      edu_handler_->set_web_ui_for_test(web_ui());
      edu_handler_->RegisterMessages();
    }

    // Setup web ui with cookies.
    web_ui_.set_web_contents(web_contents());
    net::CookieOptions options;
    options.set_same_site_cookie_context(
        net::CookieOptions::SameSiteCookieContext::MakeInclusive());
    auto url = GaiaUrls::GetInstance()->gaia_url();
    auto cookie_obj = net::CanonicalCookie::CreateForTesting(
        url, std::string("oauth_code=") + kSecondaryAccountOAuthCode,
        base::Time::Now(), net::CookieSourceType::kOther);
    content::StoragePartition* partition =
        signin::GetSigninPartition(web_contents()->GetBrowserContext());
    base::test::TestFuture<net::CookieAccessResult> future;
    partition->GetCookieManagerForBrowserProcess()->SetCanonicalCookie(
        *cookie_obj, url, options, future.GetCallback());
    EXPECT_TRUE(future.Wait());

    // Setup fake Gaia.
    FakeGaia::Configuration params;
    params.emails = {kSecondaryAccount1Email};
    params.refresh_token = kSecondaryAccountRefreshToken;
    params.auth_code = kSecondaryAccountOAuthCode;
    fake_gaia_.UpdateConfiguration(params);

    // Setup handlers.
    handler_ = std::make_unique<TestInlineLoginHandler>(
        close_dialog_future_.GetCallback(), &web_ui_);
    handler_->RegisterMessages();
    handler_->AllowJavascriptForTesting();
    base::RunLoop().RunUntilIdle();
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    MixinBasedInProcessBrowserTest::SetUpBrowserContextKeyedServices(context);
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    if (GetDeviceAccountInfo().user_type == user_manager::UserType::kChild) {
      Profile::FromBrowserContext(context)
          ->GetProfilePolicyConnector()
          ->OverrideIsManagedForTesting(true);
    }
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    identity_test_env_profile_adaptor_.reset();
    edu_handler_.reset();
    base::RunLoop().RunUntilIdle();
    MixinBasedInProcessBrowserTest::TearDownOnMainThread();
  }

  void CompleteConsentLogForChildUser(const std::string& secondary_email) {
    base::ListValue call_args;
    call_args.Append(secondary_email);
    call_args.Append(kToSVersion);

    base::ListValue list_args;
    list_args.Append(kConsentLoggedCallback);
    list_args.Append(std::move(call_args));

    web_ui()->HandleReceivedMessage("consentLogged", list_args);
  }

  void SetExtraInitParamsInHandler(base::DictValue& dict) {
    handler_->SetExtraInitParams(dict);
  }

  bool AccountManagerHasAccount(const std::string& email) {
    base::test::TestFuture<const std::vector<::account_manager::Account>&>
        future;
    account_manager()->GetAccounts(future.GetCallback());
    const std::vector<::account_manager::Account>& accounts = future.Get();
    return std::ranges::any_of(
        accounts, [&email](const account_manager::Account& account) {
          return gaia::AreEmailsSame(account.raw_email, email);
        });
  }

  AccountInfo AddSecondaryAccountToIdentityManagerAndAccountManager(
      const std::string& email) {
    AccountInfo account = identity_test_env()->MakeAccountAvailable(email);
    account_manager()->UpsertAccount(
        account_manager::AccountKey::FromGaiaId(account.GetGaiaId()),
        std::string(account.GetEmail()),
        account_manager::AccountManager::kInvalidToken);
    CHECK(AccountManagerHasAccount(email));
    return account;
  }

  const content::TestWebUI::CallData& SendMessageAndGetResponse(
      const std::string& message,
      const std::string& callback_id) {
    const size_t call_data_count_before_call = web_ui()->call_data().size();

    base::ListValue args;
    args.Append(callback_id);
    web_ui()->HandleReceivedMessage(message, args);
    CHECK(base::test::RunUntil([&]() {
      return web_ui()->call_data().size() > call_data_count_before_call;
    }));

    CHECK_EQ(call_data_count_before_call + 1u, web_ui()->call_data().size());
    const content::TestWebUI::CallData& call_data =
        *web_ui()->call_data()[call_data_count_before_call];
    CHECK_EQ("cr.webUIResponse", call_data.function_name());
    CHECK_EQ(callback_id, call_data.arg1()->GetString());
    CHECK(call_data.arg2()->GetBool());
    return call_data;
  }

  std::string GetDeviceIdFromWebview() {
    // Call "getDeviceId".
    base::ListValue args;
    args.Append(kHandleFunctionName);
    web_ui()->HandleReceivedMessage(kGetDeviceIdMessage, args);
    base::RunLoop().RunUntilIdle();

    EXPECT_THAT(web_ui()->call_data(), Not(IsEmpty()));
    const content::TestWebUI::CallData& call_data =
        *web_ui()->call_data().back();
    EXPECT_EQ("cr.webUIResponse", call_data.function_name());
    EXPECT_EQ(kHandleFunctionName, call_data.arg1()->GetString());
    EXPECT_TRUE(call_data.arg2()->GetBool());

    // Get results from JS callback.
    return call_data.arg3()->GetString();
  }

  DeviceAccountInfo GetDeviceAccountInfo() const { return GetParam(); }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  Profile* profile() { return browser()->GetProfile(); }

  content::TestWebUI* web_ui() { return &web_ui_; }

  account_manager::AccountManager* account_manager() {
    auto* account_manager = AccountManagerFactory::Get()->GetAccountManager(
        profile()->GetPath().value());
    CHECK(account_manager);
    return account_manager;
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_profile_adaptor_->identity_test_env();
  }

  const AccountId& primary_account_id() {
    return session_manager::SessionManager::Get()
        ->GetPrimarySession()
        ->account_id();
  }

  void SetFakeGaiaIdTokenForEmail(const std::string& email) {
    FakeGaia::Configuration params;
    params.id_token =
        gaia::CreateFakeIdToken(signin::GetTestGaiaIdForEmail(email));
    fake_gaia_.UpdateConfiguration(params);
  }

  bool HasSigninErrorPageSince(size_t call_data_start_index) const {
    for (size_t i = call_data_start_index; i < web_ui_.call_data().size();
         ++i) {
      const content::TestWebUI::CallData& call_data = *web_ui_.call_data()[i];
      if (call_data.function_name() == "cr.webUIListenerCallback" &&
          call_data.arg1() && call_data.arg1()->is_string() &&
          call_data.arg1()->GetString() == "show-signin-error-page") {
        return true;
      }
    }
    return false;
  }

  base::test::RepeatingTestFuture<>& close_dialog_future() {
    return close_dialog_future_;
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kInlineLoginVerifyIdTokenGaiaId};

  // Mixin structure to set up a user with the appropriate type.
  std::unique_ptr<InProcessBrowserTestMixin> login_mixin_;

  base::test::RepeatingTestFuture<> close_dialog_future_;
  std::unique_ptr<TestInlineLoginHandler> handler_;
  std::unique_ptr<EduCoexistenceLoginHandler> edu_handler_;
  content::TestWebUI web_ui_;
  net::EmbeddedTestServer embedded_test_server_;
  FakeGaia fake_gaia_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_profile_adaptor_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest, NewAccountAdditionSuccess) {
  account_manager::MockAccountManagerFacadeObserver observer;
  base::ScopedObservation<account_manager::AccountManagerFacade,
                          account_manager::AccountManagerFacade::Observer>
      observation{&observer};
  observation.Observe(AccountManagerFactory::Get()->GetAccountManagerFacade(
      profile()->GetPath().value()));

  // Call "completeLogin".
  base::ListValue args;
  args.Append(GetCompleteLoginArgs(kSecondaryAccount1Email));
  web_ui()->HandleReceivedMessage(kCompleteLoginMessage, args);

  if (GetDeviceAccountInfo().user_type == user_manager::UserType::kChild) {
    // Consent logging is required for secondary accounts.
    CompleteConsentLogForChildUser(kSecondaryAccount1Email);
  }

  // Wait until account is added.
  base::test::TestFuture<void> future;
  EXPECT_CALL(observer,
              OnAccountUpserted(AccountEmailEq(kSecondaryAccount1Email)))
      .WillOnce(base::test::RunOnceClosure(future.GetCallback()));
  EXPECT_TRUE(future.Wait());
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest, PrimaryReauthenticationSuccess) {
  account_manager::MockAccountManagerFacadeObserver observer;
  base::ScopedObservation<account_manager::AccountManagerFacade,
                          account_manager::AccountManagerFacade::Observer>
      observation{&observer};
  observation.Observe(AccountManagerFactory::Get()->GetAccountManagerFacade(
      profile()->GetPath().value()));

  // Call "completeLogin".
  base::ListValue args;
  args.Append(GetCompleteLoginArgs(GetDeviceAccountInfo().email));
  web_ui()->HandleReceivedMessage(kCompleteLoginMessage, args);

  // Wait until account is added.
  base::test::TestFuture<void> future;
  EXPECT_CALL(observer,
              OnAccountUpserted(AccountEmailEq(GetDeviceAccountInfo().email)))
      .WillOnce(base::test::RunOnceClosure(future.GetCallback()));
  EXPECT_TRUE(future.Wait());
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       GetAccountsInSessionReturnsSessionAccounts) {
  AddSecondaryAccountToIdentityManagerAndAccountManager(
      kSecondaryAccount1Email);

  const content::TestWebUI::CallData& call_data =
      SendMessageAndGetResponse(kGetAccountsMessage, kHandleFunctionName);

  std::vector<std::string> actual_emails;
  for (const base::Value& value : call_data.arg3()->GetList()) {
    actual_emails.push_back(value.GetString());
  }

  EXPECT_THAT(actual_emails, UnorderedElementsAre(GetDeviceAccountInfo().email,
                                                  kSecondaryAccount1Email));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       GetAccountsNotAvailableInArcFiltersArcAccounts) {
  const AccountInfo secondary_account_1 =
      AddSecondaryAccountToIdentityManagerAndAccountManager(
          kSecondaryAccount1Email);
  const AccountInfo secondary_account_2 =
      AddSecondaryAccountToIdentityManagerAndAccountManager(
          kSecondaryAccount2Email);

  AccountAppsAvailability* account_apps_availability =
      AccountAppsAvailabilityFactory::GetForProfile(profile());
  ASSERT_TRUE(account_apps_availability);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return account_apps_availability->IsInitialized(); }));

  account_apps_availability->SetIsAccountAvailableInArc(
      CreateGaiaAccount(secondary_account_1), /*is_available=*/false);
  EXPECT_FALSE(IsAccountAvailableInArc(account_apps_availability,
                                       CreateGaiaAccount(secondary_account_1)));
  account_apps_availability->SetIsAccountAvailableInArc(
      CreateGaiaAccount(secondary_account_2), /*is_available=*/true);
  EXPECT_TRUE(IsAccountAvailableInArc(account_apps_availability,
                                      CreateGaiaAccount(secondary_account_2)));

  const content::TestWebUI::CallData& call_data = SendMessageAndGetResponse(
      kGetAccountsNotAvailableInArcMessage, kHandleFunctionName);

  std::vector<std::string> actual_emails;
  for (const base::Value& value : call_data.arg3()->GetList()) {
    const std::string* email = value.GetDict().FindString(kEmailKey);
    ASSERT_TRUE(email);
    actual_emails.push_back(*email);
  }

  EXPECT_THAT(actual_emails, UnorderedElementsAre(kSecondaryAccount1Email));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       GetDeviceIdReturnsANonEmptyString) {
  const std::string device_id = GetDeviceIdFromWebview();
  EXPECT_THAT(device_id, Not(IsEmpty()));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       GetDeviceIdReturnsKnownUserDeviceIdForDeviceAccount) {
  user_manager::KnownUser known_user{g_browser_process->local_state()};
  known_user.SetDeviceId(primary_account_id(), kFakeDeviceId);
  base::DictValue params;
  params.Set("email", primary_account_id().GetUserEmail());
  SetExtraInitParamsInHandler(params);

  EXPECT_THAT(GetDeviceIdFromWebview(), Eq(kFakeDeviceId));
}

IN_PROC_BROWSER_TEST_P(
    InlineLoginHandlerTest,
    GetDeviceIdDoesNotReturnKnownUserDeviceIdForSecondaryAccount) {
  user_manager::KnownUser known_user{g_browser_process->local_state()};
  known_user.SetDeviceId(primary_account_id(), kFakeDeviceId);
  base::DictValue params;
  params.Set("email", kSecondaryAccount1Email);
  SetExtraInitParamsInHandler(params);

  EXPECT_THAT(GetDeviceIdFromWebview(), Ne(kFakeDeviceId));
}

IN_PROC_BROWSER_TEST_P(
    InlineLoginHandlerTest,
    GetDeviceIdDoesNotReturnKnownUserDeviceIdForAccountAdditions) {
  // Device Account cannot be added inline. So if an account addition is taking
  // place, it must be for a Secondary Account - in which case, we should not
  // generate the device id for the Device Account.
  user_manager::KnownUser known_user{g_browser_process->local_state()};
  known_user.SetDeviceId(primary_account_id(), kFakeDeviceId);

  EXPECT_THAT(GetDeviceIdFromWebview(), Ne(kFakeDeviceId));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       FlowNameForDeviceAccountReauthentication) {
  base::DictValue params;
  params.Set("email", primary_account_id().GetUserEmail());
  SetExtraInitParamsInHandler(params);

  std::string* flow_name = params.FindString("flow");
  ASSERT_THAT(flow_name, Not(IsNull()));
  EXPECT_THAT(*flow_name, Eq(kCrosAddAccountFlow));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       FlowNameForRegularSecondaryAccountAddition) {
  if (GetDeviceAccountInfo().user_type == user_manager::UserType::kChild) {
    return;
  }

  base::DictValue params;
  SetExtraInitParamsInHandler(params);

  std::string* flow_name = params.FindString("flow");
  ASSERT_THAT(flow_name, Not(IsNull()));
  EXPECT_THAT(*flow_name, Eq(kCrosAddAccountFlow));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       FlowNameForRegularSecondaryAccountReauthentication) {
  if (GetDeviceAccountInfo().user_type == user_manager::UserType::kChild) {
    return;
  }

  base::DictValue params;
  params.Set("email", kSecondaryAccount1Email);
  SetExtraInitParamsInHandler(params);

  std::string* flow_name = params.FindString("flow");
  ASSERT_THAT(flow_name, Not(IsNull()));
  EXPECT_THAT(*flow_name, Eq(kCrosAddAccountFlow));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       FlowNameForChildEduAccountAddition) {
  if (GetDeviceAccountInfo().user_type != user_manager::UserType::kChild) {
    return;
  }

  base::DictValue params;
  SetExtraInitParamsInHandler(params);

  std::string* flow_name = params.FindString("flow");
  ASSERT_THAT(flow_name, Not(IsNull()));
  EXPECT_THAT(*flow_name, Eq(kCrosAddAccountEduFlow));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       FlowNameForChildEduAccountReauthentication) {
  if (GetDeviceAccountInfo().user_type != user_manager::UserType::kChild) {
    return;
  }

  base::DictValue params;
  params.Set("email", kSecondaryAccount1Email);
  SetExtraInitParamsInHandler(params);

  std::string* flow_name = params.FindString("flow");
  ASSERT_THAT(flow_name, Not(IsNull()));
  EXPECT_THAT(*flow_name, Eq(kCrosAddAccountEduFlow));
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       ChildProfileSecondaryGaiaIdWithPrimaryEmailRoutesToEdu) {
  if (GetDeviceAccountInfo().user_type != user_manager::UserType::kChild) {
    GTEST_SKIP() << "Child user test only.";
  }

  base::HistogramTester histogram_tester;
  SetFakeGaiaIdTokenForEmail(kSecondaryAccount1Email);

  account_manager::MockAccountManagerFacadeObserver observer;
  base::ScopedObservation<account_manager::AccountManagerFacade,
                          account_manager::AccountManagerFacade::Observer>
      observation{&observer};
  observation.Observe(AccountManagerFactory::Get()->GetAccountManagerFacade(
      profile()->GetPath().value()));
  EXPECT_CALL(observer, OnAccountUpserted(testing::_)).Times(0);

  const GaiaId secondary_gaia_id =
      signin::GetTestGaiaIdForEmail(kSecondaryAccount1Email);
  const size_t initial_call_data_size = web_ui()->call_data().size();

  // Renderer sends primary email paired with secondary Gaia ID.
  base::DictValue dict;
  dict.Set(kEmailKey, base::Value(GetDeviceAccountInfo().email));
  dict.Set(kPasswordKey, base::Value("fake password"));
  dict.Set(kGaiaIdKey, base::Value(secondary_gaia_id.ToString()));
  dict.Set(kIsAvailableInArcKey, base::Value(true));
  base::ListValue args;
  args.Append(std::move(dict));
  web_ui()->HandleReceivedMessage(kCompleteLoginMessage, args);

  // Must route through EduCoexistenceChildSigninHelper and block waiting for
  // parental consent rather than bypassing EDU Coexistence via regular
  // SigninHelper.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const EduCoexistenceStateTracker::FlowState* info =
        EduCoexistenceStateTracker::Get()->GetInfoForWebUIForTest(web_ui());
    return info != nullptr &&
           info->flow_result ==
               EduCoexistenceStateTracker::FlowResult::kAccountAuthorized &&
           !info->consent_logged_callback.is_null();
  }));
  EXPECT_FALSE(HasSigninErrorPageSince(initial_call_data_size));
  EXPECT_FALSE(AccountManagerHasAccount(kSecondaryAccount1Email));
  histogram_tester.ExpectUniqueSample(
      kIdTokenGaiaIdVerificationResultHistogramName, true, 1);
}

IN_PROC_BROWSER_TEST_P(InlineLoginHandlerTest,
                       ChildProfileEduSigninRejectsMismatchedIdTokenGaiaId) {
  if (GetDeviceAccountInfo().user_type != user_manager::UserType::kChild) {
    GTEST_SKIP() << "Child user test only.";
  }

  base::HistogramTester histogram_tester;
  SetFakeGaiaIdTokenForEmail(kSecondaryAccount1Email);

  auto* coordinator =
      AccountManagerDialogCoordinatorFactory::GetForProfile(profile());
  base::ScopedClosureRunner reset_dialog_callbacks =
      coordinator->InstallDialogCallbacksForTesting(
          base::DoNothing(), base::DoNothing(),
          base::BindRepeating([]() { return false; }));
  base::test::TestFuture<const account_manager::AccountUpsertionResult&>
      upsertion_result_future;
  coordinator->ShowAddAccountDialog(
      account_manager::AccountAdditionSource::kSettingsAddAccountButton,
      account_manager::AccountAdditionOptions(),
      upsertion_result_future.GetCallback());

  account_manager::MockAccountManagerFacadeObserver observer;
  base::ScopedObservation<account_manager::AccountManagerFacade,
                          account_manager::AccountManagerFacade::Observer>
      observation{&observer};
  observation.Observe(AccountManagerFactory::Get()->GetAccountManagerFacade(
      profile()->GetPath().value()));
  EXPECT_CALL(observer, OnAccountUpserted(testing::_)).Times(0);

  // Claim secondary account 2 while the sign-in partition's oauth_code returns
  // secondary account 1's ID token.
  base::ListValue args;
  args.Append(GetCompleteLoginArgs(kSecondaryAccount2Email));
  web_ui()->HandleReceivedMessage(kCompleteLoginMessage, args);

  EXPECT_TRUE(close_dialog_future().Wait());
  EXPECT_EQ(
      account_manager::AccountUpsertionResult::Status::kUnexpectedResponse,
      upsertion_result_future.Get().status());

  const EduCoexistenceStateTracker::FlowState* info =
      EduCoexistenceStateTracker::Get()->GetInfoForWebUIForTest(web_ui());
  ASSERT_NE(info, nullptr);
  EXPECT_EQ(info->flow_result,
            EduCoexistenceStateTracker::FlowResult::kAccountAuthorized);
  EXPECT_TRUE(info->consent_logged_callback.is_null());
  EXPECT_FALSE(AccountManagerHasAccount(kSecondaryAccount2Email));
  histogram_tester.ExpectUniqueSample(
      kIdTokenGaiaIdVerificationResultHistogramName, false, 1);
}
INSTANTIATE_TEST_SUITE_P(InlineLoginHandlerTestSuite,
                         InlineLoginHandlerTest,
                         ::testing::Values(GetGaiaDeviceAccountInfo(),
                                           GetChildDeviceAccountInfo()));
}  // namespace ash
