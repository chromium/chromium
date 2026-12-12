// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/containers/to_value_list.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/site_policy.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/browser_management_service.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/actor/glic_actor_test_util.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_util.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/origin_gating/core/origin_gating_cache.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/buildflags.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_managed_status_finder.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/sync/base/command_line_switches.h"
#include "components/tabs/public/tab_interface.h"
#include "components/variations/service/variations_service.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/url_util.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS©_LINUX)

using actor::ActorKeyedService;
using actor::ActorTask;
using actor::ActResultFuture;
using actor::MakeClickRequest;
using actor::MakeNavigateRequest;
using actor::TaskId;
using actor::ToolRequest;

namespace glic {

namespace {

struct TestAccount {
  std::string_view email;
  std::string_view host_domain;
};

constexpr TestAccount kNonEnterpriseAccount = {"foo@testbar.com", ""};
constexpr TestAccount kEnterpriseAccount = {"foo@testenterprise.com",
                                            "testenterprise.com"};
}  // namespace

// TODO(crbug.com/537849136): Simplify this test suite to GlicBrowserTest.
class GlicActorPolicyCheckerBrowserTestBase : public GlicBrowserTest {
 public:
  GlicActorPolicyCheckerBrowserTestBase() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor, {}}, {features::kGlicUserStatusCheck, {}}},
        /* disabled_features = */ {features::kGlicActorPolicyControlExemption});
  }
  ~GlicActorPolicyCheckerBrowserTestBase() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    // Policy checker tests sign in with IdentityTestEnvironment without a fake
    // Sync server. Disable Sync so SyncEngineBackend does not schedule delayed
    // retry tasks on ThreadPool that outlive TearDown() and race
    // ~ScopedFeatureList() on Android.
    command_line->AppendSwitch(syncer::kDisableSync);
  }

  void SetUpOnMainThread() override {
    content::SetupCrossSiteRedirector(embedded_test_server());
    embedded_test_server()->ServeFilesFromSourceDirectory(
        "components/test/data");
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        "components/test/data");

    GlicBrowserTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");

    adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(GetProfile());
    identity_test_env_ = adaptor_->identity_test_env();
    identity_test_env_->SetTestURLLoaderFactory(&test_url_loader_factory_);
    identity_manager_ = IdentityManagerFactory::GetForProfile(GetProfile());

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    disclaimer_service_resetter_ =
        enterprise_util::DisableAutomaticManagementDisclaimerUntilReset(
            GetProfile());
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  }

  void TearDownOnMainThread() override {
    identity_manager_ = nullptr;
    identity_test_env_ = nullptr;
    adaptor_.reset();
    scoped_platform_management_override_.reset();

    GlicBrowserTest::TearDownOnMainThread();
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    if (!scoped_platform_management_override_) {
      // Override platform management to NONE so tests pass consistently on
      // managed bots/developer machines.
      scoped_platform_management_override_ =
          std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
              policy::ManagementServiceFactory::GetForPlatform(),
              policy::EnterpriseManagementAuthority::NONE);
    }
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));

    GlicBrowserTest::SetUpBrowserContextKeyedServices(context);
  }

  void SimulatePrimaryAccountChangedSignIn(const TestAccount* account) {
    identity_test_env_->SetAutomaticIssueOfAccessTokens(true);

    AccountInfo account_info = identity_test_env_->MakePrimaryAccountAvailable(
        std::string(account->email), signin::ConsentLevel::kSignin);

    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(true);
    mutator.set_is_subject_to_enterprise_features(
        !account->host_domain.empty());
    identity_test_env_->UpdateAccountInfoForAccount(account_info);

    identity_test_env_->SimulateSuccessfulFetchOfAccountInfo(
        account_info.GetAccountId(), account_info.GetEmail(),
        account_info.GetGaiaId(), account->host_domain,
        base::StrCat({"full_name-", account->email}),
        base::StrCat({"given_name-", account->email}),
        base::StrCat({"local-", account->email}),
        base::StrCat({"full_name-", account->email}));
  }

  void ClearPrimaryAccount() { identity_test_env_->ClearPrimaryAccount(); }

  std::string GetGaiaIdHashBase64() {
    auto* identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile());
    CoreAccountInfo primary_account =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    if (primary_account.IsEmpty()) {
      return "";
    }
    return signin::GaiaIdHash::FromGaiaId(primary_account.gaia).ToBase64();
  }

  void AddUserStatusPref(bool is_enterprise_account_data_protected) {
    base::DictValue data;
    data.Set("account_id", GetGaiaIdHashBase64());
    data.Set("user_status", 0);
    data.Set("updated_at", base::Time::Now().InSecondsFSinceUnixEpoch());
    data.Set("isEnterpriseAccountDataProtected",
             is_enterprise_account_data_protected);
    GetProfile()->GetPrefs()->SetDict(glic::prefs::kGlicUserStatus,
                                      std::move(data));
  }

  void SetIsLikelyDogfoodClient(bool is_likely_dogfood_client) {
    g_browser_process->variations_service()->SetIsLikelyDogfoodClientForTesting(
        is_likely_dogfood_client);
  }

  ActorKeyedService& GetActorService() {
    auto* actor_service = ActorKeyedService::Get(GetProfile());
    CHECK(actor_service);
    return *actor_service;
  }

  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  tabs::TabInterface& active_tab() {
    auto* tab = tabs::TabInterface::GetFromContents(web_contents());
    CHECK(tab);
    return *tab;
  }

  GlicKeyedService* GetGlicKeyedService() {
    return GlicKeyedServiceFactory::GetGlicKeyedService(GetProfile());
  }

  GlicActorPolicyChecker& GetPolicyChecker() {
    return GetGlicKeyedService()->actor_policy_checker();
  }

 protected:
  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<signin::IdentityTestEnvironment> identity_test_env_;

 private:
  glic::GlicTestEnvironment glic_test_environment_{{
      .force_signin_and_glic_capability = false,
  }};
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> adaptor_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_platform_management_override_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  base::ScopedClosureRunner disclaimer_service_resetter_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestBase,
                       IsEnterpriseAccountCheck_NonEnterprise) {
  // Signed in with a non-enterprise account.
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);
  EXPECT_FALSE(GlicActorPolicyChecker::IsEnterpriseAccountForActor(
      *GetProfile(), GetActorService().GetJournal()));
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestBase,
                       IsEnterpriseAccountCheck_Enterprise) {
  // Signed in with an enterprise account.
  SimulatePrimaryAccountChangedSignIn(&kEnterpriseAccount);
  EXPECT_TRUE(GlicActorPolicyChecker::IsEnterpriseAccountForActor(
      *GetProfile(), GetActorService().GetJournal()));
}

// Tests that exercise the policy checker for non managed browser
// (!browser_management_service->IsManaged()).
class GlicActorPolicyCheckerBrowserTestNonManagedBrowser
    : public GlicActorPolicyCheckerBrowserTestBase,
      public ::testing::WithParamInterface<int32_t> {
 public:
  GlicActorPolicyCheckerBrowserTestNonManagedBrowser() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor,
          {{features::kGlicActorEligibleTiers.name,
            base::ToString(kAllowedTier)}}}},
        /* disabled_features = */ {});
  }
  ~GlicActorPolicyCheckerBrowserTestNonManagedBrowser() override = default;

  void SetUpOnMainThread() override {
    GlicActorPolicyCheckerBrowserTestBase::SetUpOnMainThread();
    auto* management_service_factory =
        policy::ManagementServiceFactory::GetInstance();
    auto* browser_management_service =
        management_service_factory->GetForProfile(GetProfile());
    ASSERT_TRUE(!browser_management_service ||
                !browser_management_service->IsManaged());

    GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, GetParam());

    SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);
    CoreAccountInfo core_account_info =
        identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    AccountInfo account_info =
        identity_manager_->FindExtendedAccountInfoByAccountId(
            core_account_info.account_id);
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(true);
    identity_test_env_->UpdateAccountInfoForAccount(account_info);
  }

  bool TestHasChromeBenefits() {
    int32_t tier = GetParam();
    return tier == kAllowedTier;
  }

  int32_t GetOppositeTier() {
    if (TestHasChromeBenefits()) {
      return kDisallowedTier;
    }
    return kAllowedTier;
  }

 private:
  static constexpr int32_t kAllowedTier = 1;
  static constexpr int32_t kDisallowedTier = 0;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// On non-managed browsers, the user follows consumer terms, which is based on
// kAiSubscriptionTier.
IN_PROC_BROWSER_TEST_P(GlicActorPolicyCheckerBrowserTestNonManagedBrowser,
                       CapabilityBasedOnSubscriptionTier) {
  EXPECT_EQ(GetPolicyChecker().CanActOnWeb(), TestHasChromeBenefits());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            TestHasChromeBenefits()
                ? CannotActReason::kNone
                : CannotActReason::kAccountMissingChromeBenefits);

  // Toggle the pref to kDisabled, but won't change the capability for
  // non-managed clients.
  PrefService* prefs = GetProfile()->GetPrefs();
  prefs->SetInteger(glic::prefs::kGlicActuationOnWeb,
                    std::to_underlying(
                        glic::prefs::GlicActuationOnWebPolicyState::kDisabled));
  EXPECT_EQ(GetPolicyChecker().CanActOnWeb(), TestHasChromeBenefits());
  EXPECT_THAT(GetPolicyChecker().CannotActOnWebReason(),
              TestHasChromeBenefits()
                  ? CannotActReason::kNone
                  : CannotActReason::kAccountMissingChromeBenefits);

  // Set the user pref from Allowed to Disallowed or from Disallowed to Allowed.
  GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, GetOppositeTier());
  EXPECT_NE(GetPolicyChecker().CanActOnWeb(), TestHasChromeBenefits());
  EXPECT_THAT(GetPolicyChecker().CannotActOnWebReason(),
              TestHasChromeBenefits()
                  ? CannotActReason::kAccountMissingChromeBenefits
                  : CannotActReason::kNone);
}

IN_PROC_BROWSER_TEST_P(GlicActorPolicyCheckerBrowserTestNonManagedBrowser,
                       IsBrowserManagedCheck) {
  EXPECT_FALSE(GlicActorPolicyChecker::IsBrowserManagedForActor(*GetProfile()));
}

INSTANTIATE_TEST_SUITE_P(/* no prefix */,
                         GlicActorPolicyCheckerBrowserTestNonManagedBrowser,
                         ::testing::Values(0, 1));

// Tests that exercise the policy checker for managed browser
// (browser_management_service->IsManaged()).
class GlicActorPolicyCheckerBrowserTestManagedBrowser
    : public GlicActorPolicyCheckerBrowserTestBase {
 public:
  GlicActorPolicyCheckerBrowserTestManagedBrowser() {
    // If the default value is kForcedDisabled, the capability won't be changed
    // by the policy value.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor,
          {{features::kGlicActorEnterprisePrefDefault.name,
            features::kGlicActorEnterprisePrefDefault.GetName(
                features::GlicActorEnterprisePrefDefault::
                    kDisabledByDefault)}}}},
        /* disabled_features = */ {});
  }
  ~GlicActorPolicyCheckerBrowserTestManagedBrowser() override = default;

  void SetUpOnMainThread() override {
    policy_provider_.SetupPolicyServiceForPolicyUpdates(
        GetProfile()->GetProfilePolicyConnector()->policy_service());
    scoped_management_service_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(GetProfile()),
            policy::EnterpriseManagementAuthority::CLOUD);

    GlicActorPolicyCheckerBrowserTestBase::SetUpOnMainThread();

    auto* management_service_factory =
        policy::ManagementServiceFactory::GetInstance();
    auto* browser_management_service =
        management_service_factory->GetForProfile(GetProfile());
    ASSERT_TRUE(browser_management_service);
    ASSERT_TRUE(browser_management_service->IsManaged());

    // This is a managed browser, so a non-enterprise account is signed in by
    // default in order to get the actuation capability.
    SimulatePrimaryAccountChangedSignIn(&GetInitialAccount());
    GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  }

  virtual const TestAccount& GetInitialAccount() const {
    return kNonEnterpriseAccount;
  }

  void TearDownOnMainThread() override {
    policy_provider_.SetupPolicyServiceForPolicyUpdates(nullptr);
    // `scoped_management_service_override_` points to the profile-scoped
    // `ManagementService`. Destroying it before the profile.
    scoped_management_service_override_.reset();
    GlicActorPolicyCheckerBrowserTestBase::TearDownOnMainThread();
  }

  void SetUpInProcessBrowserTestFixture() override {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kNoErrorDialogs);
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void UpdateGeminiActOnWebPolicy(
      std::optional<glic::prefs::GlicActuationOnWebPolicyState> value) {
    UpdateGeminiActOnWebAndUrlPolicies(value, /*url_allowlist=*/{},
                                       /*url_blocklist=*/{},
                                       /*await_list_update=*/false);
  }

  void UpdateGeminiActOnWebAndUrlPolicies(
      std::optional<glic::prefs::GlicActuationOnWebPolicyState> value,
      const std::vector<std::string>& url_allowlist,
      const std::vector<std::string>& url_blocklist,
      bool await_list_update) {
    GlicActorPolicyChecker& policy_checker = GetPolicyChecker();

    policy::PolicyMap policies;
    std::optional<base::Value> value_to_set;
    if (value.has_value()) {
      value_to_set = base::Value(std::to_underlying(*value));
    }
    std::optional<base::Value> allow_list_value =
        base::Value(base::ToValueList(url_allowlist));
    std::optional<base::Value> block_list_value =
        base::Value(base::ToValueList(url_blocklist));
    policies.Set(policy::key::kGeminiActOnWebSettings,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                 std::move(value_to_set), nullptr);
    policies.Set(policy::key::kGeminiActOnWebAllowedForURLs,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                 std::move(allow_list_value), nullptr);
    policies.Set(policy::key::kGeminiActOnWebBlockedForURLs,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                 std::move(block_list_value), nullptr);
    base::test::TestFuture<void> on_url_lists_updated;
    base::CallbackListSubscription list_update_subscription =
        policy_checker.AddUrlListsUpdateObserverForTesting(
            on_url_lists_updated.GetRepeatingCallback());
    policy_provider_.UpdateChromePolicy(policies);

    if (await_list_update) {
      EXPECT_TRUE(on_url_lists_updated.Wait());
    }
  }

  struct PolicyCheckResult {
    actor::MayActOnUrlBlockReason may_act_on_url_block_reason;
    bool can_act_on_web;
  };
  void TestPolicyCombination(
      glic::prefs::GlicActuationOnWebPolicyState actuation_policy,
      const std::vector<std::string>& url_allowlist,
      const std::vector<std::string>& url_blocklist,
      const GURL& url_to_check,
      PolicyCheckResult expected_result) {
    UpdateGeminiActOnWebAndUrlPolicies(actuation_policy, url_allowlist,
                                       url_blocklist,
                                       /*await_list_update=*/true);

    GlicActorPolicyChecker& policy_checker = GetPolicyChecker();

    EXPECT_EQ(expected_result.can_act_on_web, policy_checker.CanActOnWeb());

    TaskId task_id =
        GetActorService().CreateTask(MockGlicTaskSourceInfo(), &policy_checker);
    ActorTask* task = GetActorService().GetTask(task_id);
    ASSERT_TRUE(task);

    base::test::TestFuture<actor::MayActOnUrlBlockReason> future;
    content::MockNavigationHandle navigation_handle(
        url_to_check, web_contents()->GetPrimaryMainFrame());
    navigation_handle.set_is_in_primary_main_frame(true);
    task->GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                                      future.GetCallback());
    EXPECT_EQ(expected_result.may_act_on_url_block_reason, future.Get());
  }

 private:
  ::testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_management_service_override_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       IsBrowserManagedCheck) {
  EXPECT_TRUE(GlicActorPolicyChecker::IsBrowserManagedForActor(*GetProfile()));
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       TasksDroppedWhenActuationCapabilityIsDisabled) {
  base::HistogramTester histogram_tester;
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(), CannotActReason::kNone);

  histogram_tester.ExpectBucketCount("Glic.Actor.ManagedUserActuationEnabled",
                                     true, 1);
  histogram_tester.ExpectUniqueSample("Glic.Actor.ManagedByDeviceOnly", false,
                                      1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Actor.ManagedByDeviceOnly",
                                      false, 1);

  GURL url = embedded_test_server()->GetURL("/empty.html");
  std::unique_ptr<ToolRequest> action =
      MakeNavigateRequest(active_tab(), url.spec());
  ActResultFuture result;
  TaskId task_id = GetActorService().CreateTask(MockGlicTaskSourceInfo(),
                                                &GetPolicyChecker());
  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_TRUE(task);

  task->Act(ToRequestList(action), result.GetCallback());
  task->Pause(/*from_actor=*/true);
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kPausedByActor);

  // Since the profile is managed, we can disable the capability by changing
  // the policy.
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kDisabled);
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);

  histogram_tester.ExpectBucketCount("Glic.Actor.ManagedUserActuationEnabled",
                                     false, 1);
  histogram_tester.ExpectUniqueSample("Glic.Actor.ManagedByDeviceOnly", false,
                                      2);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Actor.ManagedByDeviceOnly",
                                      false, 2);

  ExpectErrorResult(result, actor::mojom::ActionResultCode::kTaskPaused);
}

class GlicActorPolicyCheckerBrowserTestManagedBrowserEnterpriseAccount
    : public GlicActorPolicyCheckerBrowserTestManagedBrowser {
 public:
  const TestAccount& GetInitialAccount() const override {
    return kEnterpriseAccount;
  }
};

IN_PROC_BROWSER_TEST_F(
    GlicActorPolicyCheckerBrowserTestManagedBrowserEnterpriseAccount,
    ManagedEnterpriseAccountDoesNotRequireTierCheck) {
  GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);

  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(), CannotActReason::kNone);
}

class GlicActorPolicyCheckerBrowserTestManagedBrowserFeatureDisabled
    : public GlicActorPolicyCheckerBrowserTestManagedBrowserEnterpriseAccount {
 public:
  GlicActorPolicyCheckerBrowserTestManagedBrowserFeatureDisabled() {
    scoped_feature_list_.InitAndDisableFeature(
        features::
            kGlicActorWorkspaceExemptFromTierCheckRegressionFixKillswitch);
  }
  ~GlicActorPolicyCheckerBrowserTestManagedBrowserFeatureDisabled() override =
      default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicActorPolicyCheckerBrowserTestManagedBrowserFeatureDisabled,
    ManagedEnterpriseAccountRequiresTierCheckWhenFeatureDisabled) {
  GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);

  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kAccountMissingChromeBenefits);
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       BlocklistUrl) {
  TestPolicyCombination(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
      /*url_allowlist=*/{},
      /*url_blocklist=*/{"example.com"}, GURL("https://example.com"),
      {
          .may_act_on_url_block_reason =
              actor::MayActOnUrlBlockReason::kEnterprisePolicy,
          .can_act_on_web = true,
      });
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       AllowlistUrl) {
  // Despite the general policy being disabled, `can_act_on_web` needs to be
  // true, since we need to allow actions at least to the point of checking
  // whether the URL is in the allowlist.
  TestPolicyCombination(glic::prefs::GlicActuationOnWebPolicyState::kDisabled,
                        /*url_allowlist=*/{"example.com"},
                        /*url_blocklist=*/{}, GURL("https://example.com"),
                        {
                            .may_act_on_url_block_reason =
                                actor::MayActOnUrlBlockReason::kAllowed,
                            .can_act_on_web = true,
                        });
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       NonMatchingAllowlistUrl) {
  // Since we need to check against the allow list, `can_act_on_web` is true,
  // but since the URL wasn't in the allow list, we apply the general policy to
  // disable acting.
  TestPolicyCombination(
      glic::prefs::GlicActuationOnWebPolicyState::kDisabled,
      /*url_allowlist=*/{"a.com"},
      /*url_blocklist=*/{}, GURL("https://example.com"),
      {
          .may_act_on_url_block_reason =
              actor::MayActOnUrlBlockReason::kEnterprisePolicy,
          .can_act_on_web = true,
      });
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       AllowWhenMatchingBothLists) {
  TestPolicyCombination(glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
                        /*url_allowlist=*/{"example.com"},
                        /*url_blocklist=*/{"example.com"},
                        GURL("https://example.com"),
                        {
                            .may_act_on_url_block_reason =
                                actor::MayActOnUrlBlockReason::kAllowed,
                            .can_act_on_web = true,
                        });
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       UrlListUpdates) {
  {
    SCOPED_TRACE("Not in allowlist");
    TestPolicyCombination(
        glic::prefs::GlicActuationOnWebPolicyState::kDisabled,
        /*url_allowlist=*/{"a.com"},
        /*url_blocklist=*/{}, GURL("https://example.com"),
        {
            .may_act_on_url_block_reason =
                actor::MayActOnUrlBlockReason::kEnterprisePolicy,
            .can_act_on_web = true,
        });
  }
  {
    SCOPED_TRACE("In allowlist");
    TestPolicyCombination(glic::prefs::GlicActuationOnWebPolicyState::kDisabled,
                          /*url_allowlist=*/{"example.com"},
                          /*url_blocklist=*/{}, GURL("https://example.com"),
                          {
                              .may_act_on_url_block_reason =
                                  actor::MayActOnUrlBlockReason::kAllowed,
                              .can_act_on_web = true,
                          });
  }
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       BlocklistAppliesToAction) {
  UpdateGeminiActOnWebAndUrlPolicies(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
      /*url_allowlist=*/{},
      /*url_blocklist=*/{"bar.com"},
      /*await_list_update=*/true);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());

  const GURL url =
      embedded_https_test_server().GetURL("bar.com", "/actor/two_clicks.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TaskId task_id = GetActorService().CreateTask(MockGlicTaskSourceInfo(),
                                                &GetPolicyChecker());
  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_TRUE(task);

  std::optional<int> button_id =
      GetDOMNodeId(*web_contents()->GetPrimaryMainFrame(), "#button1");
  ASSERT_TRUE(button_id.has_value());
  std::unique_ptr<ToolRequest> click =
      MakeClickRequest(*web_contents()->GetPrimaryMainFrame(), *button_id);

  ActResultFuture result;
  task->Act(ToRequestList(click), result.GetCallback());
  ExpectErrorResult(
      result,
      actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy);
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       AllowlistAppliesToAction) {
  UpdateGeminiActOnWebAndUrlPolicies(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
      /*url_allowlist=*/{"bar.com"},
      /*url_blocklist=*/{},
      /*await_list_update=*/true);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());

  const GURL url =
      embedded_https_test_server().GetURL("bar.com", "/actor/two_clicks.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TaskId task_id = GetActorService().CreateTask(MockGlicTaskSourceInfo(),
                                                &GetPolicyChecker());
  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_TRUE(task);

  std::optional<int> button_id =
      GetDOMNodeId(*web_contents()->GetPrimaryMainFrame(), "#button1");
  ASSERT_TRUE(button_id.has_value());
  std::unique_ptr<ToolRequest> click =
      MakeClickRequest(*web_contents()->GetPrimaryMainFrame(), *button_id);

  ActResultFuture result;
  task->Act(ToRequestList(click), result.GetCallback());
  ExpectOkResult(result);
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       BlocklistAppliesToNavigation) {
  UpdateGeminiActOnWebAndUrlPolicies(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
      /*url_allowlist=*/{},
      /*url_blocklist=*/{"bar.com"},
      /*await_list_update=*/true);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());

  const GURL cross_origin_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/blank.html");
  const GURL link_page_url = embedded_https_test_server().GetURL(
      "foo.com",
      base::StrCat({"/actor/link_full_page.html?href=",
                    url::EncodeUriComponent(cross_origin_url.spec())}));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), link_page_url));

  TaskId task_id = GetActorService().CreateTask(MockGlicTaskSourceInfo(),
                                                &GetPolicyChecker());
  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_TRUE(task);

  std::optional<int> link_id =
      GetDOMNodeId(*web_contents()->GetPrimaryMainFrame(), "#link");
  ASSERT_TRUE(link_id.has_value());
  std::unique_ptr<ToolRequest> click =
      MakeClickRequest(*web_contents()->GetPrimaryMainFrame(), *link_id);

  ActResultFuture result;
  task->Act(ToRequestList(click), result.GetCallback());
  ExpectErrorResult(
      result,
      actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy);
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       AllowlistAppliesToNavigation) {
  // The test opt guide blocklist is set up to block the following host. We
  // allow it by enterprise policy. The enterprise policy should take
  // precedence.
  UpdateGeminiActOnWebAndUrlPolicies(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
      /*url_allowlist=*/{"blocked.example.com"},
      /*url_blocklist=*/{},
      /*await_list_update=*/true);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());

  const GURL cross_origin_url = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html");
  const GURL link_page_url = embedded_https_test_server().GetURL(
      "foo.com",
      base::StrCat({"/actor/link_full_page.html?href=",
                    url::EncodeUriComponent(cross_origin_url.spec())}));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), link_page_url));

  TaskId task_id = GetActorService().CreateTask(MockGlicTaskSourceInfo(),
                                                &GetPolicyChecker());
  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_TRUE(task);

  std::optional<int> link_id =
      GetDOMNodeId(*web_contents()->GetPrimaryMainFrame(), "#link");
  ASSERT_TRUE(link_id.has_value());
  std::unique_ptr<ToolRequest> click =
      MakeClickRequest(*web_contents()->GetPrimaryMainFrame(), *link_id);

  ActResultFuture result;
  task->Act(ToRequestList(click), result.GetCallback());
  ExpectOkResult(result);
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       BlocklistAppliesToPageNavigation) {
  ASSERT_TRUE(actor::IsNavigationGatingEnabled());
  UpdateGeminiActOnWebAndUrlPolicies(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
      /*url_allowlist=*/{},
      /*url_blocklist=*/{"bar.com"},
      /*await_list_update=*/true);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());

  const GURL url =
      embedded_https_test_server().GetURL("bar.com", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TaskId task_id = GetActorService().CreateTask(MockGlicTaskSourceInfo(),
                                                &GetPolicyChecker());
  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_TRUE(task);

  base::test::TestFuture<actor::mojom::ActionResultPtr> future;
  task->AddActorSurface(
      actor::ActorSurfaceHandle::From(active_tab().GetHandle()),
      /*stop_task_on_detach=*/true, future.GetCallback());
  ASSERT_THAT(future.Get(), testing::Pointee(testing::Field(
                                &actor::mojom::ActionResult::code,
                                actor::mojom::ActionResultCode::kOk)));

  content::TestNavigationObserver observer(web_contents());
  content::ExecuteScriptAsync(web_contents(), "self.location.reload()");
  observer.Wait();
  EXPECT_FALSE(observer.last_navigation_succeeded());
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

// Makes sure that on policy-managed clients, when the default pref is
// kForcedDisabled, the policy value is discarded.
class GlicActorPolicyCheckerBrowserTestManagedWithForcedDisabledDefaultPref
    : public GlicActorPolicyCheckerBrowserTestManagedBrowser {
 public:
  GlicActorPolicyCheckerBrowserTestManagedWithForcedDisabledDefaultPref() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor,
          {{features::kGlicActorEnterprisePrefDefault.name,
            features::kGlicActorEnterprisePrefDefault.GetName(
                features::GlicActorEnterprisePrefDefault::kForcedDisabled)}}}},
        /* disabled_features = */ {});
  }
  ~GlicActorPolicyCheckerBrowserTestManagedWithForcedDisabledDefaultPref()
      override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicActorPolicyCheckerBrowserTestManagedWithForcedDisabledDefaultPref,
    CapabilityIsDisabled) {
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);

  // If the default pref is kForcedDisabled, the policy value is discarded.
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
}

// Makes sure that on policy-managed clients, when the policy is unset, the
// behavior falls back to the default pref value.
class GlicActorPolicyCheckerBrowserTestManagedPolicyNotSet
    : public GlicActorPolicyCheckerBrowserTestManagedBrowser {
 public:
  GlicActorPolicyCheckerBrowserTestManagedPolicyNotSet() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor,
          {{features::kGlicActorEnterprisePrefDefault.name,
            features::kGlicActorEnterprisePrefDefault.GetName(
                features::GlicActorEnterprisePrefDefault::
                    kDisabledByDefault)}}}},
        /* disabled_features = */ {});
  }
  ~GlicActorPolicyCheckerBrowserTestManagedPolicyNotSet() override = default;

  void SetUpOnMainThread() override {
    GlicActorPolicyCheckerBrowserTestManagedBrowser::SetUpOnMainThread();
    // Since the default policy value is unset, unset->unset won't trigger the
    // pref observer. Explicitly set the policy value here.
    UpdateGeminiActOnWebPolicy(
        glic::prefs::GlicActuationOnWebPolicyState::kEnabled);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedPolicyNotSet,
                       FallbackToDefaultPref) {
  UpdateGeminiActOnWebPolicy(std::nullopt);

  // Policy is unset. Fallback to the default pref value.
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
}

// Makes sure that on policy-managed clients, when the default pref is not
// kForcedDisabled, the policy value is reflected in the capability.
class GlicActorPolicyCheckerBrowserTestManagedPolicyChangesCapability
    : public GlicActorPolicyCheckerBrowserTestManagedBrowser {
 public:
  GlicActorPolicyCheckerBrowserTestManagedPolicyChangesCapability() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor,
          {{features::kGlicActorEnterprisePrefDefault.name,
            features::kGlicActorEnterprisePrefDefault.GetName(
                features::GlicActorEnterprisePrefDefault::
                    kDisabledByDefault)}}}},
        /* disabled_features = */ {});
  }
  ~GlicActorPolicyCheckerBrowserTestManagedPolicyChangesCapability() override =
      default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicActorPolicyCheckerBrowserTestManagedPolicyChangesCapability,
    PolicyChangesCapability) {
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);

  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());

  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kDisabled);

  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
}

// Exercise the policy checker for managed accounts (AccountInfo::IsManaged())
// on non managed browsers (!browser_management_service->IsManaged()).
class GlicActorPolicyCheckerBrowserTestWithManagedAccount
    : public GlicActorPolicyCheckerBrowserTestBase,
      public ::testing::WithParamInterface<bool> {
 public:
  GlicActorPolicyCheckerBrowserTestWithManagedAccount() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor,
          {{features::kGlicActorEnterprisePrefDefault.name,
            features::kGlicActorEnterprisePrefDefault.GetName(
                IsPolicyDefaultPrefEnabled()
                    ? features::GlicActorEnterprisePrefDefault::
                          kEnabledByDefault
                    : features::GlicActorEnterprisePrefDefault::
                          kDisabledByDefault)},
           {features::kGlicActorEligibleTiers.name,
            base::ToString(kAllowedTier)}}}},
        /* disabled_features = */ {});
  }
  ~GlicActorPolicyCheckerBrowserTestWithManagedAccount() override = default;

  bool IsPolicyDefaultPrefEnabled() const { return GetParam(); }

  void SetUpOnMainThread() override {
    GlicActorPolicyCheckerBrowserTestBase::SetUpOnMainThread();
    GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, kAllowedTier);
  }

 private:
  static constexpr int32_t kAllowedTier = 1;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicActorPolicyCheckerBrowserTestWithManagedAccount,
                       CapabilityUpdatedForAccount) {
  // No account is signed in, thus no capability.
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kAccountCapabilityIneligible);

  // Capability is calculated from the default pref value. Despite the account
  // being an enterprise account, the browser has no management. Fallsback to
  // the default policy pref instead of relying on the policy value.
  SimulatePrimaryAccountChangedSignIn(&kEnterpriseAccount);
  EXPECT_EQ(GetPolicyChecker().CanActOnWeb(), IsPolicyDefaultPrefEnabled());
  if (IsPolicyDefaultPrefEnabled()) {
    EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
              CannotActReason::kNone);
  } else {
    EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
              CannotActReason::kEnterpriseWithoutManagement);
  }

// Note: sign-out from enterprise account is not allowed in ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  ClearPrimaryAccount();
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());

  // Now the account is not an enterprise account, thus has the capability.
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

IN_PROC_BROWSER_TEST_P(GlicActorPolicyCheckerBrowserTestWithManagedAccount,
                       DataProtectedDogfoodUserCanActOnWeb) {
  SetIsLikelyDogfoodClient(true);
  constexpr TestAccount kGoogleAccount = {"foo@google.com", ""};
  SimulatePrimaryAccountChangedSignIn(&kGoogleAccount);
  AddUserStatusPref(/*is_enterprise_account_data_protected=*/true);

  // Dogfood devices are exempted from the data protected check.
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());
}

IN_PROC_BROWSER_TEST_P(GlicActorPolicyCheckerBrowserTestWithManagedAccount,
                       CanUseModelExecutionFeaturesCapabilityFalse) {
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);

  CoreAccountInfo core_account_info =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByAccountId(
          core_account_info.account_id);

  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(false);
  identity_test_env_->UpdateAccountInfoForAccount(account_info);
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kAccountCapabilityIneligible);
}

IN_PROC_BROWSER_TEST_P(GlicActorPolicyCheckerBrowserTestWithManagedAccount,
                       CanUseModelExecutionFeaturesCapabilityTrue) {
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);

  CoreAccountInfo core_account_info =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByAccountId(
          core_account_info.account_id);

  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(true);
  identity_test_env_->UpdateAccountInfoForAccount(account_info);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());
}

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    GlicActorPolicyCheckerBrowserTestWithManagedAccount,
    ::testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "PolicyDefaultPrefEnabledByDefault"
                        : "PolicyDefaultPrefDisabledByDefault";
    });

// Exercise the policy checker for managed accounts (AccountInfo::IsManaged())
// on policymanaged browsers (browser_management_service->IsManaged()).
using ActorPolicyCheckerBrowserTestWithManagedAccountWithPolicy =
    GlicActorPolicyCheckerBrowserTestManagedBrowser;

IN_PROC_BROWSER_TEST_F(
    ActorPolicyCheckerBrowserTestWithManagedAccountWithPolicy,
    CapabilityUpdatedForAccount) {
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kDisabled);
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);

// Note: sign-out from enterprise account is not allowed in ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  ClearPrimaryAccount();
  // No capability because the policy is disabled.
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());

  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);
  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

IN_PROC_BROWSER_TEST_F(
    ActorPolicyCheckerBrowserTestWithManagedAccountWithPolicy,
    InvalidPolicyValueFallsSafeAndDoesNotCrash) {
  GetProfile()->GetPrefs()->SetInteger(glic::prefs::kGlicActuationOnWeb, 2);
  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestManagedBrowser,
                       ValidateContentAllowedByDefault) {
  base::test::TestFuture<GlicActorPolicyChecker::ContentValidationReason>
      future;

  GetPolicyChecker().ValidateContentSentToRenderer(
      web_contents()->GetPrimaryMainFrame(), "test content",
      future.GetCallback());

  EXPECT_EQ(future.Get(),
            GlicActorPolicyChecker::ContentValidationReason::kAllowed);
}

class GlicApiActorPolicyCheckerBrowserTest
    : public GlicActorPolicyCheckerBrowserTestBase {
 public:
  GlicApiActorPolicyCheckerBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActor,
          {{features::kGlicActorEligibleTiers.name, "1"}}}},
        /* disabled_features = */ {features::kGlicActorPolicyControlExemption});
  }
  ~GlicApiActorPolicyCheckerBrowserTest() override = default;

  void SetSubscriptionTier(int32_t tier) {
    GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, tier);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTest, NoAccount) {
  // Initially signed out.
  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kAccountCapabilityIneligible);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTest,
                       CapabilityIneligible) {
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);

  // Set capability to false.
  CoreAccountInfo core_account_info =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByAccountId(
          core_account_info.account_id);
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(false);
  identity_test_env_->UpdateAccountInfoForAccount(account_info);

  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kAccountCapabilityIneligible);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTest,
                       DogfoodGoogleAccount) {
  SetIsLikelyDogfoodClient(true);
  constexpr TestAccount kGoogleAccount = {"foo@google.com", ""};
  SimulatePrimaryAccountChangedSignIn(&kGoogleAccount);

  // Tier is not set (so default ineligible tier 0).
  // But GlicApiCanActOnWeb should be true because of Google dogfood bypass.
  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kNone);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTest,
                       DogfoodNonGoogleAccount) {
  SetIsLikelyDogfoodClient(true);
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);

  // Tier is not set (so default ineligible).
  // GlicApiCanActOnWeb should be false because it is not a Google account and
  // tier is ineligible.
  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kAccountMissingChromeBenefits);

  // Set eligible tier.
  SetSubscriptionTier(1);
  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kNone);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTest,
                       EnterpriseAccount) {
  SimulatePrimaryAccountChangedSignIn(&kEnterpriseAccount);

  // Enterprise account is always disabled for Glic API.
  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kEnterpriseWithoutManagement);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTest,
                       NonManagedTierCheck) {
  SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);

  // Tier not set -> ineligible.
  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kAccountMissingChromeBenefits);

  // Set tier to 1 (eligible).
  SetSubscriptionTier(1);
  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kNone);
}

class GlicApiActorPolicyCheckerBrowserTestManaged
    : public GlicApiActorPolicyCheckerBrowserTest {
 public:
  GlicApiActorPolicyCheckerBrowserTestManaged() = default;
  ~GlicApiActorPolicyCheckerBrowserTestManaged() override = default;

  void SetUpOnMainThread() override {
    policy_provider_.SetupPolicyServiceForPolicyUpdates(
        GetProfile()->GetProfilePolicyConnector()->policy_service());
    scoped_management_service_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(GetProfile()),
            policy::EnterpriseManagementAuthority::CLOUD);

    GlicApiActorPolicyCheckerBrowserTest::SetUpOnMainThread();

    auto* management_service_factory =
        policy::ManagementServiceFactory::GetInstance();
    auto* browser_management_service =
        management_service_factory->GetForProfile(GetProfile());
    ASSERT_TRUE(browser_management_service);
    ASSERT_TRUE(browser_management_service->IsManaged());

    // By default, sign in with non-enterprise account.
    SimulatePrimaryAccountChangedSignIn(&kNonEnterpriseAccount);
  }

  void TearDownOnMainThread() override {
    policy_provider_.SetupPolicyServiceForPolicyUpdates(nullptr);
    scoped_management_service_override_.reset();
    GlicApiActorPolicyCheckerBrowserTest::TearDownOnMainThread();
  }

  void SetUpInProcessBrowserTestFixture() override {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kNoErrorDialogs);
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void UpdateGeminiActOnWebPolicy(
      std::optional<glic::prefs::GlicActuationOnWebPolicyState> value) {
    UpdateGeminiActOnWebAndUrlPolicies(value, /*url_allowlist=*/{},
                                       /*url_blocklist=*/{});
  }

  void UpdateGeminiActOnWebAndUrlPolicies(
      std::optional<glic::prefs::GlicActuationOnWebPolicyState> value,
      const std::vector<std::string>& url_allowlist,
      const std::vector<std::string>& url_blocklist) {
    GlicActorPolicyChecker& policy_checker = GetPolicyChecker();

    policy::PolicyMap policies;
    std::optional<base::Value> value_to_set;
    if (value.has_value()) {
      value_to_set = base::Value(std::to_underlying(*value));
    }
    std::optional<base::Value> allow_list_value =
        base::Value(base::ToValueList(url_allowlist));
    std::optional<base::Value> block_list_value =
        base::Value(base::ToValueList(url_blocklist));
    policies.Set(policy::key::kGeminiActOnWebSettings,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                 std::move(value_to_set), nullptr);
    policies.Set(policy::key::kGeminiActOnWebAllowedForURLs,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                 std::move(allow_list_value), nullptr);
    policies.Set(policy::key::kGeminiActOnWebBlockedForURLs,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                 std::move(block_list_value), nullptr);
    base::test::TestFuture<void> on_url_lists_updated;
    base::CallbackListSubscription list_update_subscription =
        policy_checker.AddUrlListsUpdateObserverForTesting(
            on_url_lists_updated.GetRepeatingCallback());
    policy_provider_.UpdateChromePolicy(policies);
    EXPECT_TRUE(on_url_lists_updated.Wait());
  }

 private:
  ::testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_management_service_override_;
};

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTestManaged,
                       ManagedDisabled) {
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kDisabled);

  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTestManaged,
                       ManagedEnabledNoAllowlistTierCheck) {
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);

  // Tier is not set -> ineligible, so GlicApiCanActOnWeb is false even though
  // policy is enabled.
  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kAccountMissingChromeBenefits);

  // Set tier to 1 (eligible).
  SetSubscriptionTier(1);
  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kNone);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTestManaged,
                       ManagedEnabledWithAllowlist) {
  // Even if tier is ineligible, if there is a non-empty allowlist,
  // it returns kByAllowlistOnly (which means GlicApiCanActOnWeb is true).
  UpdateGeminiActOnWebAndUrlPolicies(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled,
      /*url_allowlist=*/{"example.com"},
      /*url_blocklist=*/{});

  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
}

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTestManaged,
                       ManagedDisabledWithAllowlist) {
  UpdateGeminiActOnWebAndUrlPolicies(
      glic::prefs::GlicActuationOnWebPolicyState::kDisabled,
      /*url_allowlist=*/{"example.com"},
      /*url_blocklist=*/{});

  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
}

class GlicApiActorPolicyCheckerBrowserTestExemption
    : public GlicActorPolicyCheckerBrowserTestBase {
 public:
  GlicApiActorPolicyCheckerBrowserTestExemption() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /* enabled_features = */
        {{features::kGlicActorPolicyControlExemption, {}},
         {features::kGlicActor,
          {{features::kGlicActorEligibleTiers.name, "1"}}}},
        /* disabled_features = */ {});
  }
  ~GlicApiActorPolicyCheckerBrowserTestExemption() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicApiActorPolicyCheckerBrowserTestExemption,
                       ExemptionEnabled) {
  // Even without sign-in, GlicApiCanActOnWeb is true because of exemption.
  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kNone);
}

class GlicActorPolicyCheckerBrowserTestDeviceManagedOnly
    : public GlicActorPolicyCheckerBrowserTestBase {
 public:
  explicit GlicActorPolicyCheckerBrowserTestDeviceManagedOnly(
      bool enable_device_management_check = true) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlicActor,
         {{features::kGlicActorEligibleTiers.name, "1"},
          {features::kGlicActorEnterprisePrefDefault.name,
           features::kGlicActorEnterprisePrefDefault.GetName(
               features::GlicActorEnterprisePrefDefault::
                   kDisabledByDefault)}}}};
    std::vector<base::test::FeatureRef> disabled_features;
    if (enable_device_management_check) {
      enabled_features.push_back(
          {features::kGlicActorCheckDeviceManagement, {}});
    } else {
      disabled_features.push_back(features::kGlicActorCheckDeviceManagement);
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }
  ~GlicActorPolicyCheckerBrowserTestDeviceManagedOnly() override = default;

  void SetUpOnMainThread() override {
    GlicActorPolicyCheckerBrowserTestBase::SetUpOnMainThread();
    device_management_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForPlatform(),
            policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);
    ASSERT_FALSE(
        GlicActorPolicyChecker::IsBrowserManagedForActor(*GetProfile()));
    ASSERT_TRUE(GlicEnabling::IsDeviceManaged());

    SimulatePrimaryAccountChangedSignIn(&GetInitialAccount());
  }

  virtual const TestAccount& GetInitialAccount() const {
    return kNonEnterpriseAccount;
  }

  void TearDownOnMainThread() override {
    device_management_override_.reset();
    GlicActorPolicyCheckerBrowserTestBase::TearDownOnMainThread();
  }

 private:
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      device_management_override_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestDeviceManagedOnly,
                       TreatedAsManagedAndRecordsHistogram) {
  base::HistogramTester histogram_tester;
  GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
  histogram_tester.ExpectUniqueSample("Glic.Actor.ManagedByDeviceOnly", true,
                                      1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Actor.ManagedByDeviceOnly",
                                      true, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPolicyCheckerBrowserTestDeviceManagedOnly,
                       BrowserAndDeviceManagedRecordsFalse) {
  policy::ScopedManagementServiceOverrideForTesting browser_management_override(
      policy::ManagementServiceFactory::GetForProfile(GetProfile()),
      policy::EnterpriseManagementAuthority::CLOUD);
  ASSERT_TRUE(GlicActorPolicyChecker::IsBrowserManagedForActor(*GetProfile()));
  ASSERT_TRUE(GlicEnabling::IsDeviceManaged());

  base::HistogramTester histogram_tester;
  GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
  histogram_tester.ExpectUniqueSample("Glic.Actor.ManagedByDeviceOnly", false,
                                      1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Actor.ManagedByDeviceOnly",
                                      false, 1);
}

class GlicActorPolicyCheckerBrowserTestDeviceManagedOnlyEnterpriseAccount
    : public GlicActorPolicyCheckerBrowserTestDeviceManagedOnly {
 public:
  const TestAccount& GetInitialAccount() const override {
    return kEnterpriseAccount;
  }
};

IN_PROC_BROWSER_TEST_F(
    GlicActorPolicyCheckerBrowserTestDeviceManagedOnlyEnterpriseAccount,
    EnterpriseAccountDeviceManagedOnly) {
  base::HistogramTester histogram_tester;
  GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  EXPECT_FALSE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(),
            CannotActReason::kDisabledByPolicy);
  EXPECT_FALSE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kEnterpriseWithoutManagement);
  histogram_tester.ExpectUniqueSample("Glic.Actor.ManagedByDeviceOnly", true,
                                      1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Actor.ManagedByDeviceOnly",
                                      true, 1);
  histogram_tester.ExpectUniqueSample("Glic.Actor.ManagedUserActuationEnabled",
                                      false, 1);
}

class GlicActorPolicyCheckerBrowserTestDeviceManagedOnlyFeatureDisabled
    : public GlicActorPolicyCheckerBrowserTestDeviceManagedOnly {
 public:
  GlicActorPolicyCheckerBrowserTestDeviceManagedOnlyFeatureDisabled()
      : GlicActorPolicyCheckerBrowserTestDeviceManagedOnly(
            /*enable_device_management_check=*/false) {}
};

IN_PROC_BROWSER_TEST_F(
    GlicActorPolicyCheckerBrowserTestDeviceManagedOnlyFeatureDisabled,
    TreatedAsConsumerWhenFeatureDisabled) {
  base::HistogramTester histogram_tester;
  GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  EXPECT_TRUE(GetPolicyChecker().CanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().CannotActOnWebReason(), CannotActReason::kNone);
  EXPECT_TRUE(GetPolicyChecker().GlicApiCanActOnWeb());
  EXPECT_EQ(GetPolicyChecker().GlicApiCannotActOnWebReason(),
            CannotActReason::kNone);
  histogram_tester.ExpectTotalCount("Glic.Actor.ManagedByDeviceOnly", 0);
}

}  // namespace glic
