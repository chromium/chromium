// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/containers/linear_find.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/common/glic_navigation.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_manager.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_hotkey.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/glic_user_status_code.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_search.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/context/glic_tab_favicon_observer.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_client_data_storage.h"
#include "chrome/browser/glic/host/glic_features.mojom-features.h"
#include "chrome/browser/glic/host/glic_guest_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_api_metrics.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/service/glic_actuation_locality_tracker.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_instance_limit_calculator.h"
#include "chrome/browser/glic/service/metrics/glic_instance_helper_metrics.h"
#include "chrome/browser/glic/test_support/glic_api_test.h"
#include "chrome/browser/glic/test_support/glic_api_test_passkeys.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_histogram_tester.h"
#include "chrome/browser/glic/test_support/initiator_capturing_navigation_observer.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/permissions/system/mock_platform_handle.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/browser_created_waiter.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/favicon/core/favicon_driver.h"
#include "components/favicon/core/favicon_driver_observer.h"
#include "components/metrics/metrics_service.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_test_utils.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/safe_browsing/buildflags.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/skills/features.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/sync/base/command_line_switches.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/variations/active_field_trials.h"
#include "components/variations/synthetic_trial_registry.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/memory_coordinator_browsertest_util.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_navigation_observer.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "pdf/buildflags.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/profiles/profile_picker.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/widget/glic_widget.h"
#include "chrome/browser/media/audio_ducker.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/passwords/ui_utils.h"  // nogncheck
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/scoped_authenticator_environment_for_testing.h"
#include "device/fido/virtual_fido_device_factory.h"
#include "ui/display/screen.h"
#include "ui/views/widget/widget_delegate.h"
#endif

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/interstitials/security_interstitial_page_test_utils.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#endif

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#endif

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection_platform_delegate.h"
#include "third_party/jni_zero/jni_zero.h"
#endif

#if defined(ADDRESS_SANITIZER) || defined(THREAD_SANITIZER) || \
    defined(MEMORY_SANITIZER)
#define SLOW_BINARY
#endif

#if BUILDFLAG(IS_ANDROID)
// Used to disable tests for android which have not yet been vetted for android.
// These should be temporary, either the test should be enabled on android or
// explicitly disabled for android later.
#define NOT_VETTED_ON_ANDROID
#endif

namespace glic {

class TestExperimentalTriggeringUpdatesHandler
    : public mojom::ExperimentalTriggeringUpdatesHandler {
 public:
  TestExperimentalTriggeringUpdatesHandler(
      mojo::PendingReceiver<mojom::ExperimentalTriggeringUpdatesHandler>
          receiver,
      base::RepeatingCallback<void(mojom::SubscriberObservationType)> callback)
      : receiver_(this, std::move(receiver)), callback_(std::move(callback)) {}

  void OnUpdate(mojom::ExperimentalTriggeringUpdatePtr update,
                mojom::SubscriberObservationType observation) override {
    if (update) {
      last_update_ = std::move(update);
    }
    last_observation_ = observation;
    if (callback_) {
      callback_.Run(observation);
    }
  }

  mojom::ExperimentalTriggeringUpdatePtr GetUpdate() {
    return last_update_.Clone();
  }
  mojom::SubscriberObservationType GetObservation() const {
    return last_observation_;
  }

 private:
  mojo::Receiver<mojom::ExperimentalTriggeringUpdatesHandler> receiver_;
  base::RepeatingCallback<void(mojom::SubscriberObservationType)> callback_;
  mojom::ExperimentalTriggeringUpdatePtr last_update_;
  mojom::SubscriberObservationType last_observation_;
};

namespace {
std::string GlicTabId(tabs::TabHandle tab_handle) {
  return base::NumberToString(tab_handle.raw_value());
}

// Must match the payload expected by ConfirmationResponseTests in
// glic_api_browsertest.ts.
constexpr uint8_t kTestConfirmationResponsePayload[] = {0xde, 0xad, 0xbe, 0xef};

}  // namespace

// All tests in this file use the same test params here.
struct TestParams {
  // This is only used by one fixture.
  bool enable_scroll_to_pdf = false;
  bool trust_first_onboarding_arm1 = false;
  bool trust_first_onboarding_arm2 = false;
  bool skills_v2 = false;
  bool enable_embedded_pdf_bytes_extraction = false;
  bool enable_execute_js = false;
  bool enable_drive_picker = false;
  bool enable_ssr = false;
  bool enable_fre_ssr = false;
  // Latches the profile to Gemini Enterprise in Chrome (GEiC) instead of
  // consumer Gemini, with the mock client as the GE guest.
  bool geic = false;
};

class WithTestParams : public testing::WithParamInterface<TestParams> {
 public:
  WithTestParams() {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam().geic) {
      enabled_features.push_back({features::kGeic, {}});
    }
    if (GetParam().enable_ssr) {
      enabled_features.push_back({features::kGlicSsr, {}});
    } else {
      disabled_features.push_back(features::kGlicSsr);
    }
    if (GetParam().enable_fre_ssr) {
      enabled_features.push_back({features::kGlicFreSsr, {}});
    } else {
      disabled_features.push_back(features::kGlicFreSsr);
    }
    test_param_features_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }

  static std::string PrintTestVariant(
      const ::testing::TestParamInfo<TestParams>& info) {
    std::vector<std::string> result;
    if (info.param.enable_scroll_to_pdf) {
      result.push_back("EnableScrollToPdf");
    }
    if (info.param.trust_first_onboarding_arm1) {
      result.push_back("TrustFirstOnboardingArm1");
    }
    if (info.param.trust_first_onboarding_arm2) {
      result.push_back("TrustFirstOnboardingArm2");
    }
    if (info.param.skills_v2) {
      result.push_back("SkillsV2");
    }
    if (info.param.enable_embedded_pdf_bytes_extraction) {
      result.push_back("EnableEmbeddedPdfBytesExtraction");
    }
    if (info.param.enable_execute_js) {
      result.push_back("EnableExecuteJs");
    }
    if (info.param.enable_drive_picker) {
      result.push_back("EnableDrivePicker");
    }
    if (info.param.enable_ssr) {
      result.push_back("EnableSsr");
    }
    if (info.param.enable_fre_ssr) {
      result.push_back("EnableFreSsr");
    }
    if (info.param.geic) {
      result.push_back("Geic");
    }
    if (result.empty()) {
      return "Default";
    }
    return base::JoinString(result, "_");
  }

  // Configures the GEiC guest URL to be `guest_url` (the mock client) if the
  // `geic` param is set. Must be called from `SetUpCommandLine()`.
  void MaybeAppendGeicSwitches(base::CommandLine* command_line,
                               const GURL& guest_url) {
    if (!GetParam().geic) {
      return;
    }
    command_line->AppendSwitchASCII(::switches::kGeicGuestURL,
                                    guest_url.spec());
    // Allows the non-allowlisted test server guest URL.
    command_line->AppendSwitch(::switches::kGeicAllowAnyGuestURL);
  }

  // Returns whether the test profile should be latched to GEiC.
  bool IsGeic() const { return GetParam().geic; }

  // Checks that `service`'s profile is latched to the provider selected by the
  // test params, so that a `Geic` variant can't silently run as consumer.
  // Callers should wrap this in `ASSERT_NO_FATAL_FAILURE()` to fail fast.
  void AssertProviderMatchesParams(const GlicKeyedService& service) const {
    ASSERT_EQ(service.provider_spec().GetSettingsSectionId(),
              IsGeic() ? kGeminiEnterpriseSettingsSectionId
                       : kGeminiSettingsSectionId);
  }

 private:
  base::test::ScopedFeatureList test_param_features_;
};

std::unique_ptr<net::test_server::HttpResponse> SorryPageRequestHandler(
    const net::test_server::HttpRequest& request) {
  if (request.method != net::test_server::METHOD_GET ||
      !base::StartsWith(request.relative_url, "/sorry/index.html")) {
    return nullptr;
  }
  auto result = std::make_unique<net::test_server::BasicHttpResponse>();
  result->set_code(net::HttpStatusCode::HTTP_OK);
  result->set_content_type("text/html");
  result->set_content("Sorry!");
  return result;
}

class GlicApiTest : public GlicApiBrowserTest,
                    public WithTestParams,
                    public GlicApiTestPasskeys {
 public:
  GlicApiTest()
      : GlicApiBrowserTest(GlicTestJsPath("./glic_api_browsertest.js")) {
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&SorryPageRequestHandler));
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&SorryPageRequestHandler));
    scoped_vmodule_switches_.InitWithSwitches("*glic*=1");
    features_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kGlic, {}},
         {features::kGlicProcessCounterAbuseVerdict, {}},
         {features::kGlicReportScriptToolRejections, {}},
         {features::kGlicWebContentsWarming,
          {// Effectively disable warming in this test, as it can make
           // understanding logs difficult. Note that disabling this feature
           // would enable the older instance warming method.
           {features::kGlicWebContentsWarmingDelay.name, "7d"}}},
         {features::kGlicRollout, {}},
         {features::kGlicScrollTo, {}},
         {mojom::features::kGlicMultiTab, {}},
         {features::kGlicWebActuationSetting, {}},
         {features::kGlicCaptureRegion, {}},
         {features::kGlicPopupWindowsEnabled, {}},
         {features::kLogJsConsoleMessages, {}},
         {features::kGlicUserStatusCheck,
          {{features::kGlicUserStatusRefreshApi.name, "true"},
           {features::kGlicUserStatusThrottleInterval.name, "2s"}}},
         {features::kGlicOpenPasswordManagerSettingsPageApi, {}},
         {features::kGlicOpenContactInfoSettingsPageApi, {}},
         {features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}},
         {blink::features::kAIPageContentTrackedElementsIframe, {}}},
        /*disabled_features=*/
        {
            features::kGlicWarming,
            features::kGlicDaisyChainNewTabs,
            features::kGlicCountryFiltering,
            features::kGlicLocaleFiltering,
        });
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicApiBrowserTest::SetUpCommandLine(command_line);
    MaybeAppendGeicSwitches(command_line, GetGuestURL());
  }

  void SetUpOnMainThread() override {
    GlicApiBrowserTest::SetUpOnMainThread();
    ASSERT_NO_FATAL_FAILURE(AssertProviderMatchesParams(*service()));

    ASSERT_TRUE(content::NavigateToURL(
        GetTabListInterface()->GetActiveTab()->GetContents(),
        GetTestUrl("page.html")));
  }

#if !BUILDFLAG(IS_ANDROID)
  void CloseMainBrowserWithIncognitoKeepAlive() {
    PlatformBrowserTest::CreateIncognitoBrowser();
    CloseBrowserAsynchronously(GetBrowserWindowInterface());
  }

  GlicWidget* GetGlicWidget() {
    GlicInstanceImpl* instance = GetOnlyGlicInstance();
    if (!instance) {
      return nullptr;
    }
    views::View* view = instance->GetActiveEmbedderGlicViewForTesting();
    if (!view) {
      return nullptr;
    }
    return static_cast<GlicWidget*>(view->GetWidget());
  }

  TestResult<> WaitUntilCanResize(bool can_resize) {
    return RunUntilEqual(
        [&]() {
          auto* widget = GetGlicWidget();
          return widget
                     ? (widget->widget_delegate()->CanResize() ? "CanResize"
                                                               : "CannotResize")
                     : "NoWidget";
        },
        can_resize ? std::string("CanResize") : std::string("CannotResize"));
  }
#endif

  int GetPopupCount() {
    int popup_count = 0;
    ProfileBrowserCollection::GetForProfile(GetProfile())
        ->ForEach([&popup_count](BrowserWindowInterface* browser) {
          if (browser->GetType() == BrowserWindowInterface::TYPE_POPUP) {
            popup_count++;
          }
          return true;
        });
    return popup_count;
  }

 private:
  logging::ScopedVmoduleSwitches scoped_vmodule_switches_;
  base::test::ScopedFeatureList features_;
};

class GlicApiTestNoFloatyOrLiveMode : public GlicApiTest {
 public:
  GlicApiTestNoFloatyOrLiveMode() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {},
        /*disabled_features=*/
        {features::kGlicLiveMode});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class GlicApiTestWithFastTimeout : public GlicApiTest {
 public:
  GlicApiTestWithFastTimeout() {
    features_fast_timeout_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{
            features::kGlicWebClientLoadTimes,
            {
#if defined(SLOW_BINARY)
                {features::kGlicMaxLoadingTimeMs.name, "6000"},
#else
                {features::kGlicMaxLoadingTimeMs.name, "2000"},
#endif
            },
        }},
        /*disabled_features=*/
        {});
  }

 private:
  base::test::ScopedFeatureList features_fast_timeout_;
};

class GlicApiTestWithNewTabDaisyChain : public GlicApiTest {
 public:
  GlicApiTestWithNewTabDaisyChain() {
    daisy_chain_features_.InitAndEnableFeature(
        features::kGlicDaisyChainNewTabs);
  }

  void SetUpOnMainThread() override {
    // Daisy chaining side panels across tabs is only supported on Desktop
    // platforms (including Desktop Android).
    SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
    GlicApiTest::SetUpOnMainThread();
    GetProfile()->GetPrefs()->SetBoolean(
        prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, true);
  }

 private:
  base::test::ScopedFeatureList daisy_chain_features_;
};

class GlicApiMultiProfileTest : public GlicApiTest {
 public:
  BrowserWindowInterface* CreateBrowserWithNewProfile() {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    base::FilePath new_path =
        profile_manager->GenerateNextProfileDirectoryPath();
    Profile& new_profile =
        profiles::testing::CreateProfileSync(profile_manager, new_path);
    return PlatformBrowserTest::CreateBrowser(&new_profile);
#else
    NOTREACHED();
#endif
  }
};

// Fixtures for consumer-only APIs, instantiated with
// `ConsumerOnlyTestParamSet()`. The JS test is found by test name, so these
// share `GlicApiTest`'s JS tests.
//
// Tests of the Actor API. GEiC doesn't support actuation without
// `features::kGeicActuation`, so the actor handler isn't bound for it.
using GlicApiActorTest = GlicApiTest;
using GlicApiMultiProfileActorTest = GlicApiMultiProfileTest;
// Tests of Chrome sign-in state. GEiC doesn't use the Chrome primary account;
// see `GlicGeicApiBrowserTest.testSignInPauseStateGeic`.
using GlicApiConsumerAuthTest = GlicApiTest;
// Tests of captureRegion, which is consumer-only (not supported by GEiC).
using GlicApiCaptureRegionTest = GlicApiTest;
// Tests of Floaty / detached panel, which is consumer-only (not supported by
// GEiC).
using GlicApiFloatyTest = GlicApiTest;
using GlicApiFloatyWithNewTabDaisyChainTest = GlicApiTestWithNewTabDaisyChain;

// Tests of experimental triggering ("Spark"), which is consumer-only: GEiC
// doesn't bind `ExperimentalTriggeringClient`.
class GlicApiExperimentalTriggeringTest : public GlicApiTest {
 public:
  GlicApiExperimentalTriggeringTest() {
    feature_list_.InitAndEnableFeature(features::kGlicExperimentalTriggering);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class GlicApiTestWithWebContentsWarming : public GlicApiTest {
 public:
  GlicApiTestWithWebContentsWarming() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicWebContentsWarming,
          {
              {features::kGlicWebContentsWarmingDelay.name, "200ms"},
          }},
         {features::kGlicWarming, {{features::kGlicWarmingDelayMs.name, "0"}}}},
        {});
  }

  void SetUpOnMainThread() override {
    GlicApiTest::SetUpOnMainThread();
    coordinator().GetWebContentsWarmingPoolForTesting().Shutdown();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

#if !BUILDFLAG(IS_ANDROID)
// Test fixture for WebAuthn requests triggered in a background-warmed guest
// WebContents.
class GlicApiTestWebAuthnInWarmedGuest
    : public GlicApiTestWithWebContentsWarming {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicApiTestWithWebContentsWarming::SetUpCommandLine(command_line);
    // The WebAuthn specification forbids requests from numeric IP addresses
    // (such as 127.0.0.1). Therefore, the test guest navigates to localhost.
    // 1. kGlicDev: Bypasses GlicGuestNavigationThrottle origin restrictions so
    //    that navigating to localhost is allowed.
    command_line->AppendSwitch(::switches::kGlicDev);
    // 2. ignore-certificate-errors: Accepts the embedded HTTPS test server's
    //    certificate for localhost.
    command_line->AppendSwitch("ignore-certificate-errors");
  }
};

class WebAuthnDialogObserver
    : public ChromeAuthenticatorRequestDelegate::TestObserver {
 public:
  explicit WebAuthnDialogObserver(base::RepeatingClosure quit_closure)
      : quit_closure_(std::move(quit_closure)) {
    ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(this);
  }
  ~WebAuthnDialogObserver() {
    ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(nullptr);
  }
  void UIShown(ChromeAuthenticatorRequestDelegate* delegate) override {
    ui_shown_ = true;
    quit_closure_.Run();
  }
  bool ui_shown() const { return ui_shown_; }

 private:
  base::RepeatingClosure quit_closure_;
  bool ui_shown_ = false;
};
#endif  // !BUILDFLAG(IS_ANDROID)

class GlicApiTestWithPixelOutput : public GlicApiTest {
 public:
  GlicApiTestWithPixelOutput() {
    // Pixel output is necessary for some tests, but it slows down the tests
    // significantly, and may cause flakes on some platforms.
    EnablePixelOutput();
  }
};

class GlicApiTestWithDefaultTabContextDisabled : public GlicApiTest {
 public:
  GlicApiTestWithDefaultTabContextDisabled() {
    feature_list_.InitWithFeatures({},
                                   {features::kGlicDefaultTabContextSetting});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class GlicApiTestWithActionFirstSuggestionsDisabled : public GlicApiTest {
 public:
  GlicApiTestWithActionFirstSuggestionsDisabled() {
    feature_list_.InitWithFeatures({}, {features::kGlicActionFirstSuggestions});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class GlicApiTestWithActionFirstSuggestionsEnabled : public GlicApiTest {
 public:
  GlicApiTestWithActionFirstSuggestionsEnabled() {
    feature_list_.InitWithFeatures({features::kGlicActionFirstSuggestions}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

using GlicApiFloatyWithDefaultTabContextDisabledTest =
    GlicApiTestWithDefaultTabContextDisabled;

class GlicApiTestWithBlankInstanceDelay : public GlicApiTest {
 public:
  GlicApiTestWithBlankInstanceDelay() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kGlicRemoveBlankInstancesOnClose, {{"delay", "100ms"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class GlicApiTestWithExperimentalTriggeringScreenshot : public GlicApiTest {
 public:
  GlicApiTestWithExperimentalTriggeringScreenshot() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicExperimentalTriggering, {}},
         {features::kGlicExperimentalTriggeringScreenshot, {}},
         {features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}}},
        {});
  }

 protected:
  base::expected<actor::TaskId, std::string> CreateActorTaskObservingActiveTab(
      GlicInstance* instance) {
    ASSIGN_OR_RETURN(actor::TaskId task_id,
                     GlicApiTest::CreateActorTask(instance));
    actor::ActorKeyedService* actor_service =
        actor::ActorKeyedService::Get(GetProfile());
    actor::ActorTask* task =
        actor_service ? actor_service->GetTask(task_id) : nullptr;
    if (!task) {
      return base::unexpected("ActorTask not found in ActorKeyedService");
    }
    tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
    if (!active_tab) {
      return base::unexpected("No active tab found in TabListInterface");
    }
    task->ObserveActorSurfaceOnce(
        actor::ActorSurfaceHandle::From(active_tab->GetHandle()));
    return task_id;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextDisabled,
                       testDefaultTabContextApiIsUndefinedWhenFeatureDisabled) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testCanAttachPanelDetachedTabClosed \
  DISABLED_testCanAttachPanelDetachedTabClosed
#else
#define MAYBE_testCanAttachPanelDetachedTabClosed \
  testCanAttachPanelDetachedTabClosed
#endif
IN_PROC_BROWSER_TEST_P(GlicApiFloatyWithDefaultTabContextDisabledTest,
                       MAYBE_testCanAttachPanelDetachedTabClosed) {
  ASSERT_OK(OpenGlicForActiveTab());
  // Save first tab.
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();

  // Runs the JS test until the first `advanceToNextStep()`.
  ExecuteJsTest();

  // The JS test is now paused.
  // Add a new tab to keep the browser alive before closing the active tab.
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test.html"));
  first_tab->Close();

  // Continue the JS test to verify canAttachPanel becomes false.
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextDisabled,
                       testPinTabsHaveNoEffectOnFocusedTab) {
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  const int first_tab_id = first_tab->GetHandle().raw_value();

  tabs::TabInterface* second_tab = CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  const int second_tab_id = second_tab->GetHandle().raw_value();

  ASSERT_OK(OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value(
                     base::DictValue()
                         .Set("tabId1", base::NumberToString(first_tab_id))
                         .Set("tabId2", base::NumberToString(second_tab_id)))});
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testAttachPanel DISABLED_testAttachPanel
#else
#define MAYBE_testAttachPanel testAttachPanel
#endif
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, MAYBE_testAttachPanel) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetSendTabToSelfDevicesFeatureDisabled) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testSendTabToSelfFeatureDisabled) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

class GlicApiTestWithSendTabToSelf : public GlicApiTest {
 public:
  static constexpr char kTargetDeviceGuid[] = "device_guid_1";

  GlicApiTestWithSendTabToSelf() {
    send_tab_to_self_features_.InitAndEnableFeature(
        mojom::features::kGlicSendTabToSelf);
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              send_tab_to_self::StubSendTabToSelfSyncService>();
        }));
    GlicApiTest::SetUpBrowserContextKeyedServices(context);
  }

  send_tab_to_self::FakeSendTabToSelfModel* GetFakeSendTabToSelfModel() {
    auto* stub_service =
        static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
            SendTabToSelfSyncServiceFactory::GetForProfile(GetProfile()));
    return stub_service ? stub_service->GetFakeSendTabToSelfModel() : nullptr;
  }

  send_tab_to_self::FakeSendTabToSelfModel* SetUpTestTargetDevice() {
    auto* fake_model = GetFakeSendTabToSelfModel();
    CHECK(fake_model);
    fake_model->SetTargetDeviceInfoSortedList({syncer::RemoteDeviceInfo(
        "My Phone", kTargetDeviceGuid, syncer::DeviceInfo::FormFactor::kPhone,
        syncer::DeviceInfo::OsType::kAndroid,
        base::Time::FromMillisecondsSinceUnixEpoch(1700000000000.0),
        /*has_high_precision_timestamp=*/false)});
    return fake_model;
  }

 private:
  base::test::ScopedFeatureList send_tab_to_self_features_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithSendTabToSelf,
                       testGetSendTabToSelfDevicesFeatureEnabled) {
  SetUpTestTargetDevice();

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithSendTabToSelf,
                       testGetSendTabToSelfDevicesModelNotReady) {
  auto* fake_model = SetUpTestTargetDevice();
  fake_model->SetIsReady(false);

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithSendTabToSelf,
                       testSendTabToSelfCustomUrl) {
  auto* fake_model = SetUpTestTargetDevice();

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  std::vector<std::string> guids = fake_model->GetAllGuids();
  ASSERT_EQ(guids.size(), 2u);
  const send_tab_to_self::SendTabToSelfEntry* first_entry =
      fake_model->GetEntryByGUID(guids[0]);
  const send_tab_to_self::SendTabToSelfEntry* second_entry =
      fake_model->GetEntryByGUID(guids[1]);
  ASSERT_TRUE(first_entry);
  ASSERT_TRUE(second_entry);
  if (first_entry->GetURL() != GURL("https://www.example.com/article")) {
    std::swap(first_entry, second_entry);
  }
  EXPECT_EQ(first_entry->GetURL(), GURL("https://www.example.com/article"));
  EXPECT_EQ(first_entry->GetTitle(), "Example Article");
  EXPECT_EQ(first_entry->GetTargetDeviceSyncCacheGuid(), kTargetDeviceGuid);
  EXPECT_EQ(second_entry->GetURL(), GURL("https://www.example.com/untitled"));
  EXPECT_EQ(second_entry->GetTitle(), "");
  EXPECT_EQ(second_entry->GetTargetDeviceSyncCacheGuid(), kTargetDeviceGuid);
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithSendTabToSelf,
                       testSendTabToSelfExplicitTabId) {
  auto* fake_model = SetUpTestTargetDevice();

  base::test::TestFuture<std::string> send_guid_future;
  fake_model->SetSendEntryCallback(base::BindLambdaForTesting(
      [&](const send_tab_to_self::SendTabToSelfEntry* entry) {
        send_guid_future.SetValue(entry ? entry->GetGUID() : std::string());
      }));

  ASSERT_OK(OpenGlicForActiveTab());
  const GURL second_tab_url =
      embedded_test_server()->GetURL("/browser_tests/test.html");
  tabs::TabInterface* second_tab = CreateBackgroundTab(second_tab_url);
  const int tab_id = second_tab->GetHandle().raw_value();

  ExecuteJsTest({.params = base::Value(base::DictValue().Set(
                     "tabId", base::NumberToString(tab_id)))});

  const send_tab_to_self::SendTabToSelfEntry* entry =
      fake_model->GetEntryByGUID(send_guid_future.Get());
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->GetURL(), second_tab_url);
  EXPECT_EQ(entry->GetTargetDeviceSyncCacheGuid(), kTargetDeviceGuid);
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithSendTabToSelf,
                       testSendTabToSelfRejectsErrors) {
  auto* fake_model = SetUpTestTargetDevice();

  ASSERT_OK(OpenGlicForActiveTab());
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(content::NavigateToURL(active_tab->GetContents(),
                                     GURL("chrome://version")));
  base::DictValue params;
  params.Set("invalidUrlTabId",
             base::NumberToString(active_tab->GetHandle().raw_value()));
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* incognito =
      PlatformBrowserTest::CreateIncognitoBrowser();
  tabs::TabInterface* incognito_tab = CreateBackgroundTab(
      incognito, embedded_test_server()->GetURL("/browser_tests/test.html"));
  params.Set("otherProfileTabId",
             base::NumberToString(incognito_tab->GetHandle().raw_value()));
#endif
  ExecuteJsTest({.params = base::Value(std::move(params))});
  EXPECT_TRUE(fake_model->GetAllGuids().empty());
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithSendTabToSelf,
                       testSendTabToSelfModelNotReady) {
  auto* fake_model = SetUpTestTargetDevice();
  fake_model->SetIsReady(false);

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  EXPECT_TRUE(fake_model->GetAllGuids().empty());
}

class GlicOnboardingApiTest : public GlicApiTest {
 public:
  GlicOnboardingApiTest() {
    glic_test_environment().SetFreStatusForNewProfiles(
        prefs::FreStatus::kNotStarted);
  }

  void TearDownOnMainThread() override {
    ForceConnectionTypeForTesting(std::nullopt);
    GlicApiTest::TearDownOnMainThread();
  }
};

class GlicApiTestSystemSettingsTest : public GlicApiTest {
 public:
  GlicApiTestSystemSettingsTest() {
    system_permission_settings::SetInstanceForTesting(&mock_platform_handle);
    // Glic initialization queries initial state for various system permissions
    // (such as Geolocation, Microphone, and Camera). Return default values
    // for all unspecified permissions to prevent unexpected mock call failures.
    EXPECT_CALL(mock_platform_handle, IsAllowed(testing::_))
        .Times(testing::AnyNumber())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(mock_platform_handle, IsDenied(testing::_))
        .Times(testing::AnyNumber())
        .WillRepeatedly(testing::Return(false));
    EXPECT_CALL(mock_platform_handle, CanPrompt(testing::_))
        .Times(testing::AnyNumber())
        .WillRepeatedly(testing::Return(true));
  }

  ~GlicApiTestSystemSettingsTest() override {
    system_permission_settings::SetInstanceForTesting(nullptr);
  }

  testing::NiceMock<system_permission_settings::MockPlatformHandle>
      mock_platform_handle;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestSystemSettingsTest,
                       testOpenOsMediaPermissionSettings) {
  ASSERT_OK(OpenGlicForActiveTab());
  base::test::TestFuture<void> signal;
  EXPECT_CALL(
      mock_platform_handle,
      OpenSystemSettings(testing::_, ContentSettingsType::MEDIASTREAM_MIC))
      .WillOnce(base::test::InvokeFuture(signal));

  // Trigger the openOsPermissionSettingsMenu API with 'media'.
  ExecuteJsTest();
  // Wait for OpenSystemSettings to be called.
  EXPECT_TRUE(signal.Wait());
}

IN_PROC_BROWSER_TEST_P(GlicApiTestSystemSettingsTest,
                       testOpenOsGeoPermissionSettings) {
  ASSERT_OK(OpenGlicForActiveTab());
  base::test::TestFuture<void> signal;
  EXPECT_CALL(mock_platform_handle,
              OpenSystemSettings(testing::_, ContentSettingsType::GEOLOCATION))
      .WillOnce(base::test::InvokeFuture(signal));

  // Trigger the openOsPermissionSettingsMenu API with 'geolocation'.
  ExecuteJsTest();
  // Wait for OpenSystemSettings to be called.
  EXPECT_TRUE(signal.Wait());
}

IN_PROC_BROWSER_TEST_P(GlicApiTestSystemSettingsTest,
                       testGetOsMicrophonePermissionStatusAllowed) {
  EXPECT_CALL(mock_platform_handle,
              IsAllowed(ContentSettingsType::MEDIASTREAM_MIC))
      .WillRepeatedly(testing::Return(true));
  ASSERT_OK(OpenGlicForActiveTab());

  // Trigger the GetOsMicrophonePermissionStatus API and check if it returns
  // true as mocked by this test.
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestSystemSettingsTest,
                       testGetOsMicrophonePermissionStatusNotAllowed) {
  EXPECT_CALL(mock_platform_handle,
              IsAllowed(ContentSettingsType::MEDIASTREAM_MIC))
      .WillRepeatedly(testing::Return(false));
  ASSERT_OK(OpenGlicForActiveTab());

  // Trigger the GetOsMicrophonePermissionStatus API and check if it returns
  // false as mocked by this test.
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicOnboardingApiTest, testIsOnboardingCompleted) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  glic::SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicOnboardingApiTest, testSetOnboardingCompleted) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));

// Android doesn't use global hotkeys or a taskbar launcher
#if !BUILDFLAG(IS_ANDROID)
  base::test::TestFuture<void> default_browser_check_called;
  // Ensure that CheckDefaultBrowserToEnableLauncher was called.
  GlicLauncherConfiguration::SetCheckDefaultBrowserCallbackForTesting(
      default_browser_check_called.GetRepeatingCallback());
#endif

  base::UserActionTester user_action_tester;
  EXPECT_EQ(0,
            user_action_tester.GetActionCount("Glic.Onboarding.OptInAccept"));

  ContinueJsTest();

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return GlicEnabling::HasConsentedForProfile(GetProfile()); }));

// Android doesn't use global hotkeys or a taskbar launcher
#if !BUILDFLAG(IS_ANDROID)
  // Wait for the default browser check to be called.
  EXPECT_TRUE(default_browser_check_called.Wait());
  GlicLauncherConfiguration::SetCheckDefaultBrowserCallbackForTesting(
      base::RepeatingClosure());
#endif

  EXPECT_EQ(1,
            user_action_tester.GetActionCount("Glic.Onboarding.OptInAccept"));

  ContinueJsTest();
}

class GlicApiTestWithDefaultTabContextEnabled : public GlicApiTest {
 public:
  GlicApiTestWithDefaultTabContextEnabled() {
    feature_list_.InitWithFeatures({features::kGlicDefaultTabContextSetting},
                                   {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextEnabled,
                       testGetDefaultTabContextPermissionState) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled,
                                       false);
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextEnabled, testPinOnBind) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextEnabled,
                       testNoPinOnBindWhenSettingOff) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled,
                                       false);

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPinCandidatesSingleTab) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  // The tab is automatically pinned. Unpin it now.
  GetOnlyGlicInstance()->GetSharingManagerInternal().UnpinAllTabs();
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPinCandidatesExcludeNonMatches) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test_iframe.html"));
  ASSERT_OK(OpenGlicForActiveTab());
  GetOnlyGlicInstance()->GetSharingManagerInternal().UnpinAllTabs();
  ExecuteJsTest();
}

// Flaky on MSan.
#if defined(MEMORY_SANITIZER)
#define MAYBE_testGetPinCandidatesWithPanelClosed \
  DISABLED_testGetPinCandidatesWithPanelClosed
#else
#define MAYBE_testGetPinCandidatesWithPanelClosed \
  testGetPinCandidatesWithPanelClosed
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testGetPinCandidatesWithPanelClosed) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  PreventDeletionOnClose();

  // Save first tab.
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();

  ExecuteJsTest();

  CreateAndActivateTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test.html"));
  ContinueJsTest();

  // Activate the first tab again to reuse GlicInstance 1.
  ActivateTab(first_tab);

  // Opens the panel again.
  ASSERT_OK(OpenGlicForActiveTab());
  ContinueJsTest();
}

// TODO(crbug.com/530946737): Failing on tablet builders.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_testGetFormFactor DISABLED_testGetFormFactor
#else
#define MAYBE_testGetFormFactor testGetFormFactor
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testGetFormFactor) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetFocusedTabStateV2) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testClosePanel) {
  ASSERT_OK(OpenGlicForActiveTab());
  PreventDeletionOnClose();
  ExecuteJsTest();
  ASSERT_OK(WaitForGlicClose());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testClosePanelAndShutdown) {
  ASSERT_OK(OpenGlicForActiveTab());
  PreventDeletionOnClose();
  ExecuteJsTest();
  ASSERT_OK(WaitForGlicClose());
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testShowProfilePicker) {
  base::test::TestFuture<void> profile_picker_opened;
  ProfilePicker::AddOnProfilePickerOpenedCallbackForTesting(
      profile_picker_opened.GetCallback());
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_TRUE(profile_picker_opened.Wait());
}
#endif

#if !BUILDFLAG(IS_ANDROID)
// TODO(https://crbug.com/512641949): Fix flakes on debug builds.
#if !defined(NDEBUG)
#define MAYBE_testPanelActive DISABLED_testPanelActive
#else
#define MAYBE_testPanelActive testPanelActive
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testPanelActive) {
  ASSERT_OK(OpenGlicForActiveTab());
  PreventDeletionOnClose();
  ExecuteJsTest();

  // Opening a new browser window will deactivate the previous one, and make
  // the panel not active.
  auto params = std::make_unique<NavigateParams>(
      InProcessBrowserTest::browser()->GetProfile(), GURL("about:blank"),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params->disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  base::WeakPtr<content::NavigationHandle> navigation_handle =
      glic::Navigate(std::move(params));

  ContinueJsTest();
}
#endif

// OS-global launcher hotkeys are not supported on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetOsHotkeyState) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value(base::DictValue().Set(
                     "expectedHotkey", GetHotkeyString()))});
  g_browser_process->local_state()->SetString(prefs::kGlicLauncherHotkey,
                                              "Ctrl+Shift+1");
  ContinueJsTest({.params = base::Value(base::DictValue().Set(
                      "expectedHotkey", GetHotkeyString()))});
  g_browser_process->local_state()->SetString(prefs::kGlicLauncherHotkey, "");
  ContinueJsTest({.params = base::Value(base::DictValue().Set(
                      "expectedHotkey", GetHotkeyString()))});
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetFocusedTabStateV2WithNavigation) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  // Navigate the active tab.
  auto* active_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*active_tab, GetTestUrl("page2.html"));
  ContinueJsTest();

  // Create and activate a second tab.
  auto* second_tab = CreateAndActivateTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test.html"));
  // Pin the tab so that it is eligible for sharing and focused.
  GetOnlyGlicInstance()->GetSharingManager()->PinTabs(
      {second_tab->GetHandle()});
  ContinueJsTest();
}
IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetFocusedTabStateV2WithNavigationWhenInactive) {
  ASSERT_OK(OpenGlicForActiveTab());
  // Prevent the instance from being deleted when closed.
  PreventDeletionOnClose();
  ExecuteJsTest();

  // Close the panel.
  auto* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  // Navigate the tab.
  NavigateTab(*tab, GetTestUrl("page2.html"));
  ContinueJsTest();

  // Reopen Glic.
  ASSERT_OK(OpenGlicForActiveTab());
  ContinueJsTest();
}
// TODO(b/548051210): Flaky on Android and Linux due to debounce timing.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#define MAYBE_testSingleFocusedTabUpdatesOnTabEvents \
  testSingleFocusedTabUpdatesOnTabEvents
#else
#define MAYBE_testSingleFocusedTabUpdatesOnTabEvents \
  DISABLED_testSingleFocusedTabUpdatesOnTabEvents
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       MAYBE_testSingleFocusedTabUpdatesOnTabEvents) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  // Step 2: Navigate the active tab.
  auto* first_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*first_tab, GetTestUrl("page2.html"));
  ContinueJsTest();

  // Step 3: Create and activate a second tab.
  auto* second_tab = CreateAndActivateTab(GetTestUrl("page.html"));
  GetOnlyGlicInstance()->GetSharingManager()->PinTabs(
      {second_tab->GetHandle()});
  ContinueJsTest();
}
IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetZoomLevel) {
  // Confirm that the observer is notified through getZoomLevel of the initial
  // state, i.e. zoom level of 1.0.
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest();

  // Zoom in and confirm that the observer is notified of the new state, i.e.
  // zoom level of 1.1.
  instance->host().Zoom(mojom::ZoomAction::kZoomIn, ZoomSource::kHotkey);
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPanelStateAttached) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testGetPanelStateAttachedHidden \
  DISABLED_testGetPanelStateAttachedHidden
#else
#define MAYBE_testGetPanelStateAttachedHidden testGetPanelStateAttachedHidden
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testGetPanelStateAttachedHidden) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  // Save first tab.
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();

  ExecuteJsTest();

  // Open and select a second tab. This should result in panel state hidden.
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test.html"));
  ContinueJsTest();
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->host().web_client_contents()->GetVisibility(); },
      content::Visibility::HIDDEN));

  // Open the first tab again, it should send the attached state.
  ActivateTab(first_tab);
#if BUILDFLAG(IS_ANDROID)
  // On Android, activating a tab puts Glic in peeked state. We need to
  // explicitly show/expand it to make it attached.
  ASSERT_OK(OpenGlicForActiveTab());
#endif
  ContinueJsTest();
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->host().web_client_contents()->GetVisibility(); },
      content::Visibility::VISIBLE));
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testCanAttachPanelSidePanel DISABLED_testCanAttachPanelSidePanel
#else
#define MAYBE_testCanAttachPanelSidePanel testCanAttachPanelSidePanel
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testCanAttachPanelSidePanel) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testCanAttachPanelDetached DISABLED_testCanAttachPanelDetached
#else
#define MAYBE_testCanAttachPanelDetached testCanAttachPanelDetached
#endif
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, MAYBE_testCanAttachPanelDetached) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testDetachPanel DISABLED_testDetachPanel
#else
#define MAYBE_testDetachPanel testDetachPanel
#endif
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, MAYBE_testDetachPanel) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testMultiplePanelsAttachedAndDetached \
  DISABLED_testMultiplePanelsAttachedAndDetached
#else
#define MAYBE_testMultiplePanelsAttachedAndDetached \
  testMultiplePanelsAttachedAndDetached
#endif
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest,
                       MAYBE_testMultiplePanelsAttachedAndDetached) {
  // Save first tab (already active and navigated in SetUpOnMainThread).
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();

  // Create a second tab.
  tabs::TabInterface* second_tab = CreateAndActivateTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test.html"));

  // Go back to the first tab.
  ActivateTab(first_tab);

  // Open Glic for the first tab.
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* tab0_instance = GetInstanceForTab(first_tab);
  ASSERT_TRUE(tab0_instance);

  // Execute test on the first tab instance.
  ExecuteJsTest({.params = base::Value("first"), .instance = tab0_instance});

  // Select the second tab and open glic.
  ActivateTab(second_tab);
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* tab1_instance = GetInstanceForTab(second_tab);
  ASSERT_TRUE(tab1_instance);

  // Execute test on the second instance.
  ExecuteJsTest({.params = base::Value("second"), .instance = tab1_instance});

  // Continue on the first tab.
  ContinueJsTest({.instance = tab0_instance});
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testThereCanOnlyBeOneFloaty DISABLED_testThereCanOnlyBeOneFloaty
#else
#define MAYBE_testThereCanOnlyBeOneFloaty testThereCanOnlyBeOneFloaty
#endif
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, MAYBE_testThereCanOnlyBeOneFloaty) {
  // Save first tab (already active and navigated in SetUpOnMainThread).
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();

  // Create a second tab.
  tabs::TabInterface* second_tab = CreateAndActivateTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test.html"));

  // Go back to the first tab.
  ActivateTab(first_tab);

  // Open Glic for the first tab.
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* tab0_instance = GetInstanceForTab(first_tab);
  ASSERT_TRUE(tab0_instance);

  // Execute test on the first tab instance.
  ExecuteJsTest({.params = base::Value("first"), .instance = tab0_instance});
  // Verify that the first tab instance is detached before opening the second
  // tab.
  ASSERT_EQ(mojom::PanelStateKind::kDetached,
            tab0_instance->GetPanelState()->kind);

  // Select the second tab, open Floaty, and execute the test on the second
  // instance.
  ActivateTab(second_tab);
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* tab1_instance = GetInstanceForTab(second_tab);
  ASSERT_TRUE(tab1_instance);
  ExecuteJsTest({.params = base::Value("second"), .instance = tab1_instance});

  // Continue on the first tab. Verify there's only one Floaty.
  ContinueJsTest({.instance = tab0_instance});

  ASSERT_EQ(mojom::PanelStateKind::kDetached,
            tab1_instance->GetPanelState()->kind);
  ASSERT_EQ(mojom::PanelStateKind::kHidden,
            tab0_instance->GetPanelState()->kind);
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testSwitchConversationWithEmptyId \
  DISABLED_testSwitchConversationWithEmptyId
#else
#define MAYBE_testSwitchConversationWithEmptyId \
  testSwitchConversationWithEmptyId
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testSwitchConversationWithEmptyId) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value("initiateSwitch")});

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.Interaction.SwitchConversationTarget",
               GlicSwitchConversationTarget::kStartNewConversation) == 1 &&
           coordinator().GetInstances().size() == 1u;
  }));

  // Verify that the active instance now has no conversation ID (std::nullopt)
  // because it switched to a new conversation with an empty ID.
  ASSERT_FALSE(GetOnlyGlicInstance()->conversation_id());

  // Verify that GetConversationInfo() returns the info for the new
  // conversation.
  mojom::ConversationInfoPtr retrieved_info =
      GetOnlyGlicInstance()->GetConversationInfo();
  EXPECT_EQ("", retrieved_info->conversation_id);
  EXPECT_EQ("Empty Switched Title", retrieved_info->conversation_title);
  EXPECT_EQ("test_client_data_from_ts", retrieved_info->client_data);

  // Verify that client data was received by the new client.
  ExecuteJsTest({.params = base::Value("verifyNewInstance")});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testSwitchConversationToOldConversationInPlace) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_OK(WaitForInstanceActive());
  ExecuteJsTest();
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Interaction.SwitchConversationTarget",
      GlicSwitchConversationTarget::kSwitchedToNewInstance, 1));
  EXPECT_EQ("A", GetOnlyGlicInstance()->conversation_id().value_or(""));
  EXPECT_EQ("Title A", GetOnlyGlicInstance()->conversation_title());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testSwitchConversationToNewConversationInPlace) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_OK(WaitForInstanceActive());
  ExecuteJsTest();
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Interaction.SwitchConversationTarget",
      GlicSwitchConversationTarget::kStartNewConversation, 1));
  EXPECT_EQ("", GetOnlyGlicInstance()->conversation_id().value_or(""));
  EXPECT_EQ("", GetOnlyGlicInstance()->conversation_title());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testSwitchConversationToOldConversationNewInstance) {
  glic::GlicHistogramTester histogram_tester;
  auto* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* initial_instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForInstanceActive());
  ExecuteJsTest();
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Interaction.SwitchConversationTarget",
      GlicSwitchConversationTarget::kSwitchedToNewInstance, 1));
  EXPECT_EQ("initial_id", initial_instance->conversation_id().value_or(""));
  EXPECT_EQ("Initial Title", initial_instance->conversation_title());

  auto initial_id = initial_instance->id();
  ContinueJsTest(
      {.expect_guest_frame_destroyed = true, .instance = initial_instance});
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Interaction.SwitchConversationTarget",
      GlicSwitchConversationTarget::kSwitchedToNewInstance, 2));
  ASSERT_OK_AND_ASSIGN(auto* new_instance,
                       WaitForInstanceWithConversationId(active_tab, "A"));
  EXPECT_NE(new_instance->id(), initial_id);
  EXPECT_EQ("Title A", new_instance->conversation_title());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testSwitchConversationToNewConversationNewInstance) {
  glic::GlicHistogramTester histogram_tester;
  auto* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* initial_instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForInstanceActive());
  ExecuteJsTest();
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Interaction.SwitchConversationTarget",
      GlicSwitchConversationTarget::kSwitchedToNewInstance, 1));
  EXPECT_EQ("initial_id", initial_instance->conversation_id().value_or(""));
  EXPECT_EQ("Initial Title", initial_instance->conversation_title());

  auto initial_id = initial_instance->id();
  ContinueJsTest(
      {.expect_guest_frame_destroyed = true, .instance = initial_instance});
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Interaction.SwitchConversationTarget",
      GlicSwitchConversationTarget::kStartNewConversation, 1));
  ASSERT_OK_AND_ASSIGN(auto* new_instance,
                       WaitForInstanceWithConversationId(active_tab, ""));
  EXPECT_NE(new_instance->id(), initial_id);
  EXPECT_EQ("", new_instance->conversation_title());
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testTabSwitchDoesNotLogActivationMetric \
  DISABLED_testTabSwitchDoesNotLogActivationMetric
#else
#define MAYBE_testTabSwitchDoesNotLogActivationMetric \
  testTabSwitchDoesNotLogActivationMetric
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       MAYBE_testTabSwitchDoesNotLogActivationMetric) {
  glic::GlicHistogramTester histogram_tester;
  // Save first tab (already active and navigated in SetUpOnMainThread).
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();

  // Open Glic for the first tab.
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* tab0_instance = GetInstanceForTab(first_tab);
  ASSERT_TRUE(tab0_instance);

  ExecuteJsTest({.params = base::Value("first"), .instance = tab0_instance});

  // Open a second tab and navigate it.
  tabs::TabInterface* second_tab =
      CreateAndActivateTab(GetTestUrl("page.html"));

  // Open Glic for the second tab.
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* tab1_instance = GetInstanceForTab(second_tab);
  ASSERT_TRUE(tab1_instance);

  ExecuteJsTest({.params = base::Value("second"), .instance = tab1_instance});

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return coordinator().GetInstances().size() == 1u; }));
  ASSERT_EQ("A", GetOnlyGlicInstance()->conversation_id());

  // Switch back to the first tab.
  ActivateTab(first_tab);

  // The original switch to tab 2 deactivated the first instance so this is
  // expected to log once when we reactivate the first instance in tab 2.
  histogram_tester.ExpectTotalCount("Glic.Instance.TimeSinceLastActive", 1);

  // Switch back to the second tab.
  ActivateTab(second_tab);

  // active instance switching to the same instance in a new tab DOES NOT log
  // the TimeSinceLastActive metric.
  histogram_tester.ExpectTotalCount("Glic.Instance.TimeSinceLastActive", 1);

  ContinueJsTest({.instance = GetOnlyGlicInstance()});
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testDetachDoesNotLogActivationMetric \
  DISABLED_testDetachDoesNotLogActivationMetric
#else
#define MAYBE_testDetachDoesNotLogActivationMetric \
  testDetachDoesNotLogActivationMetric
#endif
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest,
                       MAYBE_testDetachDoesNotLogActivationMetric) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value("registerAndDetach")});

  // Verify conversation ID.
  ASSERT_EQ("A", GetOnlyGlicInstance()->conversation_id());

  // Verify no spurious activation metric.
  histogram_tester.ExpectTotalCount("Glic.Instance.TimeSinceLastActive", 0);
}

#if defined(NOT_VETTED_ON_ANDROID)
#define MAYBE_testDetachPanelNoFloatyOrLiveMode \
  DISABLED_testDetachPanelNoFloatyOrLiveMode
#else
#define MAYBE_testDetachPanelNoFloatyOrLiveMode \
  testDetachPanelNoFloatyOrLiveMode
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTestNoFloatyOrLiveMode,
                       MAYBE_testDetachPanelNoFloatyOrLiveMode) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

class GlicApiTestWithWebActuationSettingEnabled : public GlicApiTest {
 public:
  GlicApiTestWithWebActuationSettingEnabled() {
    feature_list_.InitWithFeatures({features::kGlicWebActuationSetting}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithWebActuationSettingEnabled,
                       testGetWebActuationSetting) {
  service()->enabling().SetUserEnabledActuationOnWeb(false);
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  service()->enabling().SetUserEnabledActuationOnWeb(true);
  ContinueJsTest();
}

class GlicApiTestWithWebActuationSettingDisabled : public GlicApiTest {
 public:
  GlicApiTestWithWebActuationSettingDisabled() {
    feature_list_.InitWithFeatures({}, {features::kGlicWebActuationSetting});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithWebActuationSettingDisabled,
                       testWebActuationSettingIsUndefinedWhenFeatureDisabled) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

class GlicApiTestWithProcessCounterAbuseVerdictDisabled : public GlicApiTest {
 public:
  GlicApiTestWithProcessCounterAbuseVerdictDisabled() {
    feature_list_.InitAndDisableFeature(
        features::kGlicProcessCounterAbuseVerdict);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(
    GlicApiTestWithProcessCounterAbuseVerdictDisabled,
    testProcessCounterAbuseVerdictIsUndefinedWhenFeatureDisabled) {
  ASSERT_OK(OpenGlicForActiveTab());
}

class GlicApiTestWithMqlsIdGetterDisabled : public GlicApiTest {
 public:
  GlicApiTestWithMqlsIdGetterDisabled() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {},
        /*disabled_features=*/
        {mojom::features::kGlicAppendModelQualityClientId});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithMqlsIdGetterDisabled,
                       testGetModelQualityClientIdFeatureDisabled) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

class GlicApiTestWithMqlsIdGetterEnabled : public GlicApiTest {
 public:
  GlicApiTestWithMqlsIdGetterEnabled() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {mojom::features::kGlicAppendModelQualityClientId},
        /*disabled_features=*/
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithMqlsIdGetterEnabled,
                       testGetModelQualityClientIdFeatureEnabled) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

class GlicApiTestWithCachedUserProfile : public GlicApiTest {
 public:
  GlicApiTestWithCachedUserProfile() {
    feature_list_.InitAndEnableFeature(
        features::kGlicEnableCachedGetUserProfileInfo);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithCachedUserProfile,
                       testGetUserProfileInfoCached) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

class GlicApiTestRuntimeFeatureOff : public GlicApiTest {
 public:
  GlicApiTestRuntimeFeatureOff() {
    with_feature_off_.InitAndDisableFeature(
        mojom::features::kGlicAppendModelQualityClientId);
  }

 private:
  base::test::ScopedFeatureList with_feature_off_;
};

// This tests what happens when a mojom RuntimeFeature method is called by
// the host.
// DONT DELETE THIS TEST when the method being called here is removed,
// but instead update this test to call any other RuntimeFeature-protected
// method.
IN_PROC_BROWSER_TEST_P(GlicApiTestRuntimeFeatureOff,
                       testErrorShownOnMojoPipeError) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest(
      {.params = base::Value(base::DictValue().Set("triggerError", true))});

  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kError));

  auto* web_contents = instance->host().active_web_contents();
  ASSERT_TRUE(web_contents);

  // Verify the reload button works.
  content::ExecuteScriptAsync(web_contents,
                              "document.querySelector('#reload').click();");

  ASSERT_OK(WaitUntilGuestIsShowing());
  ExecuteJsTest(
      {.params = base::Value(base::DictValue().Set("triggerError", false))});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetUserProfileInfoDoesNotDeferWhenInactive) {
  ASSERT_OK(OpenGlicForActiveTab());
  PreventDeletionOnClose();
  ExecuteJsTest();
}
IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetTabById) {
  ASSERT_OK(OpenGlicForActiveTab());
  tabs::TabInterface* new_tab = CreateBackgroundTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  auto tab_id = new_tab->GetHandle();
  ExecuteJsTest(
      {.params = base::Value(base::NumberToString(tab_id.raw_value()))});

  // Navigate the tab.
  GURL::Replacements replacements;
  replacements.SetQueryStr("q=hi");
  ASSERT_TRUE(content::NavigateToURL(new_tab->GetContents(),
                                     embedded_test_server()
                                         ->GetURL("/browser_tests/test.html")
                                         .ReplaceComponents(replacements)));
  ContinueJsTest();

  // Close the tab.
  GetTabListInterface()->CloseTab(new_tab->GetHandle());
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetTabByIdWithDiscard) {
  ASSERT_OK(OpenGlicForActiveTab());
  tabs::TabInterface* new_tab = CreateBackgroundTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  auto tab_id = new_tab->GetHandle();
  ExecuteJsTest(
      {.params = base::Value(base::NumberToString(tab_id.raw_value()))});

  // Discard the tab.
  content::WebContents* new_contents_ptr =
      GetTabListInterface()->DiscardTab(new_tab->GetHandle());
  ASSERT_TRUE(new_contents_ptr);

  // Navigate the new contents.
  GURL::Replacements replacements;
  replacements.SetQueryStr("q=hi");
  ASSERT_TRUE(content::NavigateToURL(new_contents_ptr,
                                     embedded_test_server()
                                         ->GetURL("/browser_tests/test.html")
                                         .ReplaceComponents(replacements)));
  ContinueJsTest();

  // Close the tab.
  GetTabListInterface()->CloseTab(new_tab->GetHandle());
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testPinTabs) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testOpenPinnedTabPicker) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testPinTabsFailsWhenDoesNotExist) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testPinTabsStatePersistWhenClientRestarts) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  GlicClientConnectionObserver connection_observer(instance);
  // Open second tab in background.
  tabs::TabInterface* second_tab = CreateBackgroundTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  const int tab_id = second_tab->GetHandle().raw_value();

  ExecuteJsTest(
      {.params = base::Value(base::DictValue()
                                 .Set("tabId", base::NumberToString(tab_id))
                                 .Set("isFirstRun", true))});

  instance->host().Reload();
  ASSERT_OK(connection_observer.WaitForDisconnected());

  ExecuteJsTest(
      {.params = base::Value(base::DictValue().Set("isFirstRun", false))});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testPinTabsStatePersistWhenClosePanelAndReopen) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  PreventDeletionOnClose(instance);
  // Open second tab in background.
  tabs::TabInterface* second_tab = CreateBackgroundTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  const int tab_id = second_tab->GetHandle().raw_value();

  ExecuteJsTest({.params = base::Value(base::DictValue().Set(
                     "tabId", base::NumberToString(tab_id)))});

  // Glic UI was closed by JS, wait for it.
  ASSERT_OK(WaitForGlicClose());

  // Re-open Glic.
  ASSERT_OK(OpenGlicForActiveTab());

  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testUnpinTabsFailsWhenNotPinned) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  // Open second tab in background.
  tabs::TabInterface* second_tab = CreateBackgroundTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  instance->GetSharingManager()->PinTabs({second_tab->GetHandle()});
  const int tab_id = second_tab->GetHandle().raw_value();

  ExecuteJsTest({.params = base::Value(base::DictValue().Set(
                     "tabId", base::NumberToString(tab_id)))});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testUnpinAllTabs) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  // Open second tab in background.
  tabs::TabInterface* second_tab = CreateBackgroundTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  instance->GetSharingManager()->PinTabs({second_tab->GetHandle()});

  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testUnpinTabsThatNavigateInBackground) {
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  const int first_tab_id = first_tab->GetHandle().raw_value();

  // Navigate first_tab to a.com to set up the starting origin.
  NavigateTab(*first_tab,
              embedded_test_server()->GetURL("a.com", "/test_data/page.html"));

  // Open second tab and activate it.
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));

  // Open Glic on the active tab (second_tab).
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  PreventDeletionOnClose(instance);

  // Run the JS test, passing first_tab_id.
  ExecuteJsTest({.params = base::Value(base::DictValue().Set(
                     "tabId", base::NumberToString(first_tab_id)))});

  // Navigate first_tab (background) to b.com.
  // Glic window is open, so it should stay pinned.
  NavigateTab(*first_tab, embedded_test_server()->GetURL(
                              "b.com", "/browser_tests/test.html"));

  // Continue to close panel.
  ContinueJsTest();

  // Glic UI was closed by JS, wait for it to be fully closed.
  ASSERT_OK(WaitForGlicClose());

  // Navigate first_tab (background) to a.com.
  // Glic window is closed, so it should be unpinned.
  NavigateTab(*first_tab,
              embedded_test_server()->GetURL("a.com", "/title1.html"));

  // Continue to check results.
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextDisabled,
                       testGetContextFromTabIgnorePermissionWhenPinned) {
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();
  histogram_tester.ExpectBucketCount(
      "Glic.Api.GetContextFromTab.Error.Text",
      GlicGetContextFromTabError::kPermissionDeniedContextPermissionNotEnabled,
      1);
  histogram_tester.ExpectTotalCount("Glic.Api.GetContextFromTab.Error.Text", 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextDisabled,
                       testGetContextFromTabFailDifferentlyBasedOnPermission) {
  // For unfocused unpinned tabs, getTabContext calls fail with different error
  // messages based on context sharing permission state.
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  const int first_tab_id = first_tab->GetHandle().raw_value();

  // Create second tab and activate it, so first_tab goes to background.
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));

  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;

  ExecuteJsTest({.params = base::Value(base::DictValue().Set(
                     "tabId", base::NumberToString(first_tab_id)))});

  // Two different permission errors should have been reported.
  histogram_tester.ExpectBucketCount(
      "Glic.Api.GetContextFromTab.Error.Text",
      GlicGetContextFromTabError::kPermissionDeniedContextPermissionNotEnabled,
      1);
  histogram_tester.ExpectBucketCount(
      "Glic.Api.GetContextFromTab.Error.Text",
      GlicGetContextFromTabError::kPermissionDenied, 1);
  histogram_tester.ExpectTotalCount("Glic.Api.GetContextFromTab.Error.Text", 2);
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithDefaultTabContextDisabled,
                       testGetContextFromTabFailsIfNotPinned) {
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  const int first_tab_id = first_tab->GetHandle().raw_value();

  // Create second tab and activate it, so first_tab goes to background.
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));

  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;

  ExecuteJsTest({.params = base::Value(base::DictValue().Set(
                     "tabId", base::NumberToString(first_tab_id)))});

  // Should have one error logged for tab context permission not granted.
  histogram_tester.ExpectBucketCount(
      "Glic.Api.GetContextFromTab.Error.Text",
      GlicGetContextFromTabError::kPermissionDeniedContextPermissionNotEnabled,
      1);
  histogram_tester.ExpectTotalCount("Glic.Api.GetContextFromTab.Error.Text", 1);
}

// Glic floaty/detached and live (Audio) modes are not supported on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyWithDefaultTabContextDisabledTest,
                       testGetContextFromFocusedTabWithoutPermission) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndDetach());
  // Wait for the panel opening handshake to complete. Otherwise, the delayed
  // startup mode (TEXT) response from the guest can race with and overwrite
  // the test's runtime mode switch (AUDIO), causing metrics flakiness.
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Api.GetContextFromFocusedTab.Error.Audio",
      GlicGetContextFromTabError::kPermissionDeniedContextPermissionNotEnabled,
      1));
  histogram_tester.ExpectTotalCount(
      "Glic.Api.GetContextFromFocusedTab.Error.Audio", 1);
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetContextFromTabFailsIfDoesNotExist) {
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();
  histogram_tester.ExpectBucketCount("Glic.Api.GetContextFromTab.Error.Text",
                                     GlicGetContextFromTabError::kTabNotFound,
                                     1);
  histogram_tester.ExpectTotalCount("Glic.Api.GetContextFromTab.Error.Text", 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetContextFromPinnedTabWithoutPermission) {
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();
  EXPECT_THAT(histogram_tester.GetAllSamplesForPrefix(
                  "Glic.Api.GetContextFromTab.Error"),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_P(GlicApiActorTest,
                       testGetContextForActorFromTabWithoutPermission) {
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  // No context error should have been recorded.
  EXPECT_THAT(histogram_tester.GetAllSamplesForPrefix(
                  "Glic.Api.GetContextForActorFromTab.Error"),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_P(GlicApiActorTest,
                       testGetContextForActorFromTabWithRestrictedUrl) {
  // Navigate to an un-focusable internal page.
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0, GURL(chrome::kChromeUIVersionURL));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  // Checks that the correct error was reported.
  histogram_tester.ExpectBucketCount(
      "Glic.Api.GetContextForActorFromTab.Error.Text",
      GlicGetContextFromTabError::kPermissionDenied, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Api.GetContextForActorFromTab.Error.Text", 1);
}

// Note: PDF support is a necessary precondition for these tests.
#if BUILDFLAG(ENABLE_PDF)
class GlicApiPdfTest : public GlicApiTest {
 public:
  GlicApiPdfTest() {
    feature_list_.InitWithFeatureState(
        page_content_annotations::kGlicEmbeddedPdfBytesExtraction,
        GetParam().enable_embedded_pdf_bytes_extraction);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiPdfTest,
                       testGetContextFromFocusedTabWithTopLevelPdf) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0, embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(tab0->GetContents()));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  // No context error should have been recorded.
  EXPECT_THAT(histogram_tester.GetAllSamplesForPrefix(
                  "Glic.Api.GetContextFromFocusedTab.Error"),
              testing::IsEmpty());

  // Top-level PDF always extracts PDF contents. The histogram records a sample
  // that this is a top-level document PDF, and the `PageContextFetcher` finds
  // the PDF.
  histogram_tester.ExpectUniqueSample(
      page_content_annotations::kPdfContentsRequestedHistogram,
      page_content_annotations::PdfRequestStates::kPdfMainDoc_PdfFound, 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiPdfTest,
                       testGetContextFromFocusedTabWithEmbeddedPdf) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0, embedded_test_server()->GetURL("/iframe.html"));

  const GURL pdf_url = embedded_test_server()->GetURL("b.com", "/pdf/test.pdf");
  // Embeds a cross-origin PDF. This is for verifying the result PDF document
  // origin is actually the origin of the embedded PDF, instead of the top-level
  // page origin.
  ASSERT_TRUE(content::NavigateIframeToURL(tab0->GetContents(),
                                           /*iframe_id=*/"test", pdf_url));

  content::RenderFrameHost* pdf_frame =
      content::ChildFrameAt(tab0->GetContents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(pdf_frame);
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(pdf_frame));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest(
      {.params = base::Value(base::DictValue().Set(
           "expectedPdfOrigin", url::Origin::Create(pdf_url).Serialize()))});

  // No context error should have been recorded.
  EXPECT_THAT(histogram_tester.GetAllSamplesForPrefix(
                  "Glic.Api.GetContextFromFocusedTab.Error"),
              testing::IsEmpty());

  if (GetParam().enable_embedded_pdf_bytes_extraction) {
    // When feature is enabled, `PageContextFetcher` searches and extracts
    // embedded PDF in the page.
    histogram_tester.ExpectUniqueSample(
        page_content_annotations::kPdfContentsRequestedHistogram,
        page_content_annotations::PdfRequestStates::kNonPdfMainDoc_PdfFound, 1);
  } else {
    // When feature is disabled, the page context request should not request PDF
    // data. There is no sample in the histogram.
    histogram_tester.ExpectTotalCount(
        page_content_annotations::kPdfContentsRequestedHistogram, 0);
  }
}

// Test that if Glic API requests tab context with `pdfData` being true while
// the page is not a top-level PDF and the embedded PDF extraction support
// feature is disabled, PageContextFetcher should not extract embedded PDF. This
// scenario should not happen as the Glic API should only request embedded PDF
// data if the host has the capability. However, PageContextFetcher should
// handle this, if somehow it happens, gracefully.
IN_PROC_BROWSER_TEST_P(
    GlicApiPdfTest,
    testGetContextFromFocusedTabWithEmbeddedPdfFeatureDisabled) {
  if (GetParam().enable_embedded_pdf_bytes_extraction) {
    // This test is only meaningful when feature is disabled.
    return;
  }
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0, embedded_test_server()->GetURL("/iframe.html"));

  const GURL pdf_url = embedded_test_server()->GetURL("b.com", "/pdf/test.pdf");
  ASSERT_TRUE(content::NavigateIframeToURL(tab0->GetContents(),
                                           /*iframe_id=*/"test", pdf_url));

  content::RenderFrameHost* pdf_frame =
      content::ChildFrameAt(tab0->GetContents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(pdf_frame);
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(pdf_frame));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest(
      {.params = base::Value(base::DictValue().Set(
           "expectedPdfOrigin", url::Origin::Create(pdf_url).Serialize()))});

  // No context error should have been recorded.
  EXPECT_THAT(histogram_tester.GetAllSamplesForPrefix(
                  "Glic.Api.GetContextFromFocusedTab.Error"),
              testing::IsEmpty());

  // The Glic API requests PDF data. However, the host does not have embedded
  // PDF extraction capability. There is no extraction taken place. The
  // histogram records a sample that PageContextFetcher finds no PDF.
  histogram_tester.ExpectUniqueSample(
      page_content_annotations::kPdfContentsRequestedHistogram,
      page_content_annotations::PdfRequestStates::kNonPdfMainDoc_PdfNotFound,
      1);
}

IN_PROC_BROWSER_TEST_P(GlicApiPdfTest, testGetContextFromFocusedTabWithoutPdf) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);

  // This page does not have any PDF.
  NavigateTab(*tab0, embedded_test_server()->GetURL("/iframe.html"));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  // No context error should have been recorded.
  EXPECT_THAT(histogram_tester.GetAllSamplesForPrefix(
                  "Glic.Api.GetContextFromFocusedTab.Error"),
              testing::IsEmpty());

  if (GetParam().enable_embedded_pdf_bytes_extraction) {
    // When feature is enabled, `PageContextFetcher` searches for an embedded
    // PDF on the page and finds none.
    histogram_tester.ExpectUniqueSample(
        page_content_annotations::kPdfContentsRequestedHistogram,
        page_content_annotations::PdfRequestStates::kNonPdfMainDoc_PdfNotFound,
        1);
  } else {
    // When feature is disabled, the page context request should not request PDF
    // data. There is no sample in the histogram.
    histogram_tester.ExpectTotalCount(
        page_content_annotations::kPdfContentsRequestedHistogram, 0);
  }
}
#endif  // BUILDFLAG(ENABLE_PDF)

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetContextFromFocusedTabWithUnFocusablePage) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0, GURL(chrome::kChromeUIVersionURL));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  // Checks that the correct error was reported.
  histogram_tester.ExpectBucketCount(
      "Glic.Api.GetContextFromFocusedTab.Error.Text",
      GlicGetContextFromTabError::kPermissionDenied, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Api.GetContextFromFocusedTab.Error.Text", 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetContextFromFocusedTabWithNoRequestedData) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0,
              embedded_test_server()->GetURL("/glic/browser_tests/test.html"));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  // No error should be logged to the text histogram.
  histogram_tester.ExpectTotalCount(
      "Glic.Api.GetContextFromFocusedTab.Error.Text", 0);
}

// crbug.com/584779460: GEiC dogfooders reported that page context wasn't
// shared while a modal dialog was open. A `showModal()` dialog makes the
// rest of the page inert, which must not drop the background content from
// the tab context.
IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetContextFromFocusedTabWithModalDialog) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  NavigateTab(*tab, embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(content::ExecJs(tab->GetContents(), R"js(
    document.body.innerHTML =
        '<p>Background report text</p>' +
        '<dialog id="modal"><p>Modal dialog text</p></dialog>';
    document.getElementById('modal').showModal();
  )js"));
  ASSERT_EQ(true, content::EvalJs(tab->GetContents(),
                                  "document.getElementById('modal').open"));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  // The dialog is still open after extraction.
  EXPECT_EQ(true, content::EvalJs(tab->GetContents(),
                                  "document.getElementById('modal').open"));
}

// crbug.com/584346705: GEiC failed to answer from a spreadsheet in the focused
// tab. Checks that table cell values are extracted from the tab context.
IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetContextFromFocusedTabWithTable) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  NavigateTab(*tab, embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(content::ExecJs(tab->GetContents(), R"js(
    document.body.innerHTML =
        '<table>' +
        '<tr><th>Region</th><th>Target</th><th>Actual</th></tr>' +
        '<tr><td>Europe</td><td>1250.5</td><td>1078.25</td></tr>' +
        '<tr><td>Latin America</td><td>640.75</td><td>525.4</td></tr>' +
        '</table>';
  )js"));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testPinTabsFailsWhenIncognitoWindow) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());

  // Open a new incognito window.
  BrowserWindowInterface* incognito =
      PlatformBrowserTest::CreateIncognitoBrowser();
  tabs::TabInterface* incognito_tab =
      TabListInterface::From(incognito)->OpenTab(
          embedded_test_server()->GetURL("/browser_tests/test.html"), 1,
          /*foreground=*/true);
  ASSERT_TRUE(incognito_tab);
  auto incognito_tab_id = incognito_tab->GetHandle().raw_value();

  ExecuteJsTest(
      {.params = base::Value(base::DictValue().Set(
           "incognitoTabId", base::NumberToString(incognito_tab_id)))});
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
class GlicApiTestWithFileUploadPolicyEnabled : public GlicApiTest {
 public:
  GlicApiTestWithFileUploadPolicyEnabled() {
    feature_list_.InitWithFeatures({features::kGlicDragAndDropFileUpload,
                                    features::kGlicWebDragAndDropFileUpload},
                                   {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithFileUploadPolicyEnabled,
                       testGetFileUploadAllowedCapability) {
  // Set default state to allowed
  GetProfile()->GetPrefs()->SetInteger(
      glic::prefs::kGlicFileUploadAllowed,
      std::to_underlying(glic::prefs::GlicFileUploadPolicyState::kEnabled));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  // Change pref to disabled
  GetProfile()->GetPrefs()->SetInteger(
      glic::prefs::kGlicFileUploadAllowed,
      std::to_underlying(glic::prefs::GlicFileUploadPolicyState::kDisabled));
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest,
                       testGetFocusedTabStateV2BrowserClosed) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ExecuteJsTest();
  CloseMainBrowserWithIncognitoKeepAlive();
  ContinueJsTest();
}

// TODO(b/545187457): Figure out if this test really needs detached mode.
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testUnpinTabsWhileClosing) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ExecuteJsTest();
}

// TODO(b/545187457): Figure out if this test really needs detached mode.
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testPinTabsWithTwoTabs) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ExecuteJsTest();

  // Step 2: Open a second tab in foreground.
  tabs::TabInterface* second_tab = CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ContinueJsTest();

  // Step 3: Close the second tab.
  GetTabListInterface()->CloseTab(second_tab->GetHandle());
  ContinueJsTest();
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTestWithWebContentsWarming,
                       testWebClientReadyOnPreload) {
  auto container =
      coordinator().GetWebContentsWarmingPoolForTesting().TakeContainer();
  ASSERT_TRUE(container);

  auto* contents_manager =
      static_cast<GlicWebContentsManagerImpl*>(container.get());
  ASSERT_TRUE(contents_manager->guest_contents());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return contents_manager->guest_contents_manager()
        .has_pending_web_client_receiver_for_testing();
  }));
  ASSERT_TRUE(content::WaitForLoadStop(contents_manager->guest_contents()));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testCreateTabSimple) {
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);

  ExecuteJsTest();
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 2);

  // The new tab should be active.
  EXPECT_EQ(GetTabListInterface()->GetActiveIndex(), 1);
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  ASSERT_THAT(active_tab->GetContents()->GetURL().spec(),
              testing::EndsWith("#simple"));
}

// TODO(harringtond): Fix and re-enable on Android.
// Redundant tab deactivation and reactivation during test tab setup forces
// Glic to kPeeked/inactive state on Android, which disables Glic API's
// foreground requests (background request gating intercepts and returns empty
// response). Also, tab group inheritance is not supported by default on
// Android.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
#define MAYBE_testActivateTabWithUrl DISABLED_testActivateTabWithUrl
#else
#define MAYBE_testActivateTabWithUrl testActivateTabWithUrl
#endif

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_testCreateTab DISABLED_testCreateTab
#define MAYBE_testCreateTabInBackground DISABLED_testCreateTabInBackground
#else
#define MAYBE_testCreateTab testCreateTab
#define MAYBE_testCreateTabInBackground testCreateTabInBackground
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testActivateTabWithUrl) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testActivateTabWithUrlAcrossWindows) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  BrowserWindowInterface* second_browser =
      PlatformBrowserTest::CreateBrowser(GetProfile());
  ASSERT_TRUE(second_browser);
  second_browser->GetWindow()->Activate();

  ContinueJsTest();
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testCreateTab) {
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);

  // Add a tab after the active tab to ensure we're not just appending.
  tabs::TabInterface* second_tab =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  ASSERT_TRUE(second_tab);

  tabs::TabInterface* first_tab = GetTabListInterface()->GetTab(0);
  ASSERT_TRUE(first_tab);
  GetTabListInterface()->ActivateTab(first_tab->GetHandle());

  std::optional<tab_groups::TabGroupId> group_id =
      GetTabListInterface()->CreateTabGroup({first_tab->GetHandle()});
  ASSERT_TRUE(group_id.has_value());

  ExecuteJsTest();
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 3);

  // The new tab should be at index 1 (next to the active tab).
  EXPECT_EQ(GetTabListInterface()->GetActiveIndex(), 1);

  // The new tab should inherit the tab group.
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  EXPECT_EQ(active_tab->GetGroup(), group_id);
}

class GlicApiCreateTabThenClosePanelTest : public GlicApiTest {
 protected:
  // Returns whether a Glic instance's UI is showing for `tab`.
  bool IsGlicShowingForTab(tabs::TabInterface* tab) {
    GlicInstanceImpl* instance = GetInstanceForTab(tab);
    return instance && instance->IsShowing();
  }

  // Runs `ExecuteJsTest()` (which calls `createTab()` then `closePanel()`) and
  // verifies the newly opened handoff tab has no panel showing while the
  // original tab reaches `expected_original_tab_state`.
  void RunCreateTabThenClosePanel(
      GlicSidePanelCoordinator::State expected_original_tab_state) {
    tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
    ASSERT_TRUE(original_tab);
    ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
    InstanceId instance_id = instance->id();
    ExecuteJsTest();

    tabs::TabInterface* new_tab = GetTabListInterface()->GetActiveTab();
    ASSERT_TRUE(new_tab);
    ASSERT_NE(new_tab, original_tab);
    if (GlicInstanceImpl* current = GetInstanceById(instance_id)) {
      ASSERT_OK(WaitForGlicClose(current));
    }
    ASSERT_OK(WaitForSidePanelState(new_tab,
                                    GlicSidePanelCoordinator::State::kClosed));
    EXPECT_FALSE(IsGlicShowingForTab(new_tab));

    ActivateTab(original_tab);
    ASSERT_OK(WaitForSidePanelState(original_tab, expected_original_tab_state));
    if (expected_original_tab_state ==
        GlicSidePanelCoordinator::State::kShown) {
      ASSERT_OK(WaitForGlicOpen(original_tab));
      EXPECT_TRUE(IsGlicShowingForTab(original_tab));
    } else {
      EXPECT_FALSE(IsGlicShowingForTab(original_tab));
    }
  }
};

class GlicApiCreateTabThenClosePanelWithDaisyChainTest
    : public GlicApiCreateTabThenClosePanelTest {
 public:
  GlicApiCreateTabThenClosePanelWithDaisyChainTest() {
    daisy_chain_features_.InitAndEnableFeature(
        features::kGlicDaisyChainNewTabs);
  }

  void SetUpOnMainThread() override {
    SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
    GlicApiCreateTabThenClosePanelTest::SetUpOnMainThread();
    GetProfile()->GetPrefs()->SetBoolean(
        prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, true);
  }

 private:
  base::test::ScopedFeatureList daisy_chain_features_;
};

// Handing off from the side panel to a web app tab (`createTab()` followed by
// `closePanel()`) must not show the panel on the newly opened tab. When
// attached, `createTab()` activates the new tab so `closePanel()` leaves the
// original tab's side panel open when switching back.
IN_PROC_BROWSER_TEST_P(GlicApiCreateTabThenClosePanelTest,
                       testCreateTabThenClosePanel) {
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  RunCreateTabThenClosePanel(GlicSidePanelCoordinator::State::kShown);
}

#if !BUILDFLAG(IS_ANDROID)
// Same as `testCreateTabThenClosePanel`, but with the panel detached into a
// floating window, which closes across all tabs.
IN_PROC_BROWSER_TEST_P(GlicApiCreateTabThenClosePanelTest,
                       testCreateTabThenClosePanelDetached) {
  if (IsGeic()) {
    GTEST_SKIP() << "Floaty is not supported by GEiC.";
  }
  RunCreateTabThenClosePanel(GlicSidePanelCoordinator::State::kClosed);
  EXPECT_EQ(coordinator().GetInstanceWithFloaty(), nullptr);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Same as `testCreateTabThenClosePanel`, with `kGlicDaisyChainNewTabs` enabled.
IN_PROC_BROWSER_TEST_P(GlicApiCreateTabThenClosePanelWithDaisyChainTest,
                       testCreateTabThenClosePanel) {
  RunCreateTabThenClosePanel(GlicSidePanelCoordinator::State::kShown);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testCreateTabFailsWithUnsupportedScheme) {
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);
  ExecuteJsTest();
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithBlankInstanceDelay,
                       testNoRemoveBlankInstanceOnCloseIfInputSubmitted) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ExecuteJsTest();

  // Close Glic to trigger the blank instance removal check.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose());

  // Wait for the blank instance removal timer (configured to 100ms in this
  // suite).
  {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Milliseconds(200));
    loop.Run();
  }

  // The instance should still exist and match the original.
  EXPECT_EQ(GetOnlyGlicInstance(), instance);
}

class GlicApiImageBytesTest : public GlicApiTest {
 public:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("ineligible.test", "127.0.0.1");
    GlicApiTest::SetUpOnMainThread();
  }

 protected:
  struct ExtractedTestImage {
    std::string document_id;
    int32_t dom_node_id = 0;
  };

  void WaitForPageContextEligibility(
      tabs::TabInterface* tab,
      optimization_guide::PageContextEligibilityStatus expected) {
    auto* helper = tabs::PageContextEligibilityHelper::From(tab);
    ASSERT_TRUE(helper);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return helper->IsPageContextEligible() == expected; }));
  }

  void InjectTestImage(content::WebContents* web_contents) {
    const std::string kImageBase64 =
        "R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7";
    ASSERT_TRUE(
        content::EvalJs(web_contents, base::StringPrintf(R"js(
      new Promise(resolve => {
        const img = document.createElement('img');
        img.src = 'data:image/gif;base64,%s';
        img.alt = 'test_image_bytes';
        img.onload = () => resolve(true);
        document.body.appendChild(img);
        if (img.complete) {
          resolve(true);
        }
      });
    )js",
                                                         kImageBase64.c_str()))
            .ExtractBool());
    base::test::TestFuture<bool> future;
    web_contents->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  void ExtractFirstTestImage(content::WebContents* web_contents,
                             ExtractedTestImage& out) {
    base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
        content_future;
    optimization_guide::GetAIPageContent(
        web_contents,
        optimization_guide::ActionableAIPageContentOptions(
            /*on_critical_path=*/true),
        content_future.GetCallback());
    auto result = content_future.Take();
    ASSERT_TRUE(result.has_value());

    const optimization_guide::proto::ContentNode* image_node =
        optimization_guide::FindFirstNodeWithAttributeType(
            result->proto.root_node(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IMAGE);
    ASSERT_TRUE(image_node);
    out.dom_node_id =
        image_node->content_attributes().common_ancestor_dom_node_id();
    ASSERT_NE(out.dom_node_id, 0);

    std::optional<std::string> document_identifier =
        optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
            web_contents->GetPrimaryMainFrame()->GetGlobalFrameToken());
    ASSERT_TRUE(document_identifier.has_value());
    out.document_id = std::move(*document_identifier);
  }

  void ExpectIneligibleImageBytesRequest(content::WebContents* web_contents) {
    ExtractedTestImage image;
    ASSERT_NO_FATAL_FAILURE(ExtractFirstTestImage(web_contents, image));

    GlicHistogramTester histogram_tester;
    ExecuteJsTest(
        {.params = base::Value(
             base::DictValue()
                 .Set("tabId", base::NumberToString(GetTabId(web_contents)))
                 .Set("documentId", image.document_id)
                 .Set("domNodeId", image.dom_node_id))});

    histogram_tester.ExpectUniqueSample(
        "Glic.Api.GetImageBytesFromTab.Error",
        GlicGetContextFromTabError::kPageContextNotEligible, 1);
  }

 private:
  ScopedPageContextEligibilityForTesting scoped_eligibility_;
};

IN_PROC_BROWSER_TEST_P(GlicApiImageBytesTest, testGetImageBytesFromTab) {
  ASSERT_OK(OpenGlicForActiveTab());

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  content::WebContents* web_contents = active_tab->GetContents();
  ASSERT_TRUE(web_contents);

  ASSERT_NO_FATAL_FAILURE(InjectTestImage(web_contents));
  ASSERT_NO_FATAL_FAILURE(WaitForPageContextEligibility(
      active_tab, optimization_guide::PageContextEligibilityStatus::kEligible));

  ExtractedTestImage image;
  ASSERT_NO_FATAL_FAILURE(ExtractFirstTestImage(web_contents, image));

  GlicHistogramTester histogram_tester;
  ExecuteJsTest(
      {.params = base::Value(
           base::DictValue()
               .Set("tabId", base::NumberToString(GetTabId(web_contents)))
               .Set("documentId", image.document_id)
               .Set("domNodeId", image.dom_node_id))});

  histogram_tester.ExpectBucketCount("Glic.Api.GetImageBytesFromTab.Error",
                                     GlicGetContextFromTabError::kUnknown, 1);
  histogram_tester.ExpectBucketCount("Glic.Api.GetImageBytesFromTab.Error",
                                     GlicGetContextFromTabError::kTabNotFound,
                                     1);
  histogram_tester.ExpectTotalCount("Glic.Api.GetImageBytesFromTab.Error", 2);
}

IN_PROC_BROWSER_TEST_P(GlicApiImageBytesTest,
                       testGetImageBytesFromTabIneligiblePage) {
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  content::WebContents* web_contents = active_tab->GetContents();
  ASSERT_TRUE(web_contents);

  ASSERT_TRUE(content::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("ineligible.test",
                                                   "/test_data/page.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_NO_FATAL_FAILURE(WaitForPageContextEligibility(
      active_tab,
      optimization_guide::PageContextEligibilityStatus::kNotEligible));

  ASSERT_NO_FATAL_FAILURE(InjectTestImage(web_contents));
  ASSERT_NO_FATAL_FAILURE(ExpectIneligibleImageBytesRequest(web_contents));
}

IN_PROC_BROWSER_TEST_P(GlicApiImageBytesTest,
                       testGetImageBytesFromTabIneligibleSubframe) {
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  content::WebContents* web_contents = active_tab->GetContents();
  ASSERT_TRUE(web_contents);

  ASSERT_TRUE(content::NavigateToURL(
      web_contents,
      embedded_test_server()->GetURL("a.com", "/test_data/page.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_NO_FATAL_FAILURE(WaitForPageContextEligibility(
      active_tab, optimization_guide::PageContextEligibilityStatus::kEligible));

  ASSERT_NO_FATAL_FAILURE(InjectTestImage(web_contents));

  // Embed an ineligible subframe; the whole page becomes ineligible.
  const GURL ineligible_subframe_url =
      embedded_test_server()->GetURL("ineligible.test", "/test_data/page.html");
  ASSERT_TRUE(content::EvalJs(
                  web_contents,
                  base::StringPrintf(R"js(
      new Promise(resolve => {
        const iframe = document.createElement('iframe');
        iframe.src = '%s';
        iframe.onload = () => resolve(true);
        document.body.appendChild(iframe);
      });
    )js",
                                     ineligible_subframe_url.spec().c_str()))
                  .ExtractBool());
  ASSERT_NO_FATAL_FAILURE(WaitForPageContextEligibility(
      active_tab,
      optimization_guide::PageContextEligibilityStatus::kNotEligible));

  ASSERT_NO_FATAL_FAILURE(ExpectIneligibleImageBytesRequest(web_contents));
}

class GlicApiScrollToTest : public GlicApiTest {
 protected:
  TestResult<std::string> GetDocumentId() {
    content::RenderFrameHost* rfh = GetTabListInterface()
                                        ->GetActiveTab()
                                        ->GetContents()
                                        ->GetPrimaryMainFrame();
    std::optional<std::string> document_id =
        optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
            rfh->GetGlobalFrameToken());
    if (!document_id.has_value()) {
      return base::unexpected("No document ID found");
    }
    return base::ok(document_id.value());
  }
};

IN_PROC_BROWSER_TEST_P(GlicApiScrollToTest, testScrollToFindsText) {
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_OK_AND_ASSIGN(std::string document_id, GetDocumentId());
  ExecuteJsTest({.params = base::Value(
                     base::DictValue().Set("documentId", document_id))});
}

IN_PROC_BROWSER_TEST_P(GlicApiScrollToTest,
                       testScrollToFindsTextNoTabContextPermission) {
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_OK_AND_ASSIGN(std::string document_id, GetDocumentId());
  ExecuteJsTest({.params = base::Value(
                     base::DictValue().Set("documentId", document_id))});
}

IN_PROC_BROWSER_TEST_P(GlicApiScrollToTest, testScrollToFailsWhenInactive) {
  ASSERT_OK(OpenGlicForActiveTab());
  PreventDeletionOnClose();
  ASSERT_OK_AND_ASSIGN(std::string document_id, GetDocumentId());
  ExecuteJsTest({.params = base::Value(
                     base::DictValue().Set("documentId", document_id))});
}

IN_PROC_BROWSER_TEST_P(GlicApiScrollToTest, testScrollToNoMatchFound) {
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_OK_AND_ASSIGN(std::string document_id, GetDocumentId());
  ExecuteJsTest({.params = base::Value(
                     base::DictValue().Set("documentId", document_id))});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testCreateTabInBackground) {
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);

  // Add a tab after the active tab to ensure we're not just appending.
  tabs::TabInterface* second_tab =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  ASSERT_TRUE(second_tab);

  tabs::TabInterface* first_tab = GetTabListInterface()->GetTab(0);
  ASSERT_TRUE(first_tab);
  GetTabListInterface()->ActivateTab(first_tab->GetHandle());

  std::optional<tab_groups::TabGroupId> group_id =
      GetTabListInterface()->CreateTabGroup({first_tab->GetHandle()});
  ASSERT_TRUE(group_id.has_value());

  // Creating a new tab via the glic API in the foreground should change the
  // active tab.
  ExecuteJsTest();
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 3);

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  ASSERT_THAT(active_tab->GetContents()->GetURL().spec(),
              testing::EndsWith("#foreground"));

  EXPECT_EQ(GetTabListInterface()->GetActiveIndex(), 1);
  EXPECT_EQ(active_tab->GetGroup(), group_id);

  // Creating a new tab via the glic API in the background should not change the
  // active tab.
  ContinueJsTest();
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 4);

  active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  ASSERT_THAT(active_tab->GetContents()->GetURL().spec(),
              testing::EndsWith("#foreground"));

  EXPECT_EQ(GetTabListInterface()->GetActiveIndex(), 1);
  tabs::TabInterface* background_tab = GetTabListInterface()->GetTab(2);
  ASSERT_TRUE(background_tab);
  EXPECT_EQ(background_tab->GetGroup(), group_id);
}

// TODO(crbug.com/508123456): Re-enable this test on Android once tab group
// inheritance is supported on Android's tab creation.
// TODO(crbug.com/515495117): Fix and re-enable this test on Mac.
// TODO(crbug.com/517282139): Fix and re-enable this test on Linux Msan.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_MAC) || \
    (BUILDFLAG(IS_LINUX) && defined(MEMORY_SANITIZER))
#define MAYBE_testCreateTabByClickingOnLink \
  DISABLED_testCreateTabByClickingOnLink
#else
#define MAYBE_testCreateTabByClickingOnLink testCreateTabByClickingOnLink
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testCreateTabByClickingOnLink) {
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);

  // Add a tab after the active tab to ensure we're not just appending.
  tabs::TabInterface* second_tab =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  ASSERT_TRUE(second_tab);

  tabs::TabInterface* first_tab = GetTabListInterface()->GetTab(0);
  ASSERT_TRUE(first_tab);
  GetTabListInterface()->ActivateTab(first_tab->GetHandle());

  std::optional<tab_groups::TabGroupId> group_id =
      GetTabListInterface()->CreateTabGroup({first_tab->GetHandle()});
  ASSERT_TRUE(group_id.has_value());

  // Have the test track this tab's glic instance.
  ASSERT_OK_AND_ASSIGN(auto* guest_frame, WaitForGuest());
  ExecuteJsTest({.wait_for_guest = false});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetTabListInterface()->GetTabCount() == 3;
  })) << "Timed out waiting for tab count to increase. Tab count = "
      << GetTabListInterface()->GetTabCount();
  // The guest frame shouldn't change.
  ASSERT_EQ(guest_frame, FindGlicGuestMainFrame());

  // Link click opens next to opener and inherits group.
  EXPECT_EQ(GetTabListInterface()->GetActiveIndex(), 1);
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  EXPECT_EQ(active_tab->GetGroup(), group_id);

  // This test is a regression test for b/416464184.
  // Audio ducking should still work after clicking a link.
#if !BUILDFLAG(IS_ANDROID)
  AudioDucker* audio_ducker =
      AudioDucker::GetForPage(FindGlicGuestMainFrame()->GetPage());
  ASSERT_TRUE(audio_ducker);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return audio_ducker->GetAudioDuckingState() ==
           AudioDucker::AudioDuckingState::kDucking;
  }));
#endif

  ContinueJsTest();

#if !BUILDFLAG(IS_ANDROID)
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return audio_ducker->GetAudioDuckingState() ==
           AudioDucker::AudioDuckingState::kNoDucking;
  }));
#endif
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTestWithNewTabDaisyChain,
                       testCreateTabByClickingOnLinkDaisyChains) {
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);

  ExecuteJsTest();
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyWithNewTabDaisyChainTest,
                       testCanAttachPanelToFallbackEmbedder) {
  ASSERT_OK(OpenGlicForActiveTab());

  ExecuteJsTest();

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  GetTabListInterface()->CloseTab(active_tab->GetHandle());

  ContinueJsTest();
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTestWithNewTabDaisyChain,
                       testDaisyChainRecursiveAndInput) {
  ASSERT_OK_AND_ASSIGN(auto* tab0_instance, OpenGlicForActiveTab());
  base::HistogramTester histogram_tester;

  // 1. Trigger "createTab" from the first tab's Glic panel.
  ExecuteJsTest(
      {.params = base::Value("createTab"), .instance = tab0_instance});

  // 2. Verify new tab opened and switch to it.
  ASSERT_OK(
      RunUntilEqual([&]() { return GetTabListInterface()->GetTabCount(); }, 2));
  tabs::TabInterface* tab1 = GetTabListInterface()->GetTab(1);
  ActivateTab(tab1);

  // 3. Wait for Glic to open in the new (second) tab.
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, WaitForGlicOpen(tab1));

  // 4. Verify no action yet.
  histogram_tester.ExpectTotalCount(
      "Glic.Instance.AutoOpenedPanel.FirstAction.GlicContents", 0);

  // 5. Trigger "createTab" (recursive) from the second tab's panel.
  ExecuteJsTest(
      {.params = base::Value("createTab"), .instance = tab1_instance});

  // 6. Verify third tab opened.
  ASSERT_OK(
      RunUntilEqual([&]() { return GetTabListInterface()->GetTabCount(); }, 3));
  tabs::TabInterface* tab2 = GetTabListInterface()->GetTab(2);
  ActivateTab(tab2);

  // 7. Verify recursive metric for the second tab (which was daisy chained).
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester.GetBucketCount(
            "Glic.Instance.AutoOpenedPanel.FirstAction.GlicContents",
            DaisyChainFirstAction::kRecursiveDaisyChain);
      },
      1));

  // 8. Open Glic in the new (third) tab.
  ASSERT_OK_AND_ASSIGN(auto* tab2_instance, WaitForGlicOpen(tab2));

  // When pin-on-bind is disabled, daisy-chained tabs are not auto-pinned, and
  // attached mode only attributes focused-tab input metrics to pinned tabs.
  const bool expect_pin_on_bind =
      !IsGeic() || base::FeatureList::IsEnabled(features::kGeicPinOnBind);
  if (!expect_pin_on_bind) {
    EXPECT_FALSE(
        tab2_instance->GetSharingManager()->IsTabPinned(tab2->GetHandle()));
    tab2_instance->GetSharingManager()->PinTabs({tab2->GetHandle()},
                                                GlicPinTrigger::kContextMenu);
  } else {
    EXPECT_TRUE(
        tab2_instance->GetSharingManager()->IsTabPinned(tab2->GetHandle()));
  }

  // 9. Trigger "inputSubmitted" in the third tab's panel.
  ExecuteJsTest(
      {.params = base::Value("inputSubmitted"), .instance = tab2_instance});

  // 10. Verify inputSubmitted metric for the third tab.
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester.GetBucketCount(
            "Glic.Instance.AutoOpenedPanel.FirstAction.GlicContents",
            DaisyChainFirstAction::kInputSubmitted);
      },
      1));
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithNewTabDaisyChain, testNewTabMetrics) {
  // 1. Open Glic in first tab.
  ASSERT_OK(OpenGlicForActiveTab());
  base::HistogramTester histogram_tester;

  // 2. Open a new tab (Ctrl+T equivalent).
  tabs::TabInterface* tab1 = CreateAndActivateTab(GURL("chrome://newtab/"));
  ASSERT_TRUE(tab1);

  // 3. Verify Glic is open in the new tab.
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, WaitForGlicOpen(tab1));

  // 4. Trigger "inputSubmitted".
  ExecuteJsTest(
      {.params = base::Value("inputSubmitted"), .instance = tab1_instance});

  // 5. Verify Metric.
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester.GetBucketCount(
            "Glic.Instance.AutoOpenedPanel.FirstAction.NewTab",
            DaisyChainFirstAction::kInputSubmitted);
      },
      1));
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testEnableDragResize) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitForGlicClient());
  ASSERT_OK(WaitUntilCanResize(false));
  ExecuteJsTest();
  ASSERT_OK(WaitUntilCanResize(true));
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testDisableDragResize) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitUntilCanResize(true));
  ExecuteJsTest();
  ASSERT_OK(WaitUntilCanResize(false));
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testInitiallyNotResizable) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ExecuteJsTest();
  ASSERT_OK(WaitUntilCanResize(false));
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testSetMinimumWidgetSize) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ExecuteJsTest();
  ASSERT_TRUE(step_data().has_value() && step_data()->is_dict());
  const auto& min_size = step_data()->GetDict();
  const int width = min_size.FindInt("width").value();
  const int height = min_size.FindInt("height").value();

  auto expected_size = glic::GlicWidget::GetInitialSize();
  expected_size.SetToMax(gfx::Size(width, height));
  GlicWidget* glic_widget = GetGlicWidget();
  ASSERT_TRUE(glic_widget);
  ASSERT_OK(RunUntilEqual([&]() { return glic_widget->GetMinimumSize(); },
                          expected_size));

  ContinueJsTest();
}
#endif

// Detached floating window mode (Floaty) is not supported on Android, where
// Glic runs exclusively attached to tabs or side panels.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testPanelActiveWithMicrophone) {
  tabs::TabInterface* background_tab = CreateBackgroundTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));

  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndDetach());

  ExecuteJsTest();

  instance->host().OnMicrophoneStatusChanged(
      mojom::MicrophoneStatus::kListening);

  // Activating the other tab should take focus away from Floaty. Floaty should
  // still remain active because the microphone is listening.
  GetTabListInterface()->ActivateTab(background_tab->GetHandle());
  GetBrowserWindowInterface()->GetWindow()->Activate();
  EXPECT_TRUE(instance->IsActive());

  ContinueJsTest();

  // Pause the microphone and focus on the other tab. Floaty should not be
  // considered active.
  instance->host().OnMicrophoneStatusChanged(
      mojom::MicrophoneStatus::kNotListening);
  GetTabListInterface()->ActivateTab(background_tab->GetHandle());
  GetBrowserWindowInterface()->GetWindow()->Activate();

  ASSERT_TRUE(base::test::RunUntil([&]() { return !instance->IsActive(); }));

  ContinueJsTest();
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testManualResizeChanged) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  GlicWidget* glic_widget = GetGlicWidget();
  ASSERT_TRUE(glic_widget);
  glic_widget->OnNativeWidgetUserResizeStarted();

  // Check that the web client is notified of the beginning of the user
  // initiated resizing event.
  ExecuteJsTest();

  glic_widget->OnNativeWidgetUserResizeEnded();

  // Check that the web client is notified of the ending of the user
  // initiated resizing event.
  ContinueJsTest();
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testResizeWindowTooSmall) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  // Web client requests the window to be resized to 0x0, below the minimum
  // dimensions, so it gets discarded in favor of the initial size.
  gfx::Size expected_size = GlicWidget::GetInitialSize();
  GlicWidget* glic_widget = GetGlicWidget();
  ASSERT_TRUE(glic_widget);

  ExecuteJsTest();

  gfx::Rect final_widget_bounds = glic_widget->GetWindowBoundsInScreen();
  ASSERT_EQ(expected_size, final_widget_bounds.size());
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testResizeWindowTooLarge) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  // Web client requests the window to be resized to 20000x20000, above the
  // maximum dimensions, so it gets discarded in favor of the max size. This max
  // size is still larger than the display work area so we clamp the dimensions
  // down to fit on screen.
  ExecuteJsTest();
  gfx::Rect display_bounds =
      display::Screen::Get()->GetPrimaryDisplay().work_area();
  GlicWidget* glic_widget = GetGlicWidget();
  ASSERT_TRUE(glic_widget);
  gfx::Rect final_widget_bounds = glic_widget->GetWindowBoundsInScreen();

  ASSERT_TRUE(display_bounds.Contains(final_widget_bounds));
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testResizeWindowWithinBounds) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  // Web client requests the window to be resized to 800x700, which are valid
  // dimensions.
  gfx::Size expected_size = gfx::Size(800, 700);
  ExecuteJsTest(
      {.params = base::Value(base::DictValue()
                                 .Set("width", expected_size.width())
                                 .Set("height", expected_size.height()))});
  GlicWidget* glic_widget = GetGlicWidget();
  ASSERT_TRUE(glic_widget);
  gfx::Rect final_widget_bounds = glic_widget->GetWindowBoundsInScreen();
  ASSERT_EQ(expected_size, final_widget_bounds.size());
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTest, testFailureForCapturedApiTestError) {
  ASSERT_OK(OpenGlicForActiveTab());
  const std::string expected_failure =
      "Failed at step #1 (single or first) due to (captured error): "
      "Error: Non-throwing test error";
  ExecuteJsTest(
      {.should_fail = true, .should_fail_with_error = expected_failure});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testShowClientErrorDialog) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  // Wait for the histogram to be recorded.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetAllSamples("Glic.Api.Client.ErrorDialogShown")
               .size() > 0;
  }));
  histogram_tester.ExpectUniqueSample("Glic.Api.Client.ErrorDialogShown",
                                      /*kDisabledByOrganization*/ 1, 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testReportClientTransientError) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  // Wait for the histogram to be recorded.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetAllSamples("Glic.Api.Client.TransientError")
               .size() > 0;
  }));
  histogram_tester.ExpectUniqueSample("Glic.Api.Client.TransientError",
                                      /*kUnauthenticated*/ 16, 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testLoadWhileWindowClosed) {
  // Open Glic
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicOpen());

  // Close Glic
  CloseAllEmbeddersAndPreventDeletion();
  ASSERT_OK(WaitForGlicClose());

  ExecuteJsTest();

  ASSERT_OK(WaitForGlicClient());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testInitializeFailsWindowClosed) {
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicOpen());

  CloseAllEmbeddersAndPreventDeletion();
  ASSERT_OK(WaitForGlicClose());

  ExecuteJsTest();
}

// TODO(crbug.com/409042450): This is a flaky on MSAN.
#if defined(SLOW_BINARY)
#define MAYBE_testReload DISABLED_testReload
#else
#define MAYBE_testReload testReload
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testReload) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  GlicClientConnectionObserver connection_observer(instance);
  ExecuteJsTest({
      .params = base::Value(
          base::DictValue().Set("failWith", "reloadAfterInitialize")),
  });
  ASSERT_OK(connection_observer.WaitForConnected());
  ASSERT_OK(connection_observer.WaitForDisconnected());
  ExecuteJsTest({
      .params = base::Value(base::DictValue().Set("failWith", "none")),
  });
}

#define MAYBE_testSorryPageBeforeInitialize testSorryPageBeforeInitialize
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testSorryPageBeforeInitialize) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest({
      .params = base::Value(base::DictValue().Set(
          "failWith", "navigateToSorryPageBeforeInitialize")),
  });
  ASSERT_OK(
      WaitForGuestState(GlicWebContentsManagerImpl::GuestState::kGuestError));
  ASSERT_TRUE(instance->IsShowing());

  auto* old_frame = FindGlicGuestMainFrame();
  ASSERT_TRUE(old_frame);
  content::GlobalRenderFrameHostId old_frame_id = old_frame->GetGlobalId();
  // Simulate completing a captcha, navigating back.
  ASSERT_EQ(true,
            content::EvalJs(old_frame,
                            std::string("(()=>{window.location = '") +
                                GetGuestURL().spec() + "'; return true;})()"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* frame = FindGlicGuestMainFrame();
    return frame && frame->GetGlobalId() != old_frame_id;
  }));
  ASSERT_OK(WaitForDisplayState(
      features::IsGlicNativeLoadingPlaceholderEnabled()
          ? GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading
          : GlicWebContentsManagerImpl::DisplayState::kShowingOverlay));
  ExecuteJsTest({
      .params = base::Value(base::DictValue().Set("failWith", "none")),
  });
  ASSERT_OK(WaitUntilGuestIsShowing());
}

#if defined(SLOW_BINARY)
// Flaky on slow builds.
#define MAYBE_testSorryPageAfterInitialize DISABLED_testSorryPageAfterInitialize
#else
#define MAYBE_testSorryPageAfterInitialize testSorryPageAfterInitialize
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testSorryPageAfterInitialize) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest({
      .params = base::Value(base::DictValue().Set(
          "failWith", "navigateToSorryPageAfterInitialize")),
  });
  ASSERT_OK(
      WaitForGuestState(GlicWebContentsManagerImpl::GuestState::kGuestError));
  ASSERT_TRUE(instance->IsShowing());

  auto* old_frame = FindGlicGuestMainFrame();
  ASSERT_TRUE(old_frame);
  content::GlobalRenderFrameHostId old_frame_id = old_frame->GetGlobalId();
  // Simulate completing a captcha, navigating back.
  ASSERT_EQ(true,
            content::EvalJs(old_frame,
                            std::string("(()=>{window.location = '") +
                                GetGuestURL().spec() + "'; return true;})()"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* frame = FindGlicGuestMainFrame();
    return frame && frame->GetGlobalId() != old_frame_id;
  })) << "Glic guest frame never changed.";
  ASSERT_OK(WaitForDisplayState(
      features::IsGlicNativeLoadingPlaceholderEnabled()
          ? GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading
          : GlicWebContentsManagerImpl::DisplayState::kShowingOverlay));
  ExecuteJsTest({
      .params = base::Value(base::DictValue().Set("failWith", "none")),
  });
  ASSERT_OK(WaitUntilGuestIsShowing());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testInitializeFailsAfterReload) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  GlicClientConnectionObserver connection_observer(instance);
  ExecuteJsTest({
      .params = base::Value(
          base::DictValue().Set("failWith", "reloadAfterInitialize")),
  });
  ASSERT_OK(connection_observer.WaitForDisconnected());
  ExecuteJsTest({
      .params = base::Value(base::DictValue().Set("failWith", "error")),
  });
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testNoClientCreated) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_FALSE(instance->host().IsWebClientConnected());
  ASSERT_FALSE(instance->host().client_load_error_reason().has_value());

  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  ASSERT_TRUE(content::WaitForLoadStop(instance->host().web_client_contents()));
  ASSERT_TRUE(manager->loading_timer_for_testing().IsRunning());
  manager->loading_timer_for_testing().FireNow();
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->host().client_load_error_reason(); },
      std::optional<ClientLoadErrorReason>(
          ClientLoadErrorReason::kClientLoadTimeoutAfterOnload)));
}

// TODO(crbug.com/565561978): Failing on linux-chromeos-dbg.
#if BUILDFLAG(IS_ANDROID) || defined(SLOW_BINARY) || BUILDFLAG(IS_LINUX) || \
    (BUILDFLAG(IS_CHROMEOS) && !defined(NDEBUG))
#define MAYBE_testNoBootstrap DISABLED_testNoBootstrap
#else
#define MAYBE_testNoBootstrap testNoBootstrap
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTestWithFastTimeout, MAYBE_testNoBootstrap) {
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testPanelWillOpenBeforeClientReady) {
  // Open Glic to create an instance bound to the active tab, then hibernate it
  // to destroy the guest WebContents and disconnect the web client.
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  instance->Hibernate(GlicHibernationReason::kAwakeLimit);

  // Register conversation metadata while the instance is offline/hibernated.
  auto info = mojom::ConversationInfo::New();
  info->conversation_id = "test_conversation_id";
  info->conversation_title = "Test Conversation Title";
  info->client_data = "test_client_data_from_cc";
  instance->RegisterConversation(std::move(info), base::DoNothing());

  // Re-open Glic. This awakens the host and triggers NotifyPanelWillOpen with
  // the registered conversation before the newly created guest web client is
  // connected. ExecuteJsTest verifies the web client receives the queued data.
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if !BUILDFLAG(IS_ANDROID)
// Allows only one awake instance, so opening Glic in a second tab hibernates
// the first tab's instance.
class GlicApiHibernationTest : public GlicApiTest {
 public:
  GlicApiHibernationTest() {
    hibernation_features_.InitAndEnableFeatureWithParameters(
        kGlicMaxAwakeInstances, {{kGlicMaxAwakeInstancesLimit.name, "1"}});
  }

 private:
  base::test::ScopedFeatureList hibernation_features_;
};

// Regression test for b/584773030: a panel whose instance is hibernated and
// awakened by a tab switch must restore its conversation. When the instance is
// hibernated and re-awakened, the reloaded client must be told which
// conversation to restore. Unlike `testPanelWillOpenBeforeClientReady`, the
// client registers the conversation, and the awake limit and a tab switch
// drive hibernation and awakening.
IN_PROC_BROWSER_TEST_P(GlicApiHibernationTest,
                       testConversationRestoredAfterHibernation) {
  tabs::TabInterface* tab_a = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance_a, OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value("register"), .instance = instance_a});
  ASSERT_EQ(instance_a->conversation_id(), "hibernation_conversation");

  // Opening Glic in tab B hibernates tab A's instance.
  CreateAndActivateTab(GetTestUrl("page.html"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance_b, OpenGlicForActiveTab());
  ASSERT_NE(instance_a, instance_b);
  ASSERT_OK(WaitForGlicHibernated(instance_a));
  EXPECT_FALSE(instance_b->IsHibernated());

  // Switching back to tab A shows its panel again, which awakens the instance
  // with a new client.
  ActivateTab(tab_a);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * reopened, WaitForGlicOpen(tab_a));
  ASSERT_EQ(reopened, instance_a);
  ASSERT_OK(WaitForInstanceAwakened(instance_a));
  ASSERT_OK(WaitForGlicClient(instance_a));
  ASSERT_OK(WaitForGlicHibernated(instance_b));
  EXPECT_EQ(instance_a->conversation_id(), "hibernation_conversation");

  // The new client receives the conversation in `notifyPanelWillOpen()`.
  ExecuteJsTest({.params = base::Value("verify"), .instance = instance_a});
}
#endif  // !BUILDFLAG(IS_ANDROID)

class GlicGetHostCapabilityApiTest : public GlicApiBrowserTest,
                                     public WithTestParams,
                                     public GlicApiTestPasskeys {
 public:
  GlicGetHostCapabilityApiTest()
      : GlicApiBrowserTest(GlicTestJsPath("./glic_api_browsertest.js")) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlic, {}},
        {features::kGlicProcessCounterAbuseVerdict, {}},
        {features::kGlicWebContentsWarming,
         {{features::kGlicWebContentsWarmingDelay.name, "7d"}}},
        {features::kGlicRollout, {}},
        {mojom::features::kGlicMultiTab, {}},
        {features::kGlicWebActuationSetting, {}},
        {features::kGlicCaptureRegion, {}},
        {features::kGlicPopupWindowsEnabled, {}},
        {features::kLogJsConsoleMessages, {}},
        {features::kGlicUserStatusCheck,
         {{features::kGlicUserStatusRefreshApi.name, "true"},
          {features::kGlicUserStatusThrottleInterval.name, "2s"}}},
        {features::kGlicOpenPasswordManagerSettingsPageApi, {}},
        {features::kGlicOpenContactInfoSettingsPageApi, {}},
        {features::kGlicActor, {}},
        {features::kGlicActorPolicyControlExemption, {}},
        {blink::features::kAIPageContentTrackedElementsIframe, {}},
    };

    std::vector<base::test::FeatureRef> disabled_features = {
        features::kGlicWarming,
        features::kGlicDaisyChainNewTabs,
        features::kGlicCountryFiltering,
        features::kGlicLocaleFiltering,
    };

    if (GetParam().enable_scroll_to_pdf) {
      enabled_features.push_back(
          {features::kGlicScrollTo, {{"glic-scroll-to-pdf", "true"}}});
    } else {
      disabled_features.push_back(features::kGlicScrollTo);
    }

    if (GetParam().skills_v2) {
      enabled_features.push_back({features::kSkillsWebViewV2Enabled, {}});
    } else {
      disabled_features.push_back(features::kSkillsWebViewV2Enabled);
    }

    if (GetParam().enable_embedded_pdf_bytes_extraction) {
      enabled_features.push_back(
          {page_content_annotations::kGlicEmbeddedPdfBytesExtraction, {}});
    } else {
      disabled_features.push_back(
          page_content_annotations::kGlicEmbeddedPdfBytesExtraction);
    }

    if (GetParam().enable_execute_js) {
      enabled_features.push_back({actor::kActorExecuteJsTool, {}});
    } else {
      disabled_features.push_back(actor::kActorExecuteJsTool);
    }

    if (GetParam().enable_drive_picker) {
      enabled_features.push_back({features::kGlicDrivePicker, {}});
    } else {
      disabled_features.push_back(features::kGlicDrivePicker);
    }

    features_.InitWithFeaturesAndParameters(enabled_features,
                                            disabled_features);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicApiBrowserTest::SetUpCommandLine(command_line);
    MaybeAppendGeicSwitches(command_line, GetGuestURL());
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_P(GlicGetHostCapabilityApiTest, testGetHostCapabilities) {
  ASSERT_NO_FATAL_FAILURE(AssertProviderMatchesParams(*service()));
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0, GetTestUrl("page.html"));

  base::ListValue expected_capabilities;
#if BUILDFLAG(ENABLE_PDF)
  if (GetParam().enable_scroll_to_pdf) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kScrollToPdf));
  }
  if (GetParam().enable_embedded_pdf_bytes_extraction) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kEmbeddedPdfBytesExtraction));
  }
#endif
  expected_capabilities.Append(
      std::to_underlying(mojom::HostCapability::kMultiInstance));
  if (base::FeatureList::IsEnabled(features::kGlicNoWebUiLoader)) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kNoWebUiLoader));
  }
  expected_capabilities.Append(
      std::to_underlying(mojom::HostCapability::kNoWebview));
  if (base::FeatureList::IsEnabled(features::kGlicPasteEligibilityCheck)) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kEnforcesPasteEligibility));
  }
  if (base::FeatureList::IsEnabled(features::kGlicWebDragAndDropFileUpload)) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kImgWebDragDrop));
  }
  if (base::FeatureList::IsEnabled(features::kGlicInvoke)) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kInvoke));
  }
  if (GetParam().trust_first_onboarding_arm2) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kTrustFirstOnboardingArm2));
    service()->enabling().SetCompletedFre(prefs::FreStatus::kNotStarted);
  }
  if (GlicEnabling::IsShareImageEnabledForProfile(GetProfile())) {
    expected_capabilities.Append(std::to_underlying(
        mojom::HostCapability::kShareAdditionalImageContext));
  }
  if (!GlicEnabling::IsLiveAndFloatyEnabledForProfile(GetProfile())) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kNoLiveMode));
  }
  if (service()->provider_spec().IsActuationSupported()) {
    if (base::FeatureList::IsEnabled(features::kFedCmEmbedderInitiatedLogin)) {
      expected_capabilities.Append(std::to_underlying(
          mojom::HostCapability::kAutoLoginSignInWithGoogle));
    }
    if (base::FeatureList::IsEnabled(
            features::kGlicActorAutofillOneTimePassword)) {
      expected_capabilities.Append(
          std::to_underlying(mojom::HostCapability::kAttemptOtpFilling));
    }
    if (GetParam().enable_execute_js) {
      expected_capabilities.Append(
          std::to_underlying(mojom::HostCapability::kExecuteJs));
    }
  }
  if (service()->provider_spec().SupportsFeature(
          GlicFeature::kDynamicChromeTools)) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kChromeTools));
  }
#if !BUILDFLAG(IS_ANDROID)
  if (GetParam().enable_drive_picker && !IsGeic()) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kDrivePicker));
  }
#endif
  if (GetParam().skills_v2) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kSkillsV2));
  }
  if (base::FeatureList::IsEnabled(mojom::features::kGlicSendTabToSelf)) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kSendTabToSelf));
  }
  if (base::FeatureList::IsEnabled(
          mojom::features::kGlicAppendModelQualityClientId)) {
    expected_capabilities.Append(
        std::to_underlying(mojom::HostCapability::kGetModelQualityClientId));
  }
  if (base::FeatureList::IsEnabled(kGlicPinCandidateRankedSearch)) {
    expected_capabilities.Append(std::to_underlying(
        mojom::HostCapability::kPinCandidateSearchFiltering));
  }

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value(std::move(expected_capabilities))});
}

namespace {
void UpdatePrimaryAccountToBeManaged(Profile* profile) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  CoreAccountInfo core_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager->FindExtendedAccountInfo(core_account_info);
  account_info =
      AccountInfo::Builder(account_info)
          .SetHostedDomain(gaia::ExtractDomainName(account_info.GetEmail()))
          .Build();
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);
}
}  // namespace

class GlicApiTestUserStatusCheckTest : public GlicApiTest {
 protected:
  void SetUpOnMainThread() override {
    GlicApiTest::SetUpOnMainThread();
    service()->enabling().SetUserStatusFetchOverrideForTest(
        base::BindRepeating(&GlicApiTestUserStatusCheckTest::UserStatusFetch,
                            base::Unretained(this)));
  }

  void UserStatusFetch(
      base::OnceCallback<void(const CachedUserStatus&)> callback) {
    user_status_fetch_count_++;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), user_status_));
  }

  CachedUserStatus user_status_;
  unsigned int user_status_fetch_count_ = 0;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestUserStatusCheckTest,
                       testMaybeRefreshUserStatus) {
  Profile* profile = GetProfile();
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForProfile(profile),
      policy::EnterpriseManagementAuthority::CLOUD);
  UpdatePrimaryAccountToBeManaged(profile);

  ASSERT_FALSE(GlicEnabling::EnablementForProfile(profile).DisallowedByAdmin());
  user_status_.user_status_code = UserStatusCode::DISABLED_BY_ADMIN;

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GlicEnabling::EnablementForProfile(profile).DisallowedByAdmin();
  }));
  EXPECT_GE(user_status_fetch_count_, 1u);
}

IN_PROC_BROWSER_TEST_P(GlicApiTestUserStatusCheckTest,
                       testMaybeRefreshUserStatusThrottled) {
  // As previous, but requests several updates (e.g., as though many errors
  // were processed around the same time). An "enabled" status is assumed as
  // otherwise the client will be unloaded.
  //
  // These expectations are a little loose, because we can't use mock time in
  // browser tests yet, but they should be sufficient to catch a total lack of
  // throttling, at least.

  Profile* profile = GetProfile();
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForProfile(profile),
      policy::EnterpriseManagementAuthority::CLOUD);
  UpdatePrimaryAccountToBeManaged(profile);

  ASSERT_FALSE(GlicEnabling::EnablementForProfile(profile).DisallowedByAdmin());
  user_status_.user_status_code = UserStatusCode::ENABLED;

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return user_status_fetch_count_ >= 2;
  })) << "There should be at least two fetches (initial and delayed)";
  {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Seconds(5));
    loop.Run();
  }
  // The client code requests 10 updates in quick succession, but the throttling
  // interval in the test parameters is set to 2 seconds. A total of 3 fetches
  // is expected (1 initial, 1 delayed, 1 at the end of the script loops). If
  // throttling is not working we will see up to 12 fetches.
  EXPECT_LE(user_status_fetch_count_, 4u);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testInitializeFails) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest({
      .params = base::Value(base::DictValue().Set("failWith", "error")),
  });
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testCloseAndOpenWhileOpening) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(OpenGlicForActiveTab());
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testReloadWebUi) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  GlicClientConnectionObserver connection_observer(instance);
  ExecuteJsTest();
  ASSERT_OK(connection_observer.WaitForConnected());
  instance->host().Reload();
  ASSERT_OK(connection_observer.WaitForDisconnected());
  ExecuteJsTest();

  ASSERT_TRUE(instance->host().IsWebClientConnected());
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testReloadDetachedRemainsResizable) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndDetach());
  GlicClientConnectionObserver connection_observer(instance);
  ExecuteJsTest();
  ASSERT_OK(connection_observer.WaitForConnected());
  ASSERT_OK(WaitUntilCanResize(true));

  instance->host().Reload();
  ASSERT_OK(connection_observer.WaitForDisconnected());
  ExecuteJsTest();
  ASSERT_OK(connection_observer.WaitForConnected());
  ASSERT_OK(WaitUntilCanResize(true));
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTest, testDoNothing) {
  ASSERT_EQ(GetTabListInterface()->GetTabCount(), 1);
  ASSERT_EQ(GetTabListInterface()->GetTab(0)->GetContents()->GetURL(),
            GetTestUrl("page.html"));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testRecordUseCounter) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(histogram_tester.WaitForBucketCount("Glic.Api.UseCounter", 1, 1));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testDefaultInvocationSource) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

// This test is only useful for platforms that support floaty.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiFloatyTest, testIsBrowserOpen) {
  ASSERT_OK(OpenGlicForActiveTabAndDetach());
  ExecuteJsTest();

  CloseMainBrowserWithIncognitoKeepAlive();

  ContinueJsTest();
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTest, testNavigateToDifferentClientPage) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  GlicClientConnectionObserver connection_observer(instance);
  ASSERT_OK(WaitForGlicClient(instance));
  ExecuteJsTest({.params = base::Value(0)});  // test run count: 0.
  ASSERT_OK(connection_observer.WaitForDisconnected());
  ASSERT_OK(WaitForGlicClient(instance));
  ExecuteJsTest({.params = base::Value(1)});  // test run count: 1.
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedOnNavigation, 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testUnallowedOriginNavigationBlocked) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  GURL initial_url = guest_contents->GetLastCommittedURL();

  GURL unallowed_url =
      embedded_test_server()->GetURL("b.com", "/test_data/page.html");

  content::TestNavigationObserver observer(guest_contents);
  ASSERT_TRUE(content::ExecJs(
      guest_contents,
      content::JsReplace("location.href = $1;", unallowed_url.spec())));
  observer.Wait();

  EXPECT_FALSE(observer.last_navigation_succeeded());
  EXPECT_EQ(initial_url, guest_contents->GetLastCommittedURL());
  // The client should still be connected, as no navigation took place.
  ASSERT_OK(WaitForGlicClient(instance));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetUserProfileInfo) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  histogram_tester.ExpectBucketCount(
      "Glic.Api.RequestCounts.GetUserProfileInfo",
      glic::mojom::GlicRequestEvent::kRequestReceived, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Api.StatusCounts.Received",
      glic::GlicHostApiRequestId::kGetUserProfileInfo, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Api.RequestHostLatency.GetUserProfileInfo", 1);
}

// Test fixture that monitors HTTP requests on the embedded HTTPS test server.
// Only testRequestHeader requires request monitoring; keeping observation
// scoped to this fixture avoids incurring monitoring overhead and cross-thread
// data race risks in unrelated tests.
class GlicApiTestWithRequestMonitor : public GlicApiTest {
 public:
  GlicApiTestWithRequestMonitor() {
    // Register the request monitor before the server starts (required by
    // EmbeddedTestServer). We only monitor the HTTPS test server since Glic
    // WebClient tests run exclusively over HTTPS.
    embedded_https_test_server().RegisterRequestMonitor(base::BindRepeating(
        &GlicApiTestWithRequestMonitor::OnHttpRequest, base::Unretained(this)));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicApiTest::SetUpCommandLine(command_line);
    // Disable Sync so SyncEngineBackend does not schedule delayed retry tasks
    // on ThreadPool that outlive TearDown() and race ~ScopedFeatureList() on
    // Android.
    command_line->AppendSwitch(syncer::kDisableSync);
  }

  // Returns a copy of observed requests. Requests are appended on the
  // EmbeddedTestServer's IO thread and read on the test's main UI thread, so
  // access is synchronized with a lock to prevent data races.
  std::vector<net::test_server::HttpRequest> requests() const {
    base::AutoLock auto_lock(lock_);
    return requests_;
  }

 private:
  void OnHttpRequest(const net::test_server::HttpRequest& request) {
    base::AutoLock auto_lock(lock_);
    requests_.push_back(request);
  }

  mutable base::Lock lock_;
  std::vector<net::test_server::HttpRequest> requests_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithRequestMonitor, testRequestHeader) {
  ASSERT_OK(OpenGlicForActiveTab());
  const GURL cross_origin_rpc_url =
      embedded_https_test_server().GetURL("b.com", "/fake-rpc/cors");
  base::ListValue rpc_urls;
  rpc_urls.Append("/fake-rpc");
  rpc_urls.Append(cross_origin_rpc_url.spec());
  ExecuteJsTest({.params = base::Value(
                     base::DictValue().Set("rpcUrls", std::move(rpc_urls)))});

  auto base_header_matcher = testing::AllOf(
      testing::Contains(testing::Pair(testing::StrCaseEq("x-glic"), "1")),
      testing::Contains(testing::Pair(
          testing::StrCaseEq("x-glic-chrome-channel"),
          testing::AnyOf("unknown", "canary", "dev", "beta", "stable"))),
      testing::Contains(
          testing::Pair(testing::StrCaseEq("x-glic-chrome-version"),
                        version_info::GetVersionNumber())),
      testing::Not(testing::Contains(
          testing::Key(testing::StrCaseEq("x-glic-onboarding-arm")))));

  const std::vector<net::test_server::HttpRequest> captured_requests =
      requests();
  auto find_request = [&](std::string_view path) {
    return base::LinearFindIf(captured_requests, [&](const auto& request) {
      return request.GetURL().GetPath() == path &&
             request.method == net::test_server::METHOD_GET;
    });
  };

  auto check_headers = [&](const net::test_server::HttpRequest* request) {
    ASSERT_TRUE(request);
    EXPECT_THAT(request->headers, base_header_matcher);
    if (GetParam().enable_ssr) {
      EXPECT_THAT(
          request->headers,
          testing::Contains(testing::Pair(
              testing::StrCaseEq("x-glic-onboarding-completed"), "true")));
    } else {
      EXPECT_THAT(request->headers,
                  testing::Not(testing::Contains(testing::Key(
                      testing::StrCaseEq("x-glic-onboarding-completed")))));
    }
  };

  check_headers(find_request(GetGuestURL().GetPath()));
  check_headers(find_request("/fake-rpc"));
  check_headers(find_request("/fake-rpc/cors"));
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithRequestMonitor,
                       testRequestHeaderFreNotStarted) {
  service()->enabling().SetCompletedFre(prefs::FreStatus::kNotStarted);
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  auto base_header_matcher = testing::AllOf(
      testing::Contains(testing::Pair(testing::StrCaseEq("x-glic"), "1")),
      testing::Contains(testing::Pair(
          testing::StrCaseEq("x-glic-chrome-channel"),
          testing::AnyOf("unknown", "canary", "dev", "beta", "stable"))),
      testing::Contains(
          testing::Pair(testing::StrCaseEq("x-glic-chrome-version"),
                        version_info::GetVersionNumber())));

  const std::vector<net::test_server::HttpRequest> captured_requests =
      requests();
  auto find_request = [&](std::string_view path) {
    return base::LinearFindIf(captured_requests, [&](const auto& request) {
      return request.GetURL().GetPath() == path &&
             request.method == net::test_server::METHOD_GET;
    });
  };

  auto* main_request = find_request(GetGuestURL().GetPath());
  ASSERT_TRUE(main_request);
  EXPECT_THAT(main_request->headers, base_header_matcher);
  if (GetParam().enable_fre_ssr) {
    EXPECT_THAT(
        main_request->headers,
        testing::AllOf(
            testing::Contains(testing::Pair(
                testing::StrCaseEq("x-glic-onboarding-completed"), "false")),
            testing::Contains(testing::Pair(
                testing::StrCaseEq("x-glic-onboarding-arm"), "2"))));
  } else {
    EXPECT_THAT(
        main_request->headers,
        testing::AllOf(testing::Not(testing::Contains(testing::Key(
                           testing::StrCaseEq("x-glic-onboarding-completed")))),
                       testing::Not(testing::Contains(testing::Key(
                           testing::StrCaseEq("x-glic-onboarding-arm"))))));
  }
}

IN_PROC_BROWSER_TEST_P(GlicApiActorTest, testDialogResponseCallOrder) {
  ASSERT_OK(OpenGlicForActiveTab());
  auto* actor_service = actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);

  base::test::TestFuture<actor::TaskId> task_created;
  base::CallbackListSubscription subscription =
      actor_service->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](actor::ActorTask& task) {
            if (task.GetState() == actor::ActorTask::State::kCreated) {
              task_created.SetValue(task.id());
            }
          }));

  // Client side subscribes to the observable returned from
  // selectUserConfirmationDialogRequestHandler and it creates an actor task.
  ExecuteJsTest();

  // Wait for the task to be created. Put it in an interrupted state.
  actor::ActorTask* task = actor_service->GetTask(task_created.Get());
  ASSERT_TRUE(task);

  task->Interrupt();
  ASSERT_EQ(task->GetState(), actor::ActorTask::State::kWaitingOnUser);

  // Request a user dialog to show and record the state of the task when the
  // response from it is received.
  base::test::TestFuture<actor::ActorTask::State>
      state_when_dialog_response_received;
  GetOnlyGlicInstance()
      ->GetActorTaskManager()
      ->GetClientSessionForTesting()
      ->RequestToShowUserConfirmationDialog(
          task->id(), url::Origin(), /*for_sensitive_origin=*/false,
          base::BindLambdaForTesting(
              [&](actor::webui::mojom::UserConfirmationDialogResponsePtr) {
                state_when_dialog_response_received.SetValue(task->GetState());
              }));

  // The client side will respond to the dialog then uninterrupt the task.
  // Ensure the dialog response is received before the task has been
  // uninterrupted.
  ContinueJsTest();

  EXPECT_EQ(state_when_dialog_response_received.Get(),
            actor::ActorTask::State::kWaitingOnUser);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testPopupOpens) {
  ASSERT_OK(OpenGlicForActiveTab());
  content::RenderFrameHost* guest_rfh = FindGlicGuestMainFrame();
  ASSERT_TRUE(guest_rfh);
  EXPECT_EQ(GetPopupCount(), 0);
  InitiatorCapturingNavigationObserver observer(
      GURL("https://www.chromium.org"));
  observer.WatchExistingWebContents();
  observer.StartWatchingNewWebContents();
  BrowserCreatedWaiter popup_waiter;
  ExecuteJsTest();
  BrowserWindowInterface* popup = popup_waiter.Wait();
  ASSERT_TRUE(popup);
  EXPECT_EQ(popup->GetType(), BrowserWindowInterface::TYPE_POPUP);
  observer.Wait();
  EXPECT_EQ(GetPopupCount(), 1);
  EXPECT_TRUE(observer.last_is_renderer_initiated());
  EXPECT_EQ(observer.last_initiator_origin(),
            guest_rfh->GetLastCommittedOrigin());
  EXPECT_EQ(observer.last_initiator_frame_token(), guest_rfh->GetFrameToken());
  EXPECT_EQ(observer.last_initiator_process_id(),
            guest_rfh->GetProcess()->GetID());
  EXPECT_TRUE(observer.last_has_initiator_navigation_state());
  content::WebContents* new_contents = observer.last_navigated_web_contents();
  ASSERT_TRUE(new_contents);
  EXPECT_FALSE(new_contents->HasOpener());
  EXPECT_FALSE(guest_rfh->GetSiteInstance()->IsRelatedSiteInstance(
      new_contents->GetPrimaryMainFrame()->GetSiteInstance()));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testWindowOpenOpensTab) {
  ASSERT_OK(OpenGlicForActiveTab());
  content::RenderFrameHost* guest_rfh = FindGlicGuestMainFrame();
  ASSERT_TRUE(guest_rfh);
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);
  InitiatorCapturingNavigationObserver observer(
      GURL("https://www.chromium.org"));
  observer.WatchExistingWebContents();
  observer.StartWatchingNewWebContents();
  ExecuteJsTest();
  observer.Wait();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetTabListInterface()->GetTabCount() == 2; }));
  EXPECT_EQ(
      GetTabListInterface()->GetActiveTab()->GetContents()->GetVisibleURL(),
      GURL("https://www.chromium.org"));
  EXPECT_TRUE(observer.last_is_renderer_initiated());
  EXPECT_EQ(observer.last_initiator_origin(),
            guest_rfh->GetLastCommittedOrigin());
  EXPECT_EQ(observer.last_initiator_frame_token(), guest_rfh->GetFrameToken());
  EXPECT_EQ(observer.last_initiator_process_id(),
            guest_rfh->GetProcess()->GetID());
  EXPECT_TRUE(observer.last_has_initiator_navigation_state());
  content::WebContents* new_contents = observer.last_navigated_web_contents();
  ASSERT_TRUE(new_contents);
  EXPECT_FALSE(new_contents->HasOpener());
  EXPECT_FALSE(guest_rfh->GetSiteInstance()->IsRelatedSiteInstance(
      new_contents->GetPrimaryMainFrame()->GetSiteInstance()));
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testCtrlClickLinkOpensTab) {
  ASSERT_OK(OpenGlicForActiveTab());
  content::RenderFrameHost* guest_rfh = FindGlicGuestMainFrame();
  ASSERT_TRUE(guest_rfh);
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), 1);
  // Ctrl+Click in the main frame consumes transient user activation in Blink's
  // `FrameLoader::StartNavigation()` before sending `FrameHost::OpenURL`, so
  // `PrivilegedWebContents::OpenURLFromTab()` falls back to a real
  // browser-side user interaction (which synthetic `dispatchEvent(new
  // MouseEvent(...))` inside `ExecuteJsTest()` does not produce).
  SimulateGuestUserInteraction();
  InitiatorCapturingNavigationObserver observer(
      GURL("https://www.chromium.org"));
  observer.WatchExistingWebContents();
  observer.StartWatchingNewWebContents();
  ExecuteJsTest();
  observer.Wait();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetTabListInterface()->GetTabCount() == 2; }));
  EXPECT_EQ(
      GetTabListInterface()->GetActiveTab()->GetContents()->GetVisibleURL(),
      GURL("https://www.chromium.org"));
  EXPECT_TRUE(observer.last_is_renderer_initiated());
  EXPECT_EQ(observer.last_initiator_origin(),
            guest_rfh->GetLastCommittedOrigin());
  EXPECT_EQ(observer.last_initiator_frame_token(), guest_rfh->GetFrameToken());
  EXPECT_EQ(observer.last_initiator_process_id(),
            guest_rfh->GetProcess()->GetID());
  EXPECT_TRUE(observer.last_has_initiator_navigation_state());
  content::WebContents* new_contents = observer.last_navigated_web_contents();
  ASSERT_TRUE(new_contents);
  EXPECT_FALSE(new_contents->HasOpener());
  EXPECT_FALSE(guest_rfh->GetSiteInstance()->IsRelatedSiteInstance(
      new_contents->GetPrimaryMainFrame()->GetSiteInstance()));
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testOpenGlicSettingsPage) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(
      RunUntilEqual([&]() { return GetTabListInterface()->GetTabCount(); }, 2));
  EXPECT_EQ(
      GetTabListInterface()->GetActiveTab()->GetContents()->GetVisibleURL(),
      chrome::GetSettingsUrl(IsGeic() ? chrome::kGlicEnterpriseSettingsSubpage
                                      : chrome::kGlicSettingsSubpage));
  histogram_tester.ExpectTotalCount(
      "Glic.Api.RequestHostLatency.OpenGlicSettingsPage", 0);
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testOpenPasswordManagerSettingsPage) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(
      RunUntilEqual([&]() { return GetTabListInterface()->GetTabCount(); }, 2));
  const GURL settings_url =
      base::FeatureList::IsEnabled(features::kFedCmEmbedderInitiatedLogin)
          ? chrome::GetSettingsUrl(chrome::kGlicLoginSettingsSubpage)
          : GURL(GetGooglePasswordManagerSubPageURLStr());
  EXPECT_EQ(
      GetTabListInterface()->GetActiveTab()->GetContents()->GetVisibleURL(),
      settings_url);
}
#endif

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testOpenContactInfoSettingsPage) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(
      RunUntilEqual([&]() { return GetTabListInterface()->GetTabCount(); }, 2));
  EXPECT_EQ(
      GetTabListInterface()->GetActiveTab()->GetContents()->GetVisibleURL(),
      chrome::GetSettingsUrl(chrome::kContactInfoSubPage));
}
#endif

IN_PROC_BROWSER_TEST_P(GlicApiTest, testClosedCaptioning) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testRefreshSignInCookies) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiConsumerAuthTest, testSignInPauseState) {
  ASSERT_OK(OpenGlicForActiveTab());
  // Check that Glic web client is open and can retrieve the user's info.
  ExecuteJsTest();

  // Pause the sign-in.
  auto* const identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  // Invalidating account credentials transitions Glic to the kSignIn error
  // panel on the overlay WebUI.
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testInvoke) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient());
  auto options = mojom::InvokeOptions::New();
  options->invocation_source = mojom::InvocationSource::kTopChromeButton;
  instance->host().GetPrimaryWebClient()->Invoke(std::move(options),
                                                 base::DoNothing());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testInvokeWithCaptureRegionHandoff) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient());
  auto options = mojom::InvokeOptions::New();
  options->invocation_source = mojom::InvocationSource::kCaptureRegionHotkey;
  options->payload = mojom::InvocationPayload::NewCaptureRegion(
      mojom::CaptureRegionPayload::New(/*capture_region_handoff=*/true));
  instance->host().GetPrimaryWebClient()->Invoke(std::move(options),
                                                 base::DoNothing());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetContextFromFocusedTabWithIframe) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/browser_tests/test_iframe.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testProcessCounterAbuseVerdict) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  content::WebContents* active_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();

  // Wait for the Safe Browsing interstitial to appear.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return chrome_browser_interstitials::IsShowingInterstitial(active_contents);
  }));

  histogram_tester.ExpectUniqueSample(
      "Glic.Api.ProcessCounterAbuseVerdict.Result",
      static_cast<int>(glic::GlicProcessCounterAbuseVerdictResult::kSuccess),
      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Api.ProcessCounterAbuseVerdict.ThreatType",
      static_cast<int>(glic::mojom::SbThreatType::kSocialEngineering), 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testProcessCounterAbuseVerdictWhenSafeBrowsingDisabled) {
  glic::GlicHistogramTester histogram_tester;
  GetBrowser()->GetProfile()->GetPrefs()->SetBoolean(
      ::prefs::kSafeBrowsingEnabled, false);
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  content::WebContents* active_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();
  EXPECT_FALSE(
      chrome_browser_interstitials::IsShowingInterstitial(active_contents));
  histogram_tester.ExpectTotalCount(
      "Glic.Api.ProcessCounterAbuseVerdict.Result", 0);
}

IN_PROC_BROWSER_TEST_P(
    GlicApiTest,
    testProcessCounterAbuseVerdictWhenUrlAllowlistedByPolicy) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  content::WebContents* active_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();
  base::ListValue allowlist;
  allowlist.Append(active_contents->GetVisibleURL().host());
  GetBrowser()->GetProfile()->GetPrefs()->SetList(
      ::prefs::kSafeBrowsingAllowlistDomains, std::move(allowlist));

  ExecuteJsTest();

  // Wait for GlicPageHandler::ProcessCounterAbuseVerdict to run and record the
  // verdict.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.Api.ProcessCounterAbuseVerdict.Result",
               static_cast<int>(glic::GlicProcessCounterAbuseVerdictResult::
                                    kInterstitialSkippedAllowlist)) == 1;
  }));

  EXPECT_FALSE(
      chrome_browser_interstitials::IsShowingInterstitial(active_contents));
  histogram_tester.ExpectUniqueSample(
      "Glic.Api.ProcessCounterAbuseVerdict.Result",
      static_cast<int>(glic::GlicProcessCounterAbuseVerdictResult::
                           kInterstitialSkippedAllowlist),
      1);
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

IN_PROC_BROWSER_TEST_P(GlicApiTest, testReportScriptToolRejections) {
  class ScopedAuditsClient : public content::TestDevToolsProtocolClient {
   public:
    explicit ScopedAuditsClient(content::WebContents* contents) {
      AttachToWebContents(contents);
      SendCommandSync("Audits.enable");
    }
    ~ScopedAuditsClient() override { DetachProtocolClient(); }

    bool HasWebMCPRejectionIssue() const {
      return HasExistingNotificationMatching([](const base::DictValue& n) {
        return n.FindStr("method") == "Audits.issueAdded" &&
               n.FindStrByDottedPath("params.issue.code") ==
                   "WebMCPToolRejectionIssue";
      });
    }
  };

  glic::GlicHistogramTester histogram_tester;

  ASSERT_OK(OpenGlicForActiveTab());
  content::WebContents* active_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();
  content::RenderFrameHost* active_rfh = active_contents->GetPrimaryMainFrame();
  std::optional<std::string> document_id =
      optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
          active_rfh->GetGlobalFrameToken());
  ASSERT_TRUE(document_id.has_value());
  const std::string active_frame_id =
      active_rfh->GetDevToolsFrameToken().ToString();

  ScopedAuditsClient devtools_client(active_contents);

  base::DictValue params;
  params.Set("tabId", base::NumberToString(GetTabId(active_contents)));
  params.Set("documentId", *document_id);

  ExecuteJsTest({.params = base::Value(std::move(params))});

  auto is_webmcp_rejection_issue = [](const base::DictValue& notification) {
    return notification.FindStrByDottedPath("issue.code") ==
           "WebMCPToolRejectionIssue";
  };
  auto expect_issue = [&](std::string_view expected_reason,
                          base::ListValue expected_tool_names) {
    base::DictValue notification = devtools_client.WaitForMatchingNotification(
        "Audits.issueAdded", base::BindRepeating(is_webmcp_rejection_issue));
    EXPECT_EQ(notification.FindStrByDottedPath(
                  "issue.details.webMCPToolRejectionIssueDetails.reason"),
              expected_reason);
    EXPECT_EQ(notification.FindStrByDottedPath(
                  "issue.details.webMCPToolRejectionIssueDetails.frameId"),
              active_frame_id);
    const base::ListValue* tool_names = notification.FindListByDottedPath(
        "issue.details.webMCPToolRejectionIssueDetails.toolNames");
    ASSERT_TRUE(tool_names);
    EXPECT_EQ(*tool_names, expected_tool_names);
  };

  expect_issue("Security",
               base::ListValue().Append("bookFlight").Append("cancelOrder"));
  expect_issue("Quality", base::ListValue().Append("searchCatalog"));
  expect_issue("Throttling", base::ListValue().Append("submitOrder"));
  expect_issue("Unspecified", base::ListValue().Append("unspecifiedTool"));
  expect_issue("Unspecified", base::ListValue().Append("unknownReasonTool"));
  expect_issue("ScanPending", base::ListValue().Append("checkStatus"));
  expect_issue("Security", base::ListValue().Append("checkStatus"));
  histogram_tester.ExpectBucketCount(
      "Glic.Api.RequestCounts.ReportScriptToolRejections",
      mojom::GlicRequestEvent::kRequestReceived, 2);
  EXPECT_FALSE(devtools_client.HasWebMCPRejectionIssue());
}

// TODO(harringtond): Flaky on windows.
// TODO(b/508340871): Re-enable on Android. Failing because something pops up
// and suppresses the bottom sheet.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
#define MAYBE_testInvocationSource DISABLED_testInvocationSource
#else
#define MAYBE_testInvocationSource testInvocationSource
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testInvocationSource) {
  for (const auto source : {
           mojom::InvocationSource::kOsHotkey,
           mojom::InvocationSource::kOsButton,
           mojom::InvocationSource::kNudge,
       }) {
    // Close Glic if it exists.
    auto* instance = GetOnlyGlicInstance();
    if (instance) {
      CloseAllEmbeddersAndPreventDeletion(instance);
      ASSERT_OK(WaitForGlicClose());
    }

    // Toggle Glic from source.
    coordinator().Toggle(GetBrowser(), /*prevent_close=*/false,
                         /*source=*/source);

    ASSERT_OK(WaitForGlicOpen());

    ExecuteJsTest({.params = base::Value(static_cast<int>(source))});
  }
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_testFaviconLoadsWithGetTabById \
  DISABLED_testFaviconLoadsWithGetTabById
#else
#define MAYBE_testFaviconLoadsWithGetTabById testFaviconLoadsWithGetTabById
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput,
                       MAYBE_testFaviconLoadsWithGetTabById) {
  auto* tab_0_contents = GetTabListInterface()->GetTab(0)->GetContents();
  ASSERT_TRUE(content::NavigateToURL(tab_0_contents, GetTestUrl("page.html")));
  GetTabListInterface()->OpenTab(GetTestUrl("page2.html"), -1);

  ASSERT_OK(OpenGlicForActiveTab());
  GetOnlyGlicInstance()->GetSharingManagerInternal().PinTabs(
      {GetTabListInterface()->GetTab(0)->GetHandle(),
       GetTabListInterface()->GetTab(1)->GetHandle()});
  ExecuteJsTest();
}

// Note: Win-ASAN is flaky.
#if BUILDFLAG(IS_WIN) && defined(ADDRESS_SANITIZER)
#define MAYBE_testGetContextFromFocusedTabWithAllRequestedData \
  DISABLED_testGetContextFromFocusedTabWithAllRequestedData
#else
#define MAYBE_testGetContextFromFocusedTabWithAllRequestedData \
  testGetContextFromFocusedTabWithAllRequestedData
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput,
                       MAYBE_testGetContextFromFocusedTabWithAllRequestedData) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0,
              embedded_test_server()->GetURL("/glic/browser_tests/test.html"));
  ASSERT_OK(OpenGlicForActiveTab());
  glic::GlicHistogramTester histogram_tester;
  ExecuteJsTest();

  // No error should be logged to the text histogram.
  histogram_tester.ExpectTotalCount(
      "Glic.Api.GetContextFromFocusedTab.Error.Text", 0);
}

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
IN_PROC_BROWSER_TEST_P(
    GlicApiTestWithPixelOutput,
    testGetContextFromTabOmitsScreenshotWhenBlockedByDataControls) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  const GURL url =
      embedded_test_server()->GetURL("/glic/browser_tests/test.html");
  NavigateTab(*tab0, url);
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  instance->GetSharingManagerInternal().PinTabs({tab0->GetHandle()});

  data_controls::SetDataControls(GetProfile()->GetPrefs(), {R"({
    "sources": {
      "urls": ["127.0.0.1"]
    },
    "restrictions": [
      {"class": "SCREENSHOT", "level": "BLOCK"}
    ]
  })"});

  auto options = mojom::TabContextOptions::New();
  options->inner_text = true;
  options->inner_text_bytes_limit = 1000;
  options->viewport_screenshot = true;
  options->annotated_page_content = true;

  base::test::TestFuture<GlicGetContextResult> future;
  instance->GetSharingManagerInternal().GetContextFromTab(
      tab0->GetHandle(), *options, future.GetCallback());
  GlicGetContextResult result = future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result.value()->is_tab_context());
  const auto& tab_context = result.value()->get_tab_context();
  ASSERT_TRUE(tab_context->web_page_data);
  ASSERT_TRUE(tab_context->web_page_data->main_document);
  EXPECT_FALSE(tab_context->web_page_data->main_document->inner_text.empty());
  ASSERT_TRUE(tab_context->annotated_page_data);
  ASSERT_TRUE(
      tab_context->annotated_page_data->annotated_page_content.has_value());
  auto apc = tab_context->annotated_page_data->annotated_page_content
                 ->As<optimization_guide::proto::AnnotatedPageContent>();
  ASSERT_TRUE(apc.has_value());
  EXPECT_FALSE(apc->gemini_in_chrome_page_metadata().has_screenshot_info());
  EXPECT_FALSE(tab_context->viewport_screenshot);
  EXPECT_FALSE(tab_context->screenshot_info.has_value());

  // Also verify that if a screenshot policy block takes effect while
  // `GetContextFromTab` is already in flight, `PageContextFetcher` strips
  // both `viewport_screenshot` and `screenshot_info` metadata.
  data_controls::SetDataControls(GetProfile()->GetPrefs(), {});
  base::test::TestFuture<GlicGetContextResult> mid_fetch_future;
  instance->GetSharingManagerInternal().GetContextFromTab(
      tab0->GetHandle(), *options, mid_fetch_future.GetCallback());
  data_controls::SetDataControls(GetProfile()->GetPrefs(), {R"({
    "sources": {
      "urls": ["127.0.0.1"]
    },
    "restrictions": [
      {"class": "SCREENSHOT", "level": "BLOCK"}
    ]
  })"});
  GlicGetContextResult mid_fetch_result = mid_fetch_future.Take();
  ASSERT_TRUE(mid_fetch_result.has_value());
  ASSERT_TRUE(mid_fetch_result.value()->is_tab_context());
  const auto& mid_fetch_context = mid_fetch_result.value()->get_tab_context();
  EXPECT_TRUE(mid_fetch_context->web_page_data);
  ASSERT_TRUE(mid_fetch_context->annotated_page_data);
  ASSERT_TRUE(mid_fetch_context->annotated_page_data->annotated_page_content
                  .has_value());
  auto mid_fetch_apc =
      mid_fetch_context->annotated_page_data->annotated_page_content
          ->As<optimization_guide::proto::AnnotatedPageContent>();
  ASSERT_TRUE(mid_fetch_apc.has_value());
  EXPECT_FALSE(
      mid_fetch_apc->gemini_in_chrome_page_metadata().has_screenshot_info());
  EXPECT_FALSE(mid_fetch_context->viewport_screenshot);
  EXPECT_FALSE(mid_fetch_context->screenshot_info.has_value());
}
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput,
                       testFaviconLoadsWithGetTabFaviconById) {
  auto* tab_0_contents = GetTabListInterface()->GetTab(0)->GetContents();
  ASSERT_TRUE(content::NavigateToURL(tab_0_contents, GetTestUrl("page.html")));

  GetTabListInterface()->OpenTab(GetTestUrl("page2.html"), -1);

  ASSERT_OK(OpenGlicForActiveTab());
  GetOnlyGlicInstance()->GetSharingManagerInternal().PinTabs(
      {GetTabListInterface()->GetTab(0)->GetHandle(),
       GetTabListInterface()->GetTab(1)->GetHandle()});
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput, testFaviconIsUpdated) {
  ASSERT_OK(OpenGlicForActiveTab());

  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput, testFaviconIsRemoved) {
  ASSERT_OK(OpenGlicForActiveTab());

  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput,
                       testFaviconIsOmittedWithClientCapabilities) {
  ASSERT_OK(OpenGlicForActiveTab());
  GetOnlyGlicInstance()->GetSharingManagerInternal().PinTabs(
      {GetTabListInterface()->GetActiveTab()->GetHandle()});
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput,
                       testTabFaviconObserverLifecycleAndCleanup) {
  ASSERT_OK(OpenGlicForActiveTab());
  GetOnlyGlicInstance()->GetSharingManagerInternal().PinTabs(
      {GetTabListInterface()->GetActiveTab()->GetHandle()});
  tabs::TabHandle active_tab_handle =
      GetTabListInterface()->GetActiveTab()->GetHandle();

  EXPECT_FALSE(service()->tab_favicon_observer().HasTabObserverForTesting(
      active_tab_handle));

  ExecuteJsTest();

  // Wait for the subscription Mojo message to be processed.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service()->tab_favicon_observer().HasTabObserverForTesting(
        active_tab_handle);
  }));

  ContinueJsTest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    service()->tab_favicon_observer().FireCleanupTimerForTesting();
    return !service()->tab_favicon_observer().HasTabObserverForTesting(
        active_tab_handle);
  }));
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput,
                       testTabFaviconObserverTabWillClose) {
  auto* tab_0_contents = GetTabListInterface()->GetTab(0)->GetContents();
  ASSERT_TRUE(content::NavigateToURL(tab_0_contents, GetTestUrl("page.html")));
  tabs::TabInterface* second_tab =
      GetTabListInterface()->OpenTab(GetTestUrl("page2.html"), -1);
  tabs::TabHandle second_tab_handle = second_tab->GetHandle();

  ASSERT_OK(OpenGlicForActiveTab());
  GetOnlyGlicInstance()->GetSharingManagerInternal().PinTabs(
      {second_tab_handle});

  ExecuteJsTest();

  // Wait for the subscription Mojo message to be processed.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service()->tab_favicon_observer().HasTabObserverForTesting(
        second_tab_handle);
  }));

  GetTabListInterface()->CloseTab(second_tab_handle);

  EXPECT_FALSE(service()->tab_favicon_observer().HasTabObserverForTesting(
      second_tab_handle));
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_testAndroidFaviconUpdatedViaObserver \
  testAndroidFaviconUpdatedViaObserver
#else
#define MAYBE_testAndroidFaviconUpdatedViaObserver \
  DISABLED_testAndroidFaviconUpdatedViaObserver
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTestWithPixelOutput,
                       MAYBE_testAndroidFaviconUpdatedViaObserver) {
#if BUILDFLAG(IS_ANDROID)
  ASSERT_OK(OpenGlicForActiveTab());
  GetOnlyGlicInstance()->GetSharingManagerInternal().PinTabs(
      {GetTabListInterface()->GetActiveTab()->GetHandle()});

  ExecuteJsTest();

  auto* observer =
      service()->tab_favicon_observer().GetTabFaviconObserverForTesting(
          GetTabListInterface()->GetActiveTab()->GetHandle());
  ASSERT_TRUE(observer);

  SkBitmap red_bitmap;
  red_bitmap.allocN32Pixels(16, 16);
  red_bitmap.eraseColor(SK_ColorRED);
  observer->OnFaviconUpdated(red_bitmap);

  ContinueJsTest();
#else
  GTEST_SKIP() << "Android-only test";
#endif
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testInvokeWaitsForNotifyPanelWillOpen) {
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};
  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options));

  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testInvokeWithActuationSurface) {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);
  actor::ScopedHeadlessActorSurface headless_surface =
      actor_service->CreateHeadlessActorSurface();

  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};
  options.target.actuation_target = headless_surface.actor_surface_handle();
  coordinator().Invoke(std::move(options));

  // The client must receive the headless surface ID instead of the tab ID.
  ExecuteJsTest({.params = base::Value(base::NumberToString(
                     headless_surface.actor_surface_handle().raw_value()))});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testInvokeWithTargetSurfaceSendsTabSurfaceId) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = DefaultSurface{tab->GetBrowserWindowInterface()};
  options.target.actuation_target = mojom::ActuationTarget::kTargetSurface;
  coordinator().Invoke(std::move(options));

  // Without an explicit actor surface, the client must receive the invoked
  // tab's surface ID.
  ExecuteJsTest(
      {.params = base::Value(base::NumberToString(
           actor::ActorSurfaceHandle::From(tab->GetHandle()).raw_value()))});
}

IN_PROC_BROWSER_TEST_P(GlicApiExperimentalTriggeringTest,
                       testGetExperimentalTriggeringUpdates) {
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};

  mojo::PendingRemote<mojom::ExperimentalTriggeringUpdatesHandler> remote;
  base::RunLoop run_loop;
  TestExperimentalTriggeringUpdatesHandler handler(
      remote.InitWithNewPipeAndPassReceiver(),
      base::BindRepeating(
          [](base::RepeatingClosure quit_closure,
             mojom::SubscriberObservationType observation) {
            if (observation == mojom::SubscriberObservationType::kComplete) {
              quit_closure.Run();
            }
          },
          run_loop.QuitClosure()));

  ExecuteJsTest();
  base::test::TestFuture<bool> future;
  GetOnlyGlicInstance()
      ->GetExperimentalTriggeringManager()
      ->GetExperimentalTriggeringUpdates(std::move(remote),
                                         future.GetCallback());
  ContinueJsTest();

  run_loop.Run();
  EXPECT_TRUE(future.Get());

  auto update = handler.GetUpdate();
  ASSERT_TRUE(update);
  EXPECT_EQ(update->type,
            mojom::ExperimentalTriggeringUpdateType::kTerminalCompletion);
  EXPECT_EQ(update->data, "");
  EXPECT_EQ(handler.GetObservation(),
            mojom::SubscriberObservationType::kComplete);
}

IN_PROC_BROWSER_TEST_P(GlicApiExperimentalTriggeringTest,
                       testGetExperimentalTriggeringUpdatesError) {
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};

  mojo::PendingRemote<mojom::ExperimentalTriggeringUpdatesHandler> remote;
  base::RunLoop run_loop;
  TestExperimentalTriggeringUpdatesHandler handler(
      remote.InitWithNewPipeAndPassReceiver(),
      base::BindRepeating(
          [](base::RepeatingClosure quit_closure,
             mojom::SubscriberObservationType observation) {
            if (observation == mojom::SubscriberObservationType::kError) {
              quit_closure.Run();
            }
          },
          run_loop.QuitClosure()));

  ExecuteJsTest();
  base::test::TestFuture<bool> future;
  GetOnlyGlicInstance()
      ->GetExperimentalTriggeringManager()
      ->GetExperimentalTriggeringUpdates(std::move(remote),
                                         future.GetCallback());
  ContinueJsTest();

  run_loop.Run();
  EXPECT_TRUE(future.Get());

  EXPECT_EQ(handler.GetObservation(), mojom::SubscriberObservationType::kError);
}

IN_PROC_BROWSER_TEST_P(GlicApiMultiProfileTest, testPageMetadataCrossProfile) {
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC)
  GTEST_SKIP() << "Multi-profile tests only supported on Desktop";
#endif
  ASSERT_OK(OpenGlicForActiveTab());
  BrowserWindowInterface* other_browser = CreateBrowserWithNewProfile();
  ASSERT_TRUE(other_browser);
  ASSERT_TRUE(content::NavigateToURL(
      TabListInterface::From(other_browser)->GetActiveTab()->GetContents(),
      GetTestUrl("page.html")));
  auto other_tab_handle =
      TabListInterface::From(other_browser)->GetTab(0)->GetHandle();
  ExecuteJsTest({.params = base::Value(GlicTabId(other_tab_handle))});
}

IN_PROC_BROWSER_TEST_P(GlicApiMultiProfileTest, testTabDataCrossProfile) {
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC)
  GTEST_SKIP() << "Multi-profile tests only supported on Desktop";
#endif
  ASSERT_OK(OpenGlicForActiveTab());
  BrowserWindowInterface* other_browser = CreateBrowserWithNewProfile();
  ASSERT_TRUE(other_browser);
  ASSERT_TRUE(content::NavigateToURL(
      TabListInterface::From(other_browser)->GetActiveTab()->GetContents(),
      GetTestUrl("page.html")));
  auto other_tab_handle =
      TabListInterface::From(other_browser)->GetTab(0)->GetHandle();
  ExecuteJsTest({.params = base::Value(GlicTabId(other_tab_handle))});
}

IN_PROC_BROWSER_TEST_P(GlicApiMultiProfileTest, testTabFaviconCrossProfile) {
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC)
  GTEST_SKIP() << "Multi-profile tests only supported on Desktop";
#endif
  ASSERT_OK(OpenGlicForActiveTab());
  BrowserWindowInterface* other_browser = CreateBrowserWithNewProfile();
  ASSERT_TRUE(other_browser);
  ASSERT_TRUE(content::NavigateToURL(
      TabListInterface::From(other_browser)->GetActiveTab()->GetContents(),
      GetTestUrl("page.html")));
  auto other_tab_handle =
      TabListInterface::From(other_browser)->GetTab(0)->GetHandle();
  ExecuteJsTest({.params = base::Value(GlicTabId(other_tab_handle))});
}

IN_PROC_BROWSER_TEST_P(GlicApiMultiProfileActorTest,
                       testGetContextCrossProfile) {
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC)
  GTEST_SKIP() << "Multi-profile tests only supported on Desktop";
#endif
  ASSERT_OK(OpenGlicForActiveTab());
  BrowserWindowInterface* other_browser = CreateBrowserWithNewProfile();
  ASSERT_TRUE(other_browser);
  ASSERT_TRUE(content::NavigateToURL(
      TabListInterface::From(other_browser)->GetActiveTab()->GetContents(),
      GetTestUrl("page.html")));
  auto other_tab_handle =
      TabListInterface::From(other_browser)->GetTab(0)->GetHandle();
  ExecuteJsTest({.params = base::Value(GlicTabId(other_tab_handle))});
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithWebContentsWarming,
                       testWebClientReadyOnFullLoad) {
  ASSERT_TRUE(
      coordinator().GetWebContentsWarmingPoolForTesting().MaybeStartWarming(
          GlicWarmingTrigger::kStartup));
  ASSERT_OK(RunUntilNotNull([&]() {
    return coordinator()
        .GetWebContentsWarmingPoolForTesting()
        .GetWarmedContainerForTesting();
  }));
  // Opening the glic window will trigger the bootstrap, allowing the web client
  // to connect.
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(WaitForGlicClient());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPageMetadata) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPageMetadataInvalidTabId) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPageMetadataEmptyNames) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPageMetadataMultipleSubscriptions) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPageMetadataUpdates) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTestWebAuthnInWarmedGuest,
                       testWebAuthnInWarmedGuestCrash) {
  // 1. Set up a virtual authenticator so WebAuthn discovery finds a security
  // key.
  auto virtual_device_factory =
      std::make_unique<device::test::VirtualFidoDeviceFactory>();
  content::ScopedAuthenticatorEnvironmentForTesting auth_env(
      std::move(virtual_device_factory));

  base::RunLoop run_loop;
  WebAuthnDialogObserver dialog_observer(run_loop.QuitClosure());

  // 2. Take a container from the warming pool to start preloading.
  // When the guest loads, WebAuthnWarmingTest::setUpClient navigates to
  // localhost and invokes navigator.credentials.get. In unpatched code, this
  // crashes in constrained_window::CreateWebModalDialogViews because the warmed
  // guest has a WebContentsModalDialogManager but no delegate attached.
  auto container =
      coordinator().GetWebContentsWarmingPoolForTesting().TakeContainer();
  ASSERT_TRUE(container);

  // Spin the run loop until WebAuthn flow reaches the UI step (UIShown),
  // verifying it handles the missing modal dialog delegate without crashing.
  run_loop.Run();

  EXPECT_TRUE(dialog_observer.ui_shown());
  EXPECT_FALSE(web_modal::WebContentsModalDialogManager::FromWebContents(
      container->guest_contents_manager().web_client_contents()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPageMetadataOnNavigation) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testGetPageMetadataResubscribeAfterNavigation) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetPageMetadataWebContentsChanged) {
  // Navigate the first tab.
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));

  ASSERT_OK(OpenGlicForActiveTab());

  // Runs the JS test until the first `advanceToNextStep()`.
  ExecuteJsTest();

  // The JS test is now paused.
  // We first switch focus to the second tab (Tab 1) so that Tab 0 becomes
  // inactive and can be safely discarded.
  GetTabListInterface()->ActivateTab(
      GetTabListInterface()->GetTab(1)->GetHandle());

  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(0)->GetContents();
  ASSERT_TRUE(web_contents);

  // Discard the tab. This will destroy the WebContents.
  resource_coordinator::TabLifecycleUnitExternal::FromWebContents(web_contents)
      ->DiscardTab(::mojom::LifecycleUnitDiscardReason::PROACTIVE);

  // Wait for the tab to be discarded.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetTabListInterface()->GetTab(0)->GetContents()->WasDiscarded();
  }));

  // Select the tab to reload it. This will create a new WebContents.
  GetTabListInterface()->ActivateTab(
      GetTabListInterface()->GetTab(0)->GetHandle());
  content::WebContents* new_web_contents =
      GetTabListInterface()->GetTab(0)->GetContents();
  ASSERT_TRUE(new_web_contents);
  // The reload may be posted. Wait for it to start before waiting for it to
  // finish.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !new_web_contents->GetController().NeedsReload(); }));
  ASSERT_TRUE(content::WaitForLoadStop(new_web_contents));

  // Change the content of the 'author' meta tag from "George" to "Ruth".
  const char* script =
      "document.querySelector('meta[name=\"author\"]').setAttribute('content', "
      "'Ruth')";
  ASSERT_TRUE(content::ExecJs(new_web_contents, script));

  // Continue the JS test to verify the metadata update.
  ContinueJsTest();
}
#endif

// TODO(harringtond): Times out on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_testGetPageMetadataTabDestroyed \
  DISABLED_testGetPageMetadataTabDestroyed
#else
#define MAYBE_testGetPageMetadataTabDestroyed testGetPageMetadataTabDestroyed
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest, MAYBE_testGetPageMetadataTabDestroyed) {
  // Open a second tab and open glic.
  GetTabListInterface()->OpenTab(
      embedded_test_server()->GetURL("/glic/browser_tests/test.html"), -1);
  GetTabListInterface()->ActivateTab(
      GetTabListInterface()->GetTab(0)->GetHandle());
  ASSERT_OK(OpenGlicForActiveTab());

  // Pin both tabs.
  GetOnlyGlicInstance()->GetSharingManagerInternal().PinTabs(
      {GetTabListInterface()->GetTab(0)->GetHandle(),
       GetTabListInterface()->GetTab(1)->GetHandle()});

  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testAdditionalContext) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ExecuteJsTest();

  // The JS test is now paused.
  glic::mojom::AdditionalContextPtr additional_context =
      glic::mojom::AdditionalContext::New();
  additional_context->name = "part with everything";
  additional_context->tab_id = 1;
  additional_context->frameUrl = GURL("http://example.com");

  // Add a part with data.
  std::vector<uint8_t> data = {'t', 'e', 's', 't'};
  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewData(glic::mojom::ContextData::New(
          "text/plain", mojo_base::BigBuffer(data), std::nullopt)));

  // Add a part with a screenshot.
  std::vector<uint8_t> screenshot_data = {1, 2, 3, 4};
  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewScreenshot(
          glic::mojom::Screenshot::New(
              10, 20, screenshot_data, "image/png",
              glic::mojom::ImageOriginAnnotations::New(),
              /*encryption_scheme=*/
              glic::mojom::ScreenshotEncryptionScheme::kNone)));

  // Add a part with web page data.
  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewWebPageData(
          glic::mojom::WebPageData::New(glic::mojom::DocumentData::New(
              url::Origin(), "some inner text", false))));

  // Add a part with annotated page data.
  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewAnnotatedPageData(
          glic::mojom::AnnotatedPageData::New()));

  // Add a part with pdf document data.
  std::vector<uint8_t> pdf_data = {'p', 'd', 'f'};
  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewPdf(
          glic::mojom::PdfDocumentData::New(url::Origin(), pdf_data, false)));

  // Add a part with tab context.
  auto tab_data = glic::mojom::TabData::New();
  tab_data->tab_id = 1;
  tab_data->window_id = 2;
  tab_data->url = GURL("http://example.com");
  tab_data->document_mime_type = "text/html";

  auto tab_context = glic::mojom::TabContextResult::New();
  tab_context->tab_data = std::move(tab_data);
  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewTabContext(
          std::move(tab_context)));

  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewRegion(
          glic::mojom::CapturedRegion::NewRect(gfx::Rect(10, 20, 30, 40))));

  instance->SendAdditionalContext(std::move(additional_context));

  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testAdditionalContextQueued) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));

  ToggleGlicForActiveTab(/*prevent_close=*/true);
  auto* instance = GetOnlyGlicInstance();
  ASSERT_TRUE(instance);

  glic::mojom::AdditionalContextPtr additional_context =
      glic::mojom::AdditionalContext::New();
  additional_context->name = "queued part";
  additional_context->tab_id = 1;
  additional_context->frameUrl = GURL("http://example.com");

  std::vector<uint8_t> data = {'q', 'u', 'e', 'u', 'e', 'd'};
  additional_context->parts.push_back(
      glic::mojom::AdditionalContextPart::NewData(glic::mojom::ContextData::New(
          "text/plain", mojo_base::BigBuffer(data), std::nullopt)));

  instance->SendAdditionalContext(std::move(additional_context));

  ASSERT_OK(WaitForGlicOpen());

  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testAdditionalContextClearedOnAbortedOpen) {
  class ClientReadyToShowWaiter : public Host::Observer {
   public:
    explicit ClientReadyToShowWaiter(Host* host) : host_(host) {
      host_->AddObserver(this);
    }
    ~ClientReadyToShowWaiter() override { host_->RemoveObserver(this); }

    void Wait() {
      if (!ready_) {
        run_loop_.Run();
      }
    }

    void ClientReadyToShow(const mojom::OpenPanelInfo&) override {
      ready_ = true;
      run_loop_.Quit();
    }

   private:
    raw_ptr<Host> host_;
    bool ready_ = false;
    base::RunLoop run_loop_;
  };

  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      embedded_test_server()->GetURL("/glic/browser_tests/test.html")));

  // Open once so the web client is initialized and kept alive across close.
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient());
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  PreventDeletionOnClose();

  // Step 1: Arm the client to pause the next notifyPanelWillOpen() call.
  ExecuteJsTest();

  // Close the panel, then start a second open whose PanelWillOpen stays in
  // flight.
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(CloseGlicForTabAndWait(active_tab));
  ToggleGlicForActiveTab(/*prevent_close=*/true);
  ASSERT_OK(WaitForGlicOpen(instance));

  // Step 2: Wait until notifyPanelWillOpen() is in flight on the client.
  ContinueJsTest();
  ASSERT_FALSE(instance->host().IsPrimaryClientOpen());

  auto make_context = [](const std::string& name) {
    auto context = glic::mojom::AdditionalContext::New();
    context->name = name;
    context->tab_id = 1;
    context->frameUrl = GURL("http://example.com");
    std::vector<uint8_t> data(name.begin(), name.end());
    context->parts.push_back(glic::mojom::AdditionalContextPart::NewData(
        glic::mojom::ContextData::New("text/plain", mojo_base::BigBuffer(data),
                                      std::nullopt)));
    return context;
  };
  instance->SendAdditionalContext(make_context("stale before close"));

  // Close the panel while PanelWillOpen is still in flight (`PanelWasClosed()`
  // clears `pending_additional_contexts_`), then queue another context while
  // `!panel_open_` (`PanelWillOpenComplete()` clears it when `!panel_open_`).
  ASSERT_OK(CloseGlicForTabAndWait(active_tab));
  instance->SendAdditionalContext(make_context("stale after close"));

  // Step 3: Unblock the aborted PanelWillOpen() and wait for
  // PanelWillOpenComplete() to run on the host while the panel is closed.
  ClientReadyToShowWaiter ready_waiter(&instance->host());
  ContinueJsTest();
  ready_waiter.Wait();
  ASSERT_FALSE(instance->host().IsPrimaryClientOpen());

  // Re-open the panel and verify that only fresh context from the new session
  // is delivered.
  ToggleGlicForActiveTab(/*prevent_close=*/true);
  instance->SendAdditionalContext(make_context("fresh context"));
  ASSERT_OK(WaitForGlicOpen(instance));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  // Step 4: Verify capturedContext in JS.
  ContinueJsTest();

  ASSERT_TRUE(instance->host().IsPrimaryClientOpen());
  instance->host().GetGuestContentsManagerForTesting()->UnsetWebClient();
  ASSERT_FALSE(instance->host().IsPrimaryClientOpen());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testDataTransferActionsBlockedNotices) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  auto* instance = GetOnlyGlicInstance();
  ASSERT_TRUE(instance);

  instance->NotifyDataTransferActionsBlocked(
      glic::mojom::DataTransferActionsBlockedNotice::New(
          glic::mojom::DataTransferAction::kPaste,
          glic::mojom::DataTransferActionsBlockedReason::
              kIneligiblePageContext));
  instance->NotifyDataTransferActionsBlocked(
      glic::mojom::DataTransferActionsBlockedNotice::New(
          glic::mojom::DataTransferAction::kPaste,
          glic::mojom::DataTransferActionsBlockedReason::kCrossProfile));
  instance->NotifyDataTransferActionsBlocked(
      glic::mojom::DataTransferActionsBlockedNotice::New(
          glic::mojom::DataTransferAction::kDrop,
          glic::mojom::DataTransferActionsBlockedReason::
              kUnsupportedOrExpiredSource));

  ContinueJsTest();

  instance->NotifyDataTransferActionsBlocked(
      glic::mojom::DataTransferActionsBlockedNotice::New(
          glic::mojom::DataTransferAction::kDrop,
          glic::mojom::DataTransferActionsBlockedReason::
              kIneligiblePageContext));

  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiActorTest, testCancelActions) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testRegisterConversationWithEmptyId) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  // Verify that there is no conversation ID initially.
  ASSERT_FALSE(instance->conversation_id());

  ExecuteJsTest();

  // Verify that the conversation_id() still returns std::nullopt.
  ASSERT_FALSE(instance->conversation_id());

  // Verify that GetConversationInfo() returns a non-null info with correct
  // title and empty ID.
  mojom::ConversationInfoPtr retrieved_info = instance->GetConversationInfo();
  EXPECT_EQ("", retrieved_info->conversation_id);
  EXPECT_EQ("Empty Conversation", retrieved_info->conversation_title);
}

// TODO(b/548051765): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_testCallingApiWhileHiddenRecordsMetrics \
  DISABLED_testCallingApiWhileHiddenRecordsMetrics
#else
#define MAYBE_testCallingApiWhileHiddenRecordsMetrics \
  testCallingApiWhileHiddenRecordsMetrics
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       MAYBE_testCallingApiWhileHiddenRecordsMetrics) {
  ASSERT_OK(OpenGlicForActiveTab());
  PreventDeletionOnClose();
  ExecuteJsTest();
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));

  glic::GlicHistogramTester histogram_tester;
  ContinueJsTest();
  histogram_tester.ExpectBucketCount("Glic.Api.RequestCounts.CreateTab",
                                     mojom::GlicRequestEvent::kRequestReceived,
                                     1);
  histogram_tester.ExpectBucketCount(
      "Glic.Api.RequestCounts.CreateTab",
      mojom::GlicRequestEvent::kRequestReceivedWhileInactive, 1);
}

class GlicApiTestWithGeminiActOnWebPolicy : public GlicApiTest {
 public:
  GlicApiTestWithGeminiActOnWebPolicy() {
    glic_test_environment().SetForceSigninAndModelExecutionCapability(false);
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicActor,
          {{features::kGlicActorEnterprisePrefDefault.name,
            features::kGlicActorEnterprisePrefDefault.GetName(
                features::GlicActorEnterprisePrefDefault::
                    kDisabledByDefault)}}}},
        {features::kGlicActorPolicyControlExemption});
  }
  ~GlicApiTestWithGeminiActOnWebPolicy() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    GlicApiTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));

    GlicApiTest::SetUpBrowserContextKeyedServices(context);
  }

  void SetUpOnMainThread() override {
    GlicApiTest::SetUpOnMainThread();

    scoped_glic_bypass_.emplace();

    adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(GetProfile());
    identity_test_env_ = adaptor_->identity_test_env();
    identity_test_env_->SetTestURLLoaderFactory(&test_url_loader_factory_);
    identity_manager_ = IdentityManagerFactory::GetForProfile(GetProfile());

    // Simulate sign-in.
    AccountInfo account_info = identity_test_env_->MakePrimaryAccountAvailable(
        "foo@bar.com", signin::ConsentLevel::kSync);

    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(true);
    identity_test_env_->UpdateAccountInfoForAccount(account_info);
    identity_test_env_->SimulateSuccessfulFetchOfAccountInfo(
        account_info.GetAccountId(), account_info.GetEmail(),
        account_info.GetGaiaId(), "bar.com", "Full Name", "Given Name",
        "Locale", "Picture URL");

    GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, 1);

    policy_provider_.SetupPolicyServiceForPolicyUpdates(
        GetProfile()->GetProfilePolicyConnector()->policy_service());
  }

  void TearDownOnMainThread() override {
    scoped_glic_bypass_.reset();
    identity_manager_ = nullptr;
    identity_test_env_ = nullptr;
    adaptor_.reset();
    policy_provider_.SetupPolicyServiceForPolicyUpdates(nullptr);
    GlicApiTest::TearDownOnMainThread();
  }

  void UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState value) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiActOnWebSettings,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                 base::Value(std::to_underlying(value)), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

 protected:
  std::optional<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> adaptor_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<signin::IdentityTestEnvironment> identity_test_env_;
  network::TestURLLoaderFactory test_url_loader_factory_;
};

IN_PROC_BROWSER_TEST_P(GlicApiTestWithGeminiActOnWebPolicy,
                       testNotifyActOnWebCapabilityChanged) {
  policy::ScopedManagementServiceOverrideForTesting
      scoped_management_service_override(
          policy::ManagementServiceFactory::GetForProfile(GetProfile()),
          policy::EnterpriseManagementAuthority::CLOUD);

  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kEnabled);

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  // Disable the capability.
  UpdateGeminiActOnWebPolicy(
      glic::prefs::GlicActuationOnWebPolicyState::kDisabled);
  ContinueJsTest();
}

namespace {

const uint8_t kTestRecipientPublicKey[] = {
    0x04, 0x35, 0x02, 0x67, 0xB9, 0x10, 0x8F, 0x9B, 0xF1, 0x85, 0xF5,
    0x1B, 0xD7, 0xA4, 0xEF, 0xBD, 0x28, 0xB3, 0x11, 0x40, 0xBA, 0xD0,
    0xEE, 0xB2, 0x97, 0xDA, 0x6A, 0x93, 0x2D, 0x26, 0x45, 0xBD, 0xB2,
    0x9A, 0x9F, 0xB8, 0x19, 0xD8, 0x21, 0x6F, 0x66, 0xE3, 0xF6, 0x0B,
    0x74, 0xB2, 0x28, 0x38, 0xDC, 0xA7, 0x8A, 0x58, 0x0D, 0x56, 0x47,
    0x3E, 0xD0, 0x5B, 0x5C, 0x93, 0x4E, 0xB3, 0x89, 0x87, 0x64};

const uint8_t kTestAuthSecret[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
                                   0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C,
                                   0x0D, 0x0E, 0x0F, 0x10};

}  // namespace

IN_PROC_BROWSER_TEST_P(GlicApiTestWithExperimentalTriggeringScreenshot,
                       testCaptureAndUploadEncryptedScreenshot) {
  std::vector<uint8_t> recipient_public_key =
      base::ToVector(kTestRecipientPublicKey);
  std::vector<uint8_t> auth_secret = base::ToVector(kTestAuthSecret);

  ASSERT_OK(OpenGlicForActiveTab());
  RegisterConversation(GetOnlyGlicInstance(), "test-conv-id");
  ASSERT_OK(CreateActorTaskObservingActiveTab(GetOnlyGlicInstance()));

  ASSERT_TRUE(RunUntil(
      [&]() { return GetOnlyGlicInstance()->host().IsWebClientConnected(); },
      "waiting for web client connected"));

  base::test::TestFuture<base::expected<std::string, ScreenshotResult::Status>>
      future;
  ASSERT_NE(GetOnlyGlicInstance()->GetExperimentalTriggeringManager(), nullptr);
  GetOnlyGlicInstance()
      ->GetExperimentalTriggeringManager()
      ->CaptureAndUploadEncryptedScreenshot(recipient_public_key, auth_secret,
                                            future.GetCallback());

  ExecuteJsTest();

  base::expected<std::string, ScreenshotResult::Status> result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), "mock-file-token-12345");
}

IN_PROC_BROWSER_TEST_P(
    GlicApiTestWithExperimentalTriggeringScreenshot,
    testCaptureAndUploadEncryptedScreenshotWithUnfocusablePage) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      GURL(chrome::kChromeUIVersionURL)));

  std::vector<uint8_t> recipient_public_key =
      base::ToVector(kTestRecipientPublicKey);
  std::vector<uint8_t> auth_secret = base::ToVector(kTestAuthSecret);

  ASSERT_OK(OpenGlicForActiveTab());
  RegisterConversation(GetOnlyGlicInstance(), "test-conv-id");
  ASSERT_OK(CreateActorTaskObservingActiveTab(GetOnlyGlicInstance()));

  base::test::TestFuture<base::expected<std::string, ScreenshotResult::Status>>
      future;
  ASSERT_NE(GetOnlyGlicInstance()->GetExperimentalTriggeringManager(), nullptr);
  GetOnlyGlicInstance()
      ->GetExperimentalTriggeringManager()
      ->CaptureAndUploadEncryptedScreenshot(recipient_public_key, auth_secret,
                                            future.GetCallback());

  base::expected<std::string, ScreenshotResult::Status> result = future.Get();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ScreenshotResult::Status::kErrorCapture);
}

IN_PROC_BROWSER_TEST_P(GlicApiExperimentalTriggeringTest,
                       testSubmitConfirmationResponse) {
  ASSERT_OK(OpenGlicForActiveTab());

  ASSERT_TRUE(RunUntil(
      [&]() { return GetOnlyGlicInstance()->host().IsWebClientConnected(); },
      "waiting for web client connected"));

  ASSERT_NE(GetOnlyGlicInstance()->GetExperimentalTriggeringManager(), nullptr);

  base::test::TestFuture<bool> future;
  GetOnlyGlicInstance()
      ->GetExperimentalTriggeringManager()
      ->SubmitConfirmationResponse(
          base::ToVector(kTestConfirmationResponsePayload),
          future.GetCallback());

  // Verifies the opaque payload arrived at the web client intact.
  ExecuteJsTest();

  EXPECT_TRUE(future.Get());
}

IN_PROC_BROWSER_TEST_P(GlicApiExperimentalTriggeringTest,
                       testConfirmationResponseNotAppliedOnDisconnect) {
  ASSERT_OK(OpenGlicForActiveTab());

  ASSERT_TRUE(RunUntil(
      [&]() { return GetOnlyGlicInstance()->host().IsWebClientConnected(); },
      "waiting for web client connected"));

  GlicExperimentalTriggeringManager* manager =
      GetOnlyGlicInstance()->GetExperimentalTriggeringManager();
  ASSERT_NE(manager, nullptr);

  base::test::TestFuture<bool> future;
  manager->SubmitConfirmationResponse(
      base::ToVector(kTestConfirmationResponsePayload), future.GetCallback());

  // The web client used by this test receives the response but never calls
  // onComplete(), so the reply is still in flight when the JS test returns.
  ExecuteJsTest();
  EXPECT_FALSE(future.IsReady());

  // Simulate the web client going away with the response in flight. The reply
  // callback must still run, reporting the response as not applied, rather
  // than being dropped.
  manager->Bind(mojo::NullRemote());
  EXPECT_FALSE(future.Get());
}

class GlicApiUnresponsiveTest : public GlicApiTest {
 public:
  GlicApiUnresponsiveTest() {
    features_.InitAndEnableFeatureWithParameters(
        features::kGlicClientResponsivenessCheck,
        {
            {features::kGlicClientResponsivenessCheckIntervalMs.name, "1000"},
            {features::kGlicClientResponsivenessCheckTimeoutMs.name, "3000"},
            {features::kGlicClientUnresponsiveUiMaxTimeMs.name, "1000"},
            {features::kGlicClientResponsivenessCheckIgnoreWhenDebuggerAttached
                 .name,
             "false"},
        });
  }

 private:
  base::test::ScopedFeatureList features_;
};

#if defined(SLOW_BINARY)
#define MAYBE_testUnresponsive DISABLED_testUnresponsive
#else
#define MAYBE_testUnresponsive testUnresponsive
#endif
IN_PROC_BROWSER_TEST_P(GlicApiUnresponsiveTest, MAYBE_testUnresponsive) {
  GlicHistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  GlicClientConnectionObserver connection_observer(instance);
  // This web client does not respond to responsiveness checks, so the client
  // will be declared unresponsive and disconnect.
  ExecuteJsTest();
  ASSERT_OK(connection_observer.WaitForDisconnected());

  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientUnresponsiveState",
      /*WebClientUnresponsiveState.ENTERED_FROM_CUSTOM_HEARTBEAT*/ 1, 1);
  histogram_tester.ExpectBucketCount("Glic.Host.WebClientUnresponsiveState",
                                     /*WebClientUnresponsiveState.EXITED*/ 4,
                                     1);
  histogram_tester.ExpectTotalCount(
      "Glic.Host.WebClientUnresponsiveState.Duration", 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiActorTest, testActuationOnWebSetting) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testSetContextAccessIndicator) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testSetAudioDucking) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiCaptureRegionTest, testCaptureRegionError) {
  base::HistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  histogram_tester.ExpectBucketCount(
      "Glic.Api.StatusCounts.Received",
      glic::GlicHostApiRequestId::kSubscribeToCaptureRegion, 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testGetDisplayMedia) {
  // getDisplayMedia() (tab capture) is not supported on standard mobile
  // Android.
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiActorTest, testJournal) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  histogram_tester.ExpectTotalCount("Glic.Actor.JournalEvent.async_event", 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testStopMicrophone) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  base::test::TestFuture<void> microphone_stopped;
  GetOnlyGlicInstance()->host().StopMicrophone(
      microphone_stopped.GetCallback());
  EXPECT_TRUE(microphone_stopped.Wait());
  ContinueJsTest();
}

// GlicVoice is off on desktop Android form factors.
#if BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_DESKTOP_ANDROID)
class GlicApiTestWithGlicVoice : public GlicApiTest {
 public:
  GlicApiTestWithGlicVoice() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicVoice);
  }

 protected:
  // Drives the native entry point that Java calls when the browser window
  // stops being the top resumed activity.
  void SetBrowserWindowActive(BrowserWindowInterface* browser, bool active) {
    GlobalBrowserCollectionPlatformDelegate* delegate =
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate();
    JNIEnv* env = jni_zero::AttachCurrentThread();
    int64_t browser_ptr = reinterpret_cast<int64_t>(browser);
    if (active) {
      delegate->OnBrowserActivated(env, browser_ptr);
    } else {
      delegate->OnBrowserDeactivated(env, browser_ptr);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Leaving Chrome while the bottom sheet is open asks the web client to stop the
// microphone.
IN_PROC_BROWSER_TEST_P(GlicApiTestWithGlicVoice,
                       testStopMicrophoneOnWindowDeactivated) {
  if (!GlicGlobalEnabling::IsGlicVoiceEnabled()) {
    GTEST_SKIP() << "GlicVoice is only enabled on Android phones and tablets.";
  }
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  BrowserWindowInterface* browser =
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
  SetBrowserWindowActive(browser, false);
  ContinueJsTest();
  SetBrowserWindowActive(browser, true);
}

// Closing the bottom sheet asks the web client to stop the microphone.
IN_PROC_BROWSER_TEST_P(GlicApiTestWithGlicVoice,
                       testStopMicrophoneOnBottomSheetClosed) {
  if (!GlicGlobalEnabling::IsGlicVoiceEnabled()) {
    GTEST_SKIP() << "GlicVoice is only enabled on Android phones and tablets.";
  }
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));
  ContinueJsTest();
}
#endif  // BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_DESKTOP_ANDROID)

IN_PROC_BROWSER_TEST_P(GlicApiTest, testSetSyntheticExperimentState) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_TRUE(base::test::RunUntil([]() {
    std::vector<variations::ActiveGroupId> trials =
        g_browser_process->metrics_service()
            ->GetSyntheticTrialRegistry()
            ->GetCurrentSyntheticFieldTrialsForTest();
    variations::ActiveGroupId expected =
        variations::MakeActiveGroupId("TestTrial", "Enabled");
    return std::ranges::any_of(trials, [&](const auto& trial) {
      return trial.name == expected.name && trial.group == expected.group;
    });
  }));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testSetSyntheticExperimentStateMultiProfile) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_TRUE(base::test::RunUntil([]() {
    std::vector<variations::ActiveGroupId> trials =
        g_browser_process->metrics_service()
            ->GetSyntheticTrialRegistry()
            ->GetCurrentSyntheticFieldTrialsForTest();
    variations::ActiveGroupId expected =
        variations::MakeActiveGroupId("TestTrial", "MultiProfileDetected");
    return std::ranges::any_of(trials, [&](const auto& trial) {
      return trial.name == expected.name && trial.group == expected.group;
    });
  }));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testNotifyPanelWillOpenIsCalledOnce) {
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient());
  PreventDeletionOnClose();
  ExecuteJsTest();
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  ASSERT_EQ(instance1, instance2);
  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testSwitchConversationToLastActiveConversation) {
  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(auto* tab0_instance, OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value("step1"), .instance = tab0_instance});

  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value("step2"), .instance = tab1_instance});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.Interaction.SwitchConversationTarget",
               GlicSwitchConversationTarget::kSwitchedToLastActive) == 1;
  }));
  ContinueJsTest({.instance = tab0_instance});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testSwitchConversationToOldConversationInOldInstance) {
  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(auto* tab0_instance, OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value("step1"), .instance = tab0_instance});

  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value("step2"), .instance = tab1_instance});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.Interaction.SwitchConversationTarget",
               GlicSwitchConversationTarget::kSwitchedToNewInstance) == 1;
  }));

  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab2_instance, OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value("step3"), .instance = tab2_instance});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.Interaction.SwitchConversationTarget",
               GlicSwitchConversationTarget::kSwitchedToExistingInstance) == 1;
  }));
  ContinueJsTest({.instance = tab0_instance});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testSwitchConversationToExistingInstance) {
  // Open glic for the first tab. It will register a conversation.
  ASSERT_OK_AND_ASSIGN(auto* tab0_instance, OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value("first"), .instance = tab0_instance});

  // Open a second tab and second glic instance. It will switch conversations
  // resulting in deleting the second glic instance.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value("second"), .instance = tab1_instance});

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return coordinator().GetInstances().size() == 1u; }));
  ASSERT_EQ("id_hello", GetOnlyGlicInstance()->conversation_id());

  // This should continue the test in the first instance, because tab 2 is now
  // bound to that instance.
  ContinueJsTest({.instance = tab0_instance});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       testPanelWillOpenHasRecentlyActiveConversations) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  NavigateTab(*tab0,
              embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab0_instance, OpenGlicForActiveTab());
  ExecuteJsTest(
      {.params = base::Value("instance1"), .instance = tab0_instance});

  tabs::TabInterface* tab1 = CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, OpenGlicForActiveTab());
  ExecuteJsTest(
      {.params = base::Value("instance2"), .instance = tab1_instance});

  tabs::TabInterface* tab2 = CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab2_instance, OpenGlicForActiveTab());
  ExecuteJsTest(
      {.params = base::Value("instance3"), .instance = tab2_instance});

  // Activate tabs in a specific order to set recency: 0, 2, 1.
  // Instance 1 will be most recent, then 2, then 0.
  for (tabs::TabInterface* tab : {tab0, tab2, tab1}) {
    ActivateTab(tab);
    // Switching tabs does not automatically show the panel on all platforms
    // (e.g. mobile Android due to peek behavior), so explicitly open Glic for
    // the active tab to ensure it becomes active.
    ASSERT_OK(OpenGlicForActiveTab());
    auto* instance = GetInstanceForTab(tab);
    ASSERT_TRUE(instance);
    ASSERT_TRUE(base::test::RunUntil([&]() { return instance->IsActive(); }));
  }

  // Open a 4th tab to verify.
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab3_instance, OpenGlicForActiveTab());
  ExecuteJsTest(
      {.params = base::Value("instance4"), .instance = tab3_instance});

  // Open a 5th tab to verify.
  CreateAndActivateTab(
      embedded_test_server()->GetURL("/browser_tests/test.html"));
  ASSERT_OK_AND_ASSIGN(auto* tab4_instance, OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value("verify"), .instance = tab4_instance});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testPanelWillOpenHasPromptSuggestion) {
  // Simulate click on contextual cue with prompt suggestion.
  glic::GlicInvokeOptions options(
      glic::Target(*GetTabListInterface()->GetActiveTab()),
      glic::mojom::InvocationSource::kNudge);
  options.prompts.push_back("Prompt Suggestion");
  glic::GlicKeyedServiceFactory::GetGlicKeyedService(GetProfile())
      ->Invoke(std::move(options));

  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testTabDataUpdateOnUrlChangeForPinnedTab) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  std::string tab0_id = GlicTabId(tab0->GetHandle());

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value(base::DictValue().Set("tabId", tab0_id)),
                 .instance = tab1_instance});

  // Navigate to another page in the first tab.
  GURL new_url = embedded_test_server()->GetURL(
      "/glic/browser_tests/test.html?changed=true");
  NavigateTab(*tab0, new_url);

  ContinueJsTest({.instance = tab1_instance});
}

// TabData.favicon is not supported on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_testTabDataUpdateOnFaviconChangeForPinnedTab \
  DISABLED_testTabDataUpdateOnFaviconChangeForPinnedTab
#else
#define MAYBE_testTabDataUpdateOnFaviconChangeForPinnedTab \
  testTabDataUpdateOnFaviconChangeForPinnedTab
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       MAYBE_testTabDataUpdateOnFaviconChangeForPinnedTab) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  NavigateTab(*tab0,
              embedded_test_server()->GetURL("/glic/browser_tests/test.html"));
  std::string tab0_id = GlicTabId(tab0->GetHandle());

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* tab1_instance, OpenGlicForActiveTab());

  ExecuteJsTest({.params = base::Value(base::DictValue().Set("tabId", tab0_id)),
                 .instance = tab1_instance});

  // Add favicon to the webcontents.
  const char* script =
      R"js(
        var link = document.createElement('link');
        link.rel = 'icon';
        link.href = '../../../glic/youtube_favicon_16x16.png';
        document.head.appendChild(link);
      )js";
  ASSERT_TRUE(content::ExecJs(tab0->GetContents(), script));

  ContinueJsTest({.instance = tab1_instance});
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testMetrics) {
  glic::GlicHistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicClosedCaptioningEnabled,
                                       true);
  ASSERT_OK(OpenGlicForActiveTab());

  // Profile-level metrics are reached through GlicKeyedService. Accepting the
  // FRE arms the first-response-after-FRE metrics.
  auto* service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(GetProfile());
  int user_input_submitted_count = 0;
  base::CallbackListSubscription subscription =
      service->AddUserInputSubmittedCallback(
          base::BindLambdaForTesting([&]() { ++user_input_submitted_count; }));
  service->OnFreAccepted();

  ExecuteJsTest();

  ASSERT_OK(WaitForUserActionCount(user_action_tester,
                                   "GlicContextUploadStarted", 1));
  ASSERT_OK(WaitForUserActionCount(user_action_tester,
                                   "GlicContextUploadCompleted", 1));
  ASSERT_OK(
      WaitForUserActionCount(user_action_tester, "GlicReactionModelled", 1));
  ASSERT_OK(
      WaitForUserActionCount(user_action_tester, "GlicResponseStopByUser", 1));
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Response.ClosedCaptionsShown", /*sample=*/true,
      /*expected_bucket_count=*/1));
  ASSERT_OK(
      histogram_tester.WaitForTotalCount("Glic.TabContext.UploadTime", 1));
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Tooltip.MultiTab.Impression",
      mojom::TooltipImpressionType::kTooltip1,
      /*expected_bucket_count=*/1));
  ASSERT_OK(histogram_tester.WaitForTotalCount(
      "Glic.Api.RequestCounts.OnTooltipImpression", 1));
  ASSERT_OK(histogram_tester.WaitForTotalCount(
      "Glic.Api.RequestCounts.OnTooltipHidden", 1));
  // Invoke, user input and response stopped reach the profile metrics.
  ASSERT_OK(
      histogram_tester.WaitForTotalCount("Glic.Onboarding.Invoked.Status", 1));
  ASSERT_OK(histogram_tester.WaitForTotalCount(
      "Glic.Onboarding.PromptSubmitted.Status", 1));
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Fre.FirstResponse.StopCause", mojom::ResponseStopCause::kUser,
      /*expected_bucket_count=*/1));
  EXPECT_EQ(user_input_submitted_count, 1);
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));
  histogram_tester.ExpectUniqueSample("Glic.Tooltip.MultiTab.ClosedWhileShown",
                                      false, 1);
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testUserInputSubmittedPromptType) {
  glic::GlicHistogramTester histogram_tester;
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
  ASSERT_OK(histogram_tester.WaitForBucketCount(
      "Glic.Turn.PromptType", mojom::PromptType::kTypedText, 1));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testTimeToActionable) {
  GlicHistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  PreventDeletionOnClose(instance);
  ASSERT_OK(WaitForGlicClient(instance));

  // `test.html` emits `performance.mark('gemini.interactive')` once its input
  // box is in the DOM, which triggers TimeToActionable once a frame is
  // presented.
  ASSERT_OK(histogram_tester.WaitForTotalCount(
      "Glic.Instance.TimeToActionable.SidePanel", 1));

  // Emitting the mark again or closing and reopening the same guest does not
  // record a duplicate sample.
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  ASSERT_TRUE(content::ExecJs(guest_contents,
                              "performance.mark('gemini.interactive');"));
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * reopened_instance,
                       OpenGlicForActiveTab());
  EXPECT_EQ(instance, reopened_instance);

  // Reloading the host resets presentation state so the next open records a
  // new sample.
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));
  GlicClientConnectionObserver connection_observer(instance);
  instance->host().Reload();
  ASSERT_OK(connection_observer.WaitForDisconnected());
  // Custom user timings are batched by the renderer, so this is checked after
  // the old document is gone rather than right after the duplicate mark.
  histogram_tester.ExpectTotalCount("Glic.Instance.TimeToActionable.SidePanel",
                                    1);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * post_reload_instance,
                       OpenGlicForActiveTab());
  EXPECT_EQ(instance, post_reload_instance);
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(histogram_tester.WaitForTotalCount(
      "Glic.Instance.TimeToActionable.SidePanel", 2));
}

// TODO(crbug.com/441588906): Flaky on multiple platforms.
IN_PROC_BROWSER_TEST_P(GlicApiTest, DISABLED_testFetchInactiveTabScreenshot) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  CreateAndActivateTab(GetSimpleTestUrl());

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  ActivateTab(tab0);

  ContinueJsTest();
}

// Win-asan is flaky.
#if (BUILDFLAG(IS_ANDROID) || (BUILDFLAG(IS_WIN) && defined(ADDRESS_SANITIZER)))
#define MAYBE_testFetchInactiveTabScreenshotWhileMinimized \
  DISABLED_testFetchInactiveTabScreenshotWhileMinimized
#else
#define MAYBE_testFetchInactiveTabScreenshotWhileMinimized \
  testFetchInactiveTabScreenshotWhileMinimized
#endif
IN_PROC_BROWSER_TEST_P(GlicApiTest,
                       MAYBE_testFetchInactiveTabScreenshotWhileMinimized) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab0);
  CreateAndActivateTab(GetSimpleTestUrl());

  bool can_fetch_screenshot = BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC);

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest({.params = base::Value(can_fetch_screenshot)});

  ActivateTab(tab0);
#if !BUILDFLAG(IS_ANDROID)
  GetBrowserWindowInterface()->GetWindow()->Minimize();
#endif

  ContinueJsTest();
}

// TODO(b/498955581): Clean up glic hibernation experiments, and test in the
// coordinator test.
IN_PROC_BROWSER_TEST_P(GlicApiTest, testHibernateAllOnMemoryPressure) {
  ASSERT_TRUE(
      coordinator().GetWebContentsWarmingPoolForTesting().MaybeStartWarming(
          GlicWarmingTrigger::kStartup));

  // Open 3 instances, with instance 2 being the active one.
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab1);
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());

  // Close instance 3 to make it non-showing and non-actuating.
  ASSERT_OK(CloseAllEmbeddersAndWait(instance3));
  ASSERT_FALSE(instance3->IsHibernated());

  // Switch back to tab 1, so instance 1 is now active and instance 2 is not
  // showing.
  ActivateTab(tab1);
  ASSERT_OK(WaitForGlicOpen(tab1));

  // There is a warmed contents initially. It should be non-showing and
  // non-actuating.
  ASSERT_TRUE(
      coordinator().GetWebContentsWarmingPoolForTesting().MaybeStartWarming(
          GlicWarmingTrigger::kStartup));
  ASSERT_TRUE(coordinator()
                  .GetWebContentsWarmingPoolForTesting()
                  .HasWarmedContainerForTesting());

  // Simulate memory pressure.
  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kCriticalMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  // Wait for the non-showing instances to hibernate.
  ASSERT_OK(WaitForGlicHibernated(instance2));
  ASSERT_OK(WaitForGlicHibernated(instance3));

  // Verify the warmed contents is reset.
  ASSERT_FALSE(coordinator()
                   .GetWebContentsWarmingPoolForTesting()
                   .HasWarmedContainerForTesting());

  // Active instance should not be hibernated.
  ASSERT_TRUE(instance1->IsShowing());
  ASSERT_FALSE(instance1->IsHibernated());
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testClientStorage) {
  service()->client_data_storage().SetItem("initial_key", "initial_val");

  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    const auto& storage = service()->client_data_storage().GetAll();
    auto k1 = storage.find("k1");
    auto k2 = storage.find("k2");
    return storage.size() == 2u && k1 != storage.end() && k1->second == "v1" &&
           k2 != storage.end() && k2->second == "v2" &&
           !storage.contains("initial_key");
  }));
  // Also verify persistence to prefs.
  const std::string guest_url_key = service()->provider_spec().GetGuestUrlKey();
  service()->client_data_storage().Flush();
  {
    const base::DictValue* dict = GetProfile()
                                      ->GetPrefs()
                                      ->GetDict(prefs::kGlicClientDataStorage)
                                      .FindDict(guest_url_key);
    ASSERT_TRUE(dict);
    EXPECT_EQ(dict->size(), 2u);
    const std::string* k1 = dict->FindString("k1");
    const std::string* k2 = dict->FindString("k2");
    ASSERT_TRUE(k1);
    ASSERT_TRUE(k2);
    EXPECT_EQ(*k1, "v1");
    EXPECT_EQ(*k2, "v2");
  }

  service()->client_data_storage().SetItem("k1", "v1_updated");
  service()->client_data_storage().SetItem("external_key", "ext_val");

  ContinueJsTest();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return service()->client_data_storage().GetAll().empty(); }));
  service()->client_data_storage().Flush();
  EXPECT_FALSE(GetProfile()
                   ->GetPrefs()
                   ->GetDict(prefs::kGlicClientDataStorage)
                   .contains(guest_url_key));
}

IN_PROC_BROWSER_TEST_P(GlicApiTest, testSetGuestUrlQueryParam) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  GlicClientConnectionObserver connection_observer(instance);

  // 1. Initial load: param is absent; set it to "dogfood".
  ExecuteJsTest({.params = base::Value("set")});
  ASSERT_OK(connection_observer.WaitForConnected());

  // 2. Reload: guest URL should now include forced_rollout_stage=dogfood.
  instance->host().Reload();
  ASSERT_OK(connection_observer.WaitForDisconnected());
  ExecuteJsTest({.params = base::Value("verify_and_clear")});
  ASSERT_OK(connection_observer.WaitForConnected());

  // 3. Reload again: param should be removed from the guest URL.
  instance->host().Reload();
  ASSERT_OK(connection_observer.WaitForDisconnected());
  ExecuteJsTest({.params = base::Value("verify_cleared")});
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithActionFirstSuggestionsDisabled,
                       testActionFirstSuggestionsUndefinedWhenFeatureDisabled) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

IN_PROC_BROWSER_TEST_P(GlicApiTestWithActionFirstSuggestionsEnabled,
                       testGetActionFirstSuggestions) {
  ASSERT_OK(OpenGlicForActiveTab());
  ExecuteJsTest();
}

// TODO(b/587942594): Enable the non-Floaty steps of this test on Android once
// `detachPanel()` (desktop-only Floaty) is split out and Android `kPeeked`
// background-request gating after tab switches is handled.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicApiActorTest, testGetActuationLocalityState) {
  tabs::TabInterface* tab_a = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab_a);
  tabs::TabInterface* tab_b = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(tab_b);
  ActivateTab(tab_a);

  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  // Unpin `tab_a` to verify side-panel adjacency holds even when unpinned.
  instance->GetSharingManager()->UnpinTabs({tab_a->GetHandle()});

  // Start `task1` on `tab_a` before `RegisterConversation()`. Unregistered
  // instance still reports `NOT_LOCAL`.
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);
  actor::TaskId task1_id = actor_service->CreateTask(
      actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv-locality"}),
      actor::NoEnterprisePolicyChecker());
  actor::ActorTask* task1 = actor_service->GetTask(task1_id);
  ASSERT_TRUE(task1);
  actor::AddTabToTask(*tab_a, *task1);
  task1->Pause(/*from_actor=*/true);

  base::DictValue params;
  params.Set("tabAId", GlicTabId(tab_a->GetHandle()));
  params.Set("tabBId", GlicTabId(tab_b->GetHandle()));

  // Step 0: Unregistered instance emits `NOT_LOCAL`.
  ExecuteJsTest({.params = base::Value(std::move(params))});

  // Step 1: Registering `"conv-locality"` matches `task1` on `tab_a` and emits
  // `ADJACENT_TAB` + `tabAId`.
  RegisterConversation(instance, "conv-locality");
  ContinueJsTest();

  // Step 2: Switch active tab to `tab_b` -> `OTHER_LOCAL_TAB`; JS then calls
  // `activateTab(tabAId)` -> `ADJACENT_TAB`, and `detachPanel()` -> stays
  // `ADJACENT_TAB` in Floaty while `tab_a` remains active.
  ActivateTab(tab_b);
  ContinueJsTest();

  // Step 3: Verify the coalesced post-detach refresh resolved `ADJACENT_TAB` in
  // Floaty while `tab_a` is active in the focused window, then switch active
  // tab to `tab_b` -> `OTHER_LOCAL_TAB`; JS then calls `activateTab(tabAId)` ->
  // `ADJACENT_TAB`.
  {
    // Flush one task turn so the coalesced post-detach `ScheduleRefresh()`
    // runs before `GetCurrentState()` is asserted (`RunUntil` would return
    // immediately since `is_adjacent` was already true before detach).
    base::RunLoop flush_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_loop.QuitClosure());
    flush_loop.Run();
  }
  const mojom::ActuationLocalityStatePtr floaty_state =
      instance->actuation_locality_tracker().GetCurrentState();
  ASSERT_TRUE(floaty_state->is_local_tab());
  EXPECT_TRUE(floaty_state->get_local_tab()->is_adjacent);
  EXPECT_EQ(floaty_state->get_local_tab()->tab_id,
            tab_a->GetHandle().raw_value());
  ActivateTab(tab_b);
  ContinueJsTest();

  // Step 4: Start a newer unpaused `ActorTask` for the same conversation on
  // background `tab_b` while `task1` is still paused on active `tab_a`;
  // locality updates to `OTHER_LOCAL_TAB` + `tab_b` via
  // `AddTaskSurfacesChangedCallback()` without needing `Pause()`.
  actor::TaskId task2_id = actor_service->CreateTask(
      actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv-locality"}),
      actor::NoEnterprisePolicyChecker());
  actor::ActorTask* task2 = actor_service->GetTask(task2_id);
  ASSERT_TRUE(task2);
  actor::AddTabToTask(*tab_b, *task2);
  ContinueJsTest();

  // Step 5: Stop `task1`, pause `task2` so closing `tab_b` does not trigger
  // the tab-close confirmation dialog, and close `tab_b`; locality emits
  // `NOT_LOCAL` with no `actuationTabId`.
  actor_service->StopTask(task1_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  task2->Pause(/*from_actor=*/true);
  GetTabListInterface()->CloseTab(tab_b->GetHandle());
  ContinueJsTest();
  actor_service->StopTask(task2_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Runs each test against consumer Gemini and against Gemini Enterprise in
// Chrome (GEiC).
auto DefaultTestParamSet() {
  return testing::Values(TestParams{}, TestParams{.geic = true});
}

// For suites that test consumer-only behavior, which GEiC doesn't support or
// covers elsewhere: the Gemini account user status check, actuation, and the
// consumer FRE.
auto ConsumerOnlyTestParamSet() {
  return testing::Values(TestParams{});
}

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

#if BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_DESKTOP_ANDROID)
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithGlicVoice,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
#endif  // BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_DESKTOP_ANDROID)

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithRequestMonitor,
                         testing::Values(TestParams{},
                                         TestParams{.enable_ssr = true},
                                         TestParams{.enable_fre_ssr = true},
                                         TestParams{.enable_ssr = true,
                                                    .enable_fre_ssr = true},
                                         TestParams{.geic = true}),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(
    ,
    GlicGetHostCapabilityApiTest,
    testing::Values(TestParams{},
                    TestParams{.enable_scroll_to_pdf = true},
                    TestParams{.trust_first_onboarding_arm2 = true},
                    TestParams{.skills_v2 = true},
                    TestParams{.enable_embedded_pdf_bytes_extraction = true},
                    TestParams{.enable_execute_js = true},
                    TestParams{.enable_execute_js = true, .geic = true},
                    TestParams{.enable_drive_picker = true},
                    TestParams{.enable_drive_picker = true, .geic = true},
                    TestParams{.geic = true}),
    &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestUserStatusCheckTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiActorTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiMultiProfileActorTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiConsumerAuthTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiCaptureRegionTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiFloatyTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiExperimentalTriggeringTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestNoFloatyOrLiveMode,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithFastTimeout,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithWebContentsWarming,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

#if !BUILDFLAG(IS_ANDROID)
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWebAuthnInWarmedGuest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
#endif

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithPixelOutput,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithGeminiActOnWebPolicy,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiMultiProfileTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithDefaultTabContextDisabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithActionFirstSuggestionsDisabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithActionFirstSuggestionsEnabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiFloatyWithDefaultTabContextDisabledTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithBlankInstanceDelay,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithDefaultTabContextEnabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithWebActuationSettingDisabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithWebActuationSettingEnabled,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithProcessCounterAbuseVerdictDisabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithMqlsIdGetterDisabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithMqlsIdGetterEnabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithCachedUserProfile,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestRuntimeFeatureOff,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiScrollToTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiImageBytesTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithExperimentalTriggeringScreenshot,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiUnresponsiveTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicOnboardingApiTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestSystemSettingsTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithNewTabDaisyChain,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

#if !BUILDFLAG(IS_ANDROID)
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiFloatyWithNewTabDaisyChainTest,
                         ConsumerOnlyTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiHibernationTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
#endif  // !BUILDFLAG(IS_ANDROID)

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithSendTabToSelf,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

#if !BUILDFLAG(IS_ANDROID)
INSTANTIATE_TEST_SUITE_P(,
                         GlicApiTestWithFileUploadPolicyEnabled,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);
#endif

#if BUILDFLAG(ENABLE_PDF)
INSTANTIATE_TEST_SUITE_P(
    ,
    GlicApiPdfTest,
    testing::Values(TestParams{.enable_embedded_pdf_bytes_extraction = false},
                    TestParams{.enable_embedded_pdf_bytes_extraction = true}),
    &WithTestParams::PrintTestVariant);
#endif

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiCreateTabThenClosePanelTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

INSTANTIATE_TEST_SUITE_P(,
                         GlicApiCreateTabThenClosePanelWithDaisyChainTest,
                         DefaultTestParamSet(),
                         &WithTestParams::PrintTestVariant);

}  // namespace glic
