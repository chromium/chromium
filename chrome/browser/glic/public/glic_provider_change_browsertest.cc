// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_provider_change.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/glic/gemini_enterprise/geic_sign_in_controller.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/client_load_error.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/host/glic_guest_contents_manager.h"
#include "chrome/browser/glic/host/glic_overlay.mojom.h"
#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/structured_metrics_test_util.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/metrics/structured/buildflags/buildflags.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/test/test_structured_metrics_recorder.h"
#endif

namespace glic {
namespace {

constexpr char kPolicyUrl[] = "https://business.gemini.google/home/cid/abc123";
constexpr char kCanonicalPolicyUrl[] =
    "https://business.gemini.google/side-panel?configId=abc123";
constexpr char kOtherPolicyUrl[] =
    "https://business.gemini.google/home/cid/xyz789";

// Counts the client load errors reported by a host.
class ClientLoadErrorCounter : public Host::Observer {
 public:
  explicit ClientLoadErrorCounter(Host& host) { observation_.Observe(&host); }

  void ClientLoadErrorOccurred(const ClientLoadError& error) override {
    ++count_;
  }

  int count() const { return count_; }

 private:
  int count_ = 0;
  base::ScopedObservation<Host, Host::Observer> observation_{this};
};

class GlicProviderChangeBrowserTestBase : public GlicBrowserTest {
 public:
  explicit GlicProviderChangeBrowserTestBase(
      std::optional<std::string_view> initial_policy_url)
      : initial_policy_url_(initial_policy_url) {
    scoped_feature_list_.InitWithFeatures(
        {features::kGeic, features::kGeicProviderChangePrompt}, {});
  }

  void SetUpInProcessBrowserTestFixture() override {
    GlicBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    UpdateGeminiEnterpriseUrlPolicy(initial_policy_url_);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    // Managed profiles get admin-initiated relaunch panels rather than the
    // assistant choice prompt.
    profile()->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
    // Every test starts latched to the provider of the initial policy, with no
    // pending change.
    ASSERT_EQ(initial_policy_url_ ? GlicProvider::kGeminiEnterprise
                                  : GlicProvider::kGemini,
              GlicProviderLatch::GetProviderForTesting(*profile()));
    ASSERT_EQ(GlicProviderChange::kNone, pending_change());
    ASSERT_EQ(mojom::ProfileReadyState::kReady, ready_state());
  }

 protected:
  void UpdateGeminiEnterpriseUrlPolicy(std::optional<std::string_view> url) {
    policy::PolicyMap policies;
    if (url.has_value()) {
      policies.Set(policy::key::kGeminiEnterpriseUrl,
                   policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                   policy::POLICY_SOURCE_CLOUD, base::Value(*url), nullptr);
    }
    policy_provider_.UpdateChromePolicy(policies);
  }

  Profile* profile() { return GetProfile(); }

  GlicProviderChange pending_change() {
    return GlicEnabling::GetPendingProviderChange(profile());
  }

  mojom::ProfileReadyState ready_state() {
    return GlicEnabling::GetProfileReadyState(profile());
  }

  GlicWebContentsManagerImpl* GetContentsManager(GlicInstanceImpl* instance) {
    return static_cast<GlicWebContentsManagerImpl*>(
        instance->host().contents_manager());
  }

 private:
  std::optional<std::string_view> initial_policy_url_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test profiles have completed the Gemini FRE, so the user has already used
// Gemini in Chrome.
class GlicProviderChangeFromGeminiBrowserTest
    : public GlicProviderChangeBrowserTestBase {
 public:
  GlicProviderChangeFromGeminiBrowserTest()
      : GlicProviderChangeBrowserTestBase(std::nullopt) {}
};

class GlicProviderChangeFromGeicBrowserTest
    : public GlicProviderChangeBrowserTestBase {
 public:
  GlicProviderChangeFromGeicBrowserTest()
      : GlicProviderChangeBrowserTestBase(kPolicyUrl) {}
};

IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       AddingPolicyRequiresRelaunchAndRevertClearsIt) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  EXPECT_EQ(GlicProviderChange::kGeminiToGeic, pending_change());
  EXPECT_EQ(mojom::ProfileReadyState::kReady, ready_state());

  // Reverting the policy clears the pending change and restores kReady.
  UpdateGeminiEnterpriseUrlPolicy(std::nullopt);
  EXPECT_EQ(GlicProviderChange::kNone, pending_change());
  EXPECT_EQ(mojom::ProfileReadyState::kReady, ready_state());
}

IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       MaybeRelaunchIsNoOpWhenNoPendingChange) {
  base::UserActionTester user_action_tester;
  MaybeRelaunchForProviderChange(profile());
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "Glic.ProviderChange.RelaunchClicked"));
}

// A pending change doesn't affect the profile ready state, which keeps
// describing the latched provider.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       PendingProviderChangeDoesNotAffectReadyState) {
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  ASSERT_EQ(mojom::ProfileReadyState::kDisabledByAdmin, ready_state());

  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  EXPECT_EQ(GlicProviderChange::kGeminiToGeic, pending_change());
  EXPECT_EQ(mojom::ProfileReadyState::kDisabledByAdmin, ready_state());
}

IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeicBrowserTest,
                       RemovingPolicyRequiresRelaunch) {
  UpdateGeminiEnterpriseUrlPolicy(std::nullopt);
  EXPECT_EQ(GlicProviderChange::kGeicToGemini, pending_change());
  EXPECT_EQ(mojom::ProfileReadyState::kReady, ready_state());
}

IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeicBrowserTest,
                       ChangingToOtherGeicInstanceRequiresRelaunch) {
  UpdateGeminiEnterpriseUrlPolicy(kOtherPolicyUrl);
  EXPECT_EQ(GlicProviderChange::kGeicToOtherGeic, pending_change());
  EXPECT_EQ(mojom::ProfileReadyState::kReady, ready_state());
}

// Selecting consumer Gemini latches Gemini after a relaunch.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeicBrowserTest,
                       SelectingConsumerRequiresRelaunch) {
  profile()->GetProfilePolicyConnector()->OverrideIsManagedForTesting(false);
  profile()->GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_EQ(GlicProviderChange::kGeicToGemini, pending_change());
  EXPECT_EQ(mojom::ProfileReadyState::kReady, ready_state());
}

IN_PROC_BROWSER_TEST_F(
    GlicProviderChangeFromGeicBrowserTest,
    ChangingToCanonicalFormOfSameInstanceDoesNotRequireRelaunch) {
  UpdateGeminiEnterpriseUrlPolicy(kCanonicalPolicyUrl);
  EXPECT_EQ(GlicProviderChange::kNone, pending_change());
  EXPECT_EQ(mojom::ProfileReadyState::kReady, ready_state());
}

// A pending change doesn't affect an existing instance: it keeps working with
// the latched provider until Chrome relaunches, including after the side panel
// is closed and reopened.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       PendingProviderChangeDoesNotInterruptSession) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  PreventDeletionOnClose(instance);
  GlicWebContentsManagerImpl* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  EXPECT_EQ(std::nullopt, manager->error_type());

  ASSERT_OK(CloseGlicForTabAndWait(tab));
  ASSERT_OK_AND_ASSIGN(instance, OpenGlicForActiveTab());
  ASSERT_EQ(manager, GetContentsManager(instance));
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  EXPECT_EQ(std::nullopt, manager->error_type());
}

// An instance created before the provider change keeps the latched provider,
// including when an error panel clears after the change.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       ExistingInstanceReloadsGuestWhenErrorClears) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  // Consumer Gemini is disabled by admin, so the panel shows that error.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kDisabledByAdmin,
                                     instance));

  // Re-enabling it with a change pending clears the error and loads the guest.
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_OK(WaitUntilGuestIsShowing(instance));
}

// The warming pool refills after every open, so contents can be warmed before
// the provider change. A new instance with a pending change still uses them,
// and shows the relaunch panel when it adopts them.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       NewInstanceShowsRelaunchPanelOnWarmedContents) {
  ASSERT_OK(OpenGlicForActiveTab());

  // Warm a container before the provider changes, like the refill the pool
  // schedules after every open.
  GlicWebContentsWarmingPool& pool =
      coordinator().GetWebContentsWarmingPoolForTesting();
  ASSERT_TRUE(pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  GlicWebContentsManager* warmed = pool.GetWarmedContainerForTesting();
  ASSERT_TRUE(warmed);

  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  EXPECT_EQ(std::nullopt,
            static_cast<GlicWebContentsManagerImpl*>(warmed)->error_type());

  // A new instance on another tab adopts the warmed contents.
  ASSERT_TRUE(CreateUserInitiatedTab(GURL(url::kAboutBlankURL)));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  EXPECT_EQ(warmed, instance->host().contents_manager());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
}

// An instance created before the provider change keeps the latched provider
// even when it gets new contents, e.g. after being hibernated.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       ExistingInstanceKeepsSessionAfterHibernation) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  PreventDeletionOnClose(instance);
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  instance->Hibernate(GlicHibernationReason::kAwakeLimit);
  ASSERT_TRUE(instance->IsHibernated());

  ASSERT_OK_AND_ASSIGN(instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  EXPECT_EQ(std::nullopt, GetContentsManager(instance)->error_type());
}

// A new instance checks for a pending change and shows the relaunch panel. The
// user has already used Gemini in Chrome, so it's the prior user variant.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       OpeningGlicShowsGeicAddedPanel) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
}

// A user who hasn't completed the Gemini FRE is new to Gemini in Chrome, and
// gets the variant that introduces Gemini Enterprise.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       OpeningGlicShowsGeicAddedPanelForNewUser) {
  SetFRECompletion(profile(), prefs::FreStatus::kNotStarted);
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeic, instance));
}

// Ready state updates while the relaunch panel is showing (e.g. from an
// unrelated pref change) don't clear it and load the latched provider.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       RelaunchPanelPersistsAcrossReadyStateUpdates) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
  ClientLoadErrorCounter errors(instance->host());

  // Toggling GeminiSettings notifies ready state observers twice, ending in
  // kReady.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  ASSERT_EQ(mojom::ProfileReadyState::kReady, ready_state());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
  // Not reported again.
  EXPECT_EQ(errors.count(), 0);
}

// The relaunch panel takes priority over profile errors, since a relaunch
// replaces the provider they describe.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       RelaunchPanelTakesPriorityOverProfileErrors) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));

  // Consumer Gemini disabled by admin is a profile error for the latched
  // provider, but the relaunch panel stays.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  ASSERT_EQ(mojom::ProfileReadyState::kDisabledByAdmin, ready_state());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
}

// A guest load that fails after the relaunch panel is shown (e.g. on warmed
// contents) doesn't replace it.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       RelaunchPanelTakesPriorityOverGuestErrors) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
  ClientLoadErrorCounter errors(instance->host());
  GlicWebContentsManagerImpl* manager = GetContentsManager(instance);

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kSignInRequired,
  });
  EXPECT_EQ(mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
            manager->error_type());

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kDisabledByAdmin,
  });
  EXPECT_EQ(mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
            manager->error_type());
  EXPECT_EQ(0, errors.count());
}

IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeicBrowserTest,
                       OpeningGlicShowsGeicRemovedPanel) {
  UpdateGeminiEnterpriseUrlPolicy(std::nullopt);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini, instance));
}

IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeicBrowserTest,
                       OpeningGlicShowsOtherGeicPanel) {
  UpdateGeminiEnterpriseUrlPolicy(kOtherPolicyUrl);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeicToOtherGeic, instance));
}

// A pending provider change is not a failed client load: a show-only
// invocation is done once the visible relaunch-required panel is up, with
// kPendingProviderChange recorded as the client load error reason.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       ShowOnlyInvokeSucceedsOnRelaunchPanel) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::HistogramTester histogram_tester;
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();
#endif
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_TRUE(instance->IsShowing());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kPendingProviderChange);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeResult::kSuccess, 1);
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  const std::string event_name =
      metrics::structured::events::v2::glic::InvokeTerminated().event_name();
  EXPECT_EQ(GetSingleEventIntMetric(recorder.GetEvents(), event_name,
                                    "ClientLoadState"),
            static_cast<int64_t>(metrics::structured::events::v2::glic::
                                     GlicClientLoadState::LOAD_ERROR));
  EXPECT_EQ(GetSingleEventIntMetric(recorder.GetEvents(), event_name,
                                    "ClientLoadErrorReason"),
            static_cast<int64_t>(
                metrics::structured::events::v2::glic::
                    GlicClientLoadErrorReason::PENDING_PROVIDER_CHANGE));
#endif
}

// Unlike the sign-in panel, a pending provider change cannot clear without a
// relaunch, so an invocation that needs the client fails fast instead of
// waiting until timeout.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       InvokeWithPromptFailsFastOnRelaunchPanel) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.prompts = {"a prompt"};
  options.timeout = base::Minutes(5);
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(success_future.IsReady());
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kPendingProviderChange);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kClientLoadError, 1);
}

// An invocation that asks to be notified when the client connects must not
// complete on the relaunch panel and falsely report a client connection.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       InvokeWaitingForClientConnectedFailsOnRelaunchPanel) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<base::WeakPtr<GlicInstance>> connected_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.timeout = base::Minutes(5);
  options.on_client_connected = connected_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(connected_future.IsReady());
}

// An invocation that waits for FRE completion cannot complete on a relaunch
// panel, so it fails fast instead of hanging in WaitForFreCompletionTask until
// timeout.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       InvokeWaitingForFreCompletionFailsFastOnRelaunchPanel) {
  SetFRECompletion(profile(), prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(profile()));
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.fre_completion_wait_mode = FreCompletionWaitMode::kAlways;
  options.timeout = base::Minutes(5);
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(success_future.IsReady());
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kPendingProviderChange);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kClientLoadError, 1);
}

// When the panel is hidden (e.g. targeting an inactive background tab), no
// relaunch UI is visible to the user, so even a show-only invocation fails.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeminiBrowserTest,
                       HiddenShowOnlyInvokeFailsOnRelaunchPanel) {
  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  tabs::TabInterface* inactive_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(CreateUserInitiatedTab(GURL(url::kAboutBlankURL)));
  ASSERT_NE(GetTabListInterface()->GetActiveTab(), inactive_tab);

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(Target(*inactive_tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(success_future.IsReady());
}

// Adopting a warmed container whose stale-provider web client is ready to bind
// must not connect that client when the host has a pending provider change:
// the host stays in kError (kPendingProviderChange), a show-only invocation
// succeeds with ClientLoadState=LOAD_ERROR and PENDING_PROVIDER_CHANGE, and a
// subsequent prompt invocation fails fast with kClientLoadError.
IN_PROC_BROWSER_TEST_F(
    GlicProviderChangeFromGeminiBrowserTest,
    WarmedContainerDoesNotConnectStaleClientOnRelaunchPanel) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * first_instance,
                       OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(first_instance));

  GlicWebContentsWarmingPool& pool =
      coordinator().GetWebContentsWarmingPoolForTesting();
  ASSERT_TRUE(pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    GlicWebContentsManager* container = pool.GetWarmedContainerForTesting();
    return container && container->guest_contents_manager()
                            .has_pending_web_client_receiver_for_testing();
  }));
  GlicWebContentsManager* warmed = pool.GetWarmedContainerForTesting();
  ASSERT_TRUE(warmed);

  UpdateGeminiEnterpriseUrlPolicy(kPolicyUrl);

  ASSERT_TRUE(CreateUserInitiatedTab(GURL(url::kAboutBlankURL)));
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::HistogramTester histogram_tester;
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();
#endif
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(warmed, instance->host().contents_manager());
  EXPECT_FALSE(instance->host().IsWebClientConnected());
  EXPECT_FALSE(warmed->guest_contents_manager().HasActiveOrPendingWebClient());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kPendingProviderChange);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeResult::kSuccess, 1);
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  const std::string event_name =
      metrics::structured::events::v2::glic::InvokeTerminated().event_name();
  EXPECT_EQ(GetSingleEventIntMetric(recorder.GetEvents(), event_name,
                                    "ClientLoadState"),
            static_cast<int64_t>(metrics::structured::events::v2::glic::
                                     GlicClientLoadState::LOAD_ERROR));
  EXPECT_EQ(GetSingleEventIntMetric(recorder.GetEvents(), event_name,
                                    "ClientLoadErrorReason"),
            static_cast<int64_t>(
                metrics::structured::events::v2::glic::
                    GlicClientLoadErrorReason::PENDING_PROVIDER_CHANGE));
#endif

  // An invocation that needs the client still fails fast rather than using the
  // stale warmed container.
  base::test::TestFuture<void> prompt_success_future;
  base::test::TestFuture<GlicInvokeError> prompt_error_future;
  GlicInvokeOptions prompt_options(Target(*tab),
                                   mojom::InvocationSource::kTopChromeButton);
  prompt_options.prompts = {"a prompt"};
  prompt_options.timeout = base::Minutes(5);
  prompt_options.on_success = prompt_success_future.GetCallback();
  prompt_options.on_error = prompt_error_future.GetCallback();
  coordinator().Invoke(std::move(prompt_options));

  EXPECT_EQ(prompt_error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(prompt_success_future.IsReady());
}

// Completing GEiC sign-in in another instance does not clear a relaunch panel
// even when the guest has not loaded the updated guest URL.
IN_PROC_BROWSER_TEST_F(GlicProviderChangeFromGeicBrowserTest,
                       RelaunchPanelPersistsAcrossGeicSignInCompletion) {
  UpdateGeminiEnterpriseUrlPolicy(std::nullopt);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini, instance));
  ClientLoadErrorCounter errors(instance->host());
  GlicWebContentsManagerImpl* manager = GetContentsManager(instance);
  ASSERT_EQ(GlicWebContentsManagerImpl::GuestState::kLoading,
            manager->guest_state());
  const GURL guest_url_before_sign_in =
      manager->guest_contents()->GetVisibleURL();

  content::URLLoaderInterceptor interceptor(base::BindRepeating(
      [](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.host() == "business.gemini.google") {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-type: text/html\n\n", "<html></html>",
              params->client.get());
          return true;
        }
        return false;
      }));
  ASSERT_TRUE(CreateUserInitiatedTab(GURL(url::kAboutBlankURL)));
  content::WebContents* signin_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();
  base::test::TestFuture<void> signin_completed;
  GeicSignInController::GetForProfile(profile())
      ->ObserveSignInContentsForTesting(signin_contents,
                                        url::Origin::Create(GURL(kPolicyUrl)),
                                        signin_completed.GetCallback());
  ASSERT_TRUE(content::NavigateToURL(
      signin_contents,
      GURL("https://business.gemini.google/side-panel?csesidx=7")));
  ASSERT_TRUE(signin_completed.Wait());
  // Sign-in updates the guest URL, so without the fix the callback would see a
  // stale guest and reload it, clearing the relaunch panel.
  ASSERT_NE(guest_url_before_sign_in, ::glic::GetGuestURL(profile()));

  EXPECT_EQ(mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini,
            manager->error_type());
  EXPECT_EQ(guest_url_before_sign_in,
            manager->guest_contents()->GetVisibleURL());
  EXPECT_EQ(0, errors.count());
}

}  // namespace
}  // namespace glic
