// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_provider_switch_notice.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/background/glic/glic_background_mode_manager.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/glic/common/glic_relaunch.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/client_load_error.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/host/glic_overlay.mojom.h"
#include "chrome/browser/glic/host/glic_provider_change_state.h"
#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_instance_id.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/version_info/channel.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_launcher.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace glic {
namespace {

constexpr char kPolicyUrl[] = "https://business.gemini.google/home/cid/abc123";
constexpr char kVertexPolicyUrl[] =
    "https://vertexaisearch.cloud.google.com/home/cid/abc123";
constexpr char kVertexFreKey[] =
    "https://vertexaisearch.cloud.google.com/side-panel?configId=abc123";
constexpr char kEnterpriseGeminiPolicyUrl[] =
    "https://enterprise.gemini.google.com/cid/abc123";
constexpr char kEnterpriseGeminiTrailingSlashPolicyUrl[] =
    "https://enterprise.gemini.google.com/cid/abc123/side-panel/";
constexpr char kEnterpriseGeminiCanonicalKey[] =
    "https://enterprise.gemini.google.com/cid/abc123/side-panel";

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

std::vector<base::test::FeatureRef> GetEnabledFeatures(
    bool enable_relaunch_prompt) {
  std::vector<base::test::FeatureRef> features =
      GetDefaultEnabledGlicTestFeatures();
  features.push_back(features::kGeic);
  features.push_back(features::kGeicProviderSwitchNotice);
  if (enable_relaunch_prompt) {
    features.push_back(features::kGeicProviderChangePrompt);
  }
  return features;
}

// Starts with no FRE completed. By default, the `PRE_` step starts on Gemini,
// and the user-scoped `GeminiEnterpriseUrl` policy is added before the main
// step's startup, so it latches to GEiC.
class GlicProviderSwitchNoticeBrowserTest : public InProcessBrowserTest {
 public:
  struct Options {
    bool enable_relaunch_prompt = false;
    policy::PolicyScope policy_scope = policy::POLICY_SCOPE_USER;
    // Whether the policy is also set at the `PRE_` step's startup.
    bool set_policy_in_pre_test = false;
    std::string_view pre_test_policy_url = kPolicyUrl;
    std::string_view policy_url = kPolicyUrl;
  };

  GlicProviderSwitchNoticeBrowserTest()
      : GlicProviderSwitchNoticeBrowserTest(Options()) {}

  explicit GlicProviderSwitchNoticeBrowserTest(Options options)
      : options_(options),
        glic_test_env_(GlicTestEnvironmentConfig{.fre_status = std::nullopt},
                       GetEnabledFeatures(options.enable_relaunch_prompt)) {}

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    if (content::IsPreTest()) {
      if (options_.set_policy_in_pre_test) {
        SetPolicyUrl(options_.pre_test_policy_url);
      }
    } else {
      SetPolicy();
    }
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // Simulate a default/stable browser check so `CompleteOnboarding()`
    // asynchronously enables background mode across all build configurations
    // without querying the host OS default browser state.
    GlicLauncherConfiguration::SetCheckDefaultBrowserCallbackForTesting(
        base::BindRepeating([] {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(
                  &GlicLauncherConfiguration::OnCheckIsDefaultBrowserFinished,
                  version_info::Channel::STABLE,
                  shell_integration::DefaultWebClientState::IS_DEFAULT));
        }));
  }

  void TearDownOnMainThread() override {
    GlicLauncherConfiguration::SetCheckDefaultBrowserCallbackForTesting({});
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  Profile* profile() { return chrome_test_utils::GetProfile(this); }

  void SetPolicy() { SetPolicyUrl(options_.policy_url); }

  void SetPolicyUrl(std::string_view url) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiEnterpriseUrl,
                 policy::POLICY_LEVEL_MANDATORY, options_.policy_scope,
                 policy::POLICY_SOURCE_CLOUD, base::Value(url), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  // Onboards the user to the latched provider, as its FRE does.
  void CompleteOnboarding() {
    GetGlicProviderSpec(profile()).GetFreStore().CompleteOnboarding(profile());
    if (GlicEnabling::IsOsEntryPointEnabledForProfile(profile())) {
      ASSERT_TRUE(base::test::RunUntil([] {
        return GlicBackgroundModeManager::GetInstance()
            ->IsInBackgroundModeForTesting();
      }));
    }
  }

  // Returns the known provider, or std::nullopt if none is known.
  std::optional<GlicProviderKey> KnownProviderKey() {
    const PrefService& prefs = *profile()->GetPrefs();
    if (!prefs.HasPrefPath(prefs::kGlicProviderSwitchNoticeKnownProviderKey)) {
      return std::nullopt;
    }
    return GlicProviderKey::FromPrefString(
        prefs.GetString(prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  }

  // Returns the latched provider's key.
  GlicProviderKey LatchedProviderKey() {
    return GetGlicProviderSpec(profile()).GetProviderKeyForTesting();
  }

 private:
  const Options options_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeBrowserTest,
                       PRE_GeminiToGeicShowsNotice) {
  ASSERT_EQ(LatchedProviderKey(), GlicProviderKey::Gemini());
  ASSERT_EQ(KnownProviderKey(), std::nullopt);

  CompleteOnboarding();

  // Onboarding records Gemini as the known provider.
  EXPECT_EQ(KnownProviderKey(), GlicProviderKey::Gemini());
  EXPECT_EQ(GetProviderSwitchNotice(*profile()), GlicProviderChange::kNone);
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeBrowserTest,
                       GeminiToGeicShowsNotice) {
  ASSERT_NE(LatchedProviderKey(), GlicProviderKey::Gemini());
  EXPECT_EQ(GetProviderSwitchNotice(*profile()),
            GlicProviderChange::kGeminiToGeic);
}

// Relaunching from the relaunch prompt applies the same switch, but the prompt
// already told the user about it. The PRE_ step brings in the policy at
// runtime so the relaunch button sees a pending change.
class GlicProviderSwitchNoticeWithPromptBrowserTest
    : public GlicProviderSwitchNoticeBrowserTest {
 public:
  GlicProviderSwitchNoticeWithPromptBrowserTest()
      : GlicProviderSwitchNoticeBrowserTest({.enable_relaunch_prompt = true}) {}
};

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeWithPromptBrowserTest,
                       PRE_RelaunchFromPromptShowsNoNotice) {
  ASSERT_EQ(LatchedProviderKey(), GlicProviderKey::Gemini());
  CompleteOnboarding();
  ASSERT_TRUE(KnownProviderKey().has_value());
  SetPolicy();
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(profile()),
            GlicProviderChange::kGeminiToGeic);

  bool restarted = false;
  auto restart_override = SetRestartCallbackForTesting(
      base::BindLambdaForTesting([&] { restarted = true; }));
  MaybeRelaunchForProviderChange(profile());
  EXPECT_TRUE(restarted);
  EXPECT_EQ(KnownProviderKey(), std::nullopt);
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeWithPromptBrowserTest,
                       RelaunchFromPromptShowsNoNotice) {
  ASSERT_NE(LatchedProviderKey(), GlicProviderKey::Gemini());
  EXPECT_EQ(GetProviderSwitchNotice(*profile()), GlicProviderChange::kNone);
}

// With a machine-scoped policy, the user can opt out to consumer Gemini. Doing
// so switches provider at the next startup, but the user made that switch, so
// there's no notice.
class GlicProviderSwitchNoticeUserOptOutBrowserTest
    : public GlicProviderSwitchNoticeBrowserTest {
 public:
  GlicProviderSwitchNoticeUserOptOutBrowserTest()
      : GlicProviderSwitchNoticeBrowserTest(
            {.policy_scope = policy::POLICY_SCOPE_MACHINE,
             .set_policy_in_pre_test = true}) {}
};

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeUserOptOutBrowserTest,
                       PRE_UserOptOutShowsNoNotice) {
  ASSERT_NE(LatchedProviderKey(), GlicProviderKey::Gemini());
  CompleteOnboarding();
  ASSERT_TRUE(KnownProviderKey().has_value());
  ASSERT_NE(KnownProviderKey(), GlicProviderKey::Gemini());

  SwitchAssistantSelection(*profile(), prefs::AssistantSelection::kConsumer);
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeUserOptOutBrowserTest,
                       UserOptOutShowsNoNotice) {
  ASSERT_EQ(LatchedProviderKey(), GlicProviderKey::Gemini());
  EXPECT_EQ(GetProviderSwitchNotice(*profile()), GlicProviderChange::kNone);
}

// Consumer Gemini -> Gemini Enterprise (`enterprise.gemini.google.com`) resets
// effective FRE status (`geic.completed_fre` is separate from
// `prefs::kGlicCompletedFre`) while preserving the consumer onboarding pref and
// keeping the profile ready to load the Gemini Enterprise in-client FRE.
class GlicProviderSwitchNoticeGeminiToEnterpriseGeminiBrowserTest
    : public GlicProviderSwitchNoticeBrowserTest {
 public:
  GlicProviderSwitchNoticeGeminiToEnterpriseGeminiBrowserTest()
      : GlicProviderSwitchNoticeBrowserTest(
            {.policy_url = kEnterpriseGeminiPolicyUrl}) {}
};

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeGeminiToEnterpriseGeminiBrowserTest,
    PRE_GeminiToEnterpriseGeminiResetsFreAndShowsNotice) {
  ASSERT_EQ(LatchedProviderKey(), GlicProviderKey::Gemini());
  CompleteOnboarding();
  ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(profile()));
  ASSERT_EQ(KnownProviderKey(), GlicProviderKey::Gemini());
}

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeGeminiToEnterpriseGeminiBrowserTest,
    GeminiToEnterpriseGeminiResetsFreAndShowsNotice) {
  ASSERT_EQ(LatchedProviderKey(),
            GlicProviderKey::GeminiEnterprise(kEnterpriseGeminiCanonicalKey));
  EXPECT_EQ(GetProviderSwitchNotice(*profile()),
            GlicProviderChange::kGeminiToGeic);
  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(profile()));
  EXPECT_EQ(GlicEnabling::GetProfileReadyState(profile()),
            mojom::ProfileReadyState::kReady);
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(prefs::kGlicCompletedFre),
            std::to_underlying(prefs::FreStatus::kCompleted));
}

// Switching Gemini Enterprise hosts
// (`vertexaisearch.cloud.google.com/home/cid/<cid>` ->
// `enterprise.gemini.google.com/cid/<cid>`) resets FRE for the new origin while
// keeping the previous host's entry in `geic.completed_fre` for rollback.
class GlicProviderSwitchNoticeVertexToEnterpriseGeminiBrowserTest
    : public GlicProviderSwitchNoticeBrowserTest {
 public:
  GlicProviderSwitchNoticeVertexToEnterpriseGeminiBrowserTest()
      : GlicProviderSwitchNoticeBrowserTest(
            {.set_policy_in_pre_test = true,
             .pre_test_policy_url = kVertexPolicyUrl,
             .policy_url = kEnterpriseGeminiPolicyUrl}) {}
};

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeVertexToEnterpriseGeminiBrowserTest,
    PRE_VertexToEnterpriseGeminiResetsFreAndShowsNotice) {
  ASSERT_EQ(LatchedProviderKey(),
            GlicProviderKey::GeminiEnterprise(kVertexFreKey));
  CompleteOnboarding();
  ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(profile()));
  ASSERT_EQ(KnownProviderKey(),
            GlicProviderKey::GeminiEnterprise(kVertexFreKey));
}

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeVertexToEnterpriseGeminiBrowserTest,
    VertexToEnterpriseGeminiResetsFreAndShowsNotice) {
  ASSERT_EQ(LatchedProviderKey(),
            GlicProviderKey::GeminiEnterprise(kEnterpriseGeminiCanonicalKey));
  EXPECT_EQ(GetProviderSwitchNotice(*profile()),
            GlicProviderChange::kGeicToOtherGeic);
  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(profile()));
  EXPECT_EQ(GlicEnabling::GetProfileReadyState(profile()),
            mojom::ProfileReadyState::kReady);

  const base::DictValue* vertex_entry =
      profile()
          ->GetPrefs()
          ->GetDict(geic::prefs::kGeicCompletedFre)
          .FindDict(kVertexFreKey);
  ASSERT_TRUE(vertex_entry);
  EXPECT_EQ(vertex_entry->FindInt("status"),
            std::to_underlying(geic::prefs::GeicFreStatus::kCompleted));
}

// When the user triggers relaunch from the provider-change prompt, the
// post-relaunch switch notice is suppressed so the Gemini Enterprise guest
// renders its in-client FRE directly without an interstitial notice before it.
class GlicProviderSwitchNoticeGeminiToEnterpriseGeminiWithPromptBrowserTest
    : public GlicProviderSwitchNoticeBrowserTest {
 public:
  GlicProviderSwitchNoticeGeminiToEnterpriseGeminiWithPromptBrowserTest()
      : GlicProviderSwitchNoticeBrowserTest(
            {.enable_relaunch_prompt = true,
             .policy_url = kEnterpriseGeminiPolicyUrl}) {}
};

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeGeminiToEnterpriseGeminiWithPromptBrowserTest,
    PRE_RelaunchFromPromptSkipsNoticeForEnterpriseGeminiFre) {
  ASSERT_EQ(LatchedProviderKey(), GlicProviderKey::Gemini());
  CompleteOnboarding();
  SetPolicy();
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(profile()),
            GlicProviderChange::kGeminiToGeic);

  bool restarted = false;
  auto restart_override = SetRestartCallbackForTesting(
      base::BindLambdaForTesting([&] { restarted = true; }));
  MaybeRelaunchForProviderChange(profile());
  EXPECT_TRUE(restarted);
  EXPECT_EQ(KnownProviderKey(), std::nullopt);
}

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeGeminiToEnterpriseGeminiWithPromptBrowserTest,
    RelaunchFromPromptSkipsNoticeForEnterpriseGeminiFre) {
  ASSERT_EQ(LatchedProviderKey(),
            GlicProviderKey::GeminiEnterprise(kEnterpriseGeminiCanonicalKey));
  EXPECT_EQ(GetProviderSwitchNotice(*profile()), GlicProviderChange::kNone);
  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(profile()));
  EXPECT_EQ(GlicEnabling::GetProfileReadyState(profile()),
            mojom::ProfileReadyState::kReady);
}

// Opens Glic with a notice due. The `PRE_` step latches to GEiC from the
// user-scoped `GeminiEnterpriseUrl` policy and onboards to it. The policy is
// gone at the main step's startup, so it latches to Gemini with a GEiC to
// Gemini notice.
class GlicProviderSwitchNoticePanelBrowserTest : public GlicBrowserTest {
 public:
  GlicProviderSwitchNoticePanelBrowserTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kGeic, true},
         {features::kGeicProviderSwitchNotice, true},
         // For RelaunchPanelTakesPriority.
         {features::kGeicProviderChangePrompt, true}});
  }

  void SetUpInProcessBrowserTestFixture() override {
    GlicBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    if (content::IsPreTest()) {
      if (std::optional<std::string_view> pre_url = GetPreTestPolicyUrl()) {
        SetPolicyUrl(*pre_url);
      }
    } else if (std::optional<std::string_view> main_url = GetMainPolicyUrl()) {
      SetPolicyUrl(*main_url);
    }
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

 protected:
  virtual std::optional<std::string_view> GetPreTestPolicyUrl() const {
    return kPolicyUrl;
  }
  virtual std::optional<std::string_view> GetMainPolicyUrl() const {
    return std::nullopt;
  }

  void SetPolicy() { SetPolicyUrl(kPolicyUrl); }

  void SetPolicyUrl(std::string_view url) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiEnterpriseUrl,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(url), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  // The `PRE_` step's body.
  void OnboardToGeic() {
    ASSERT_NE(GetGlicProviderSpec(GetProfile()).GetProviderKeyForTesting(),
              GlicProviderKey::Gemini());
    GetGlicProviderSpec(GetProfile())
        .GetFreStore()
        .CompleteOnboarding(GetProfile());
    ASSERT_TRUE(KnownProviderKey().has_value());
    ASSERT_NE(KnownProviderKey(), GlicProviderKey::Gemini());
  }

  // Returns the known provider, or std::nullopt if none is known.
  std::optional<GlicProviderKey> KnownProviderKey() {
    const PrefService& prefs = *GetProfile()->GetPrefs();
    if (!prefs.HasPrefPath(prefs::kGlicProviderSwitchNoticeKnownProviderKey)) {
      return std::nullopt;
    }
    return GlicProviderKey::FromPrefString(
        prefs.GetString(prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  }

  GlicWebContentsManagerImpl* GetContentsManager(GlicInstanceImpl* instance) {
    return static_cast<GlicWebContentsManagerImpl*>(
        instance->host().contents_manager());
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_ContinueLoadsClient) {
  OnboardToGeic();
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       ContinueLoadsClient) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnProviderSwitchNoticeContinueClicked();

  EXPECT_EQ(KnownProviderKey(), GlicProviderKey::Gemini());
  EXPECT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_OK(WaitUntilGuestIsShowing(instance));
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_NoticePersistsAcrossReadyStateUpdates) {
  OnboardToGeic();
}

// Ready state updates while the notice is showing (e.g. from an unrelated pref
// change) don't clear it or report it again.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       NoticePersistsAcrossReadyStateUpdates) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  ClientLoadErrorCounter errors(instance->host());

  // Toggling GeminiSettings notifies ready state observers twice, ending in
  // kReady.
  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kReady);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  EXPECT_EQ(errors.count(), 0);
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_GuestErrorKeepsNotice) {
  OnboardToGeic();
}

// A guest load that fails after the notice is shown (e.g. on warmed contents)
// doesn't replace it. Once the user continues, the guest reloads and guest
// errors show normally again.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       GuestErrorKeepsNotice) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  ClientLoadErrorCounter errors(instance->host());
  GlicWebContentsManagerImpl* manager = GetContentsManager(instance);

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kSignInRequired,
  });
  EXPECT_EQ(manager->error_type(),
            mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini);
  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kDisabledByAdmin,
  });
  EXPECT_EQ(manager->error_type(),
            mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini);
  EXPECT_EQ(errors.count(), 0);

  manager->GetOverlayPageHandlerForTesting()
      ->OnProviderSwitchNoticeContinueClicked();
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_OK(WaitUntilGuestIsShowing(instance));

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kSignInRequired,
  });
  EXPECT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kSignIn, instance));
  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kDisabledByAdmin,
  });
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kDisabledByAdminWithLink, instance));
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_ContinueClearsNoticeInOtherInstance) {
  OnboardToGeic();
}

// Continuing in one instance drops the notice in other open instances.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       ContinueClearsNoticeInOtherInstance) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * first, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, first));
  // A second window keeps `first` visible, so it can't hibernate.
  BrowserWindowInterface* window = CreateAdditionalBrowserWindow();
  ASSERT_OK_AND_ASSIGN(
      GlicInstanceImpl * second,
      OpenGlicForTab(TabListInterface::From(window)->GetActiveTab()));
  ASSERT_NE(first, second);
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, second));

  GetContentsManager(second)
      ->GetOverlayPageHandlerForTesting()
      ->OnProviderSwitchNoticeContinueClicked();

  EXPECT_EQ(first->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, first));
  EXPECT_OK(WaitForGlicClient(first));
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_ReopeningKeepsNotice) {
  OnboardToGeic();
}

// Closing the panel without continuing doesn't acknowledge the notice.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       ReopeningKeepsNotice) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  PreventDeletionOnClose(instance);

  ASSERT_OK(CloseGlicForTabAndWait(tab));
  ASSERT_OK_AND_ASSIGN(instance, OpenGlicForActiveTab());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  EXPECT_NE(KnownProviderKey(), GlicProviderKey::Gemini());
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_RelaunchPanelTakesPriority) {
  OnboardToGeic();
}

// An instance created while a provider change is pending shows the relaunch
// panel instead of the notice.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       RelaunchPanelTakesPriority) {
  ASSERT_EQ(GetProviderSwitchNotice(*GetProfile()),
            GlicProviderChange::kGeicToGemini);
  SetPolicy();
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(GetProfile()),
            GlicProviderChange::kGeminiToGeic);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser,
      instance));
  EXPECT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_ShowOnlyInvokeSucceedsOnNotice) {
  OnboardToGeic();
}

// The notice is not a failed load: the client loads once the user continues.
// An invocation that only shows the panel is done once the notice is up, with
// the notice recorded as the client load error reason.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       ShowOnlyInvokeSucceedsOnNotice) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::HistogramTester histogram_tester;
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
  // It succeeded on the notice, not because the client loaded.
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kProviderSwitchNotice);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       PRE_InvokeWithPromptWaitsForContinue) {
  OnboardToGeic();
}

// An invocation that needs the client can do nothing until the user continues
// from the notice, so it waits on the visible notice instead of failing on it,
// and completes once the client loads.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticePanelBrowserTest,
                       InvokeWithPromptWaitsForContinue) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  ASSERT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kGeicToGemini);

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  // Still waiting: the notice does not end the invocation.
  WaitForDuration(base::Milliseconds(100));
  EXPECT_FALSE(success_future.IsReady());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(GetContentsManager(instance)->error_type(),
            mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini);

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnProviderSwitchNoticeContinueClicked();

  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
  EXPECT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
}

// Serves the API bundle to the guest, so its client boots as soon as the page
// loads, notice or not.
class GlicProviderSwitchNoticeApiBundleBrowserTest
    : public GlicProviderSwitchNoticePanelBrowserTest {
 public:
  GlicProviderSwitchNoticeApiBundleBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicApiBundleResource);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeApiBundleBrowserTest,
                       PRE_InvokeWithPromptWaitsForGuestLoadedBehindNotice) {
  OnboardToGeic();
}

// The guest keeps loading behind the notice, but its client doesn't connect
// there, since continuing reloads the guest. So an invocation that needs the
// client waits for the user and completes with the reloaded client.
IN_PROC_BROWSER_TEST_F(GlicProviderSwitchNoticeApiBundleBrowserTest,
                       InvokeWithPromptWaitsForGuestLoadedBehindNotice) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini, instance));
  ASSERT_TRUE(
      content::WaitForLoadStop(GetContentsManager(instance)->guest_contents()));
  // Give the client time to boot, as it would without the notice.
  WaitForDuration(base::Milliseconds(100));
  EXPECT_FALSE(instance->host().IsWebClientConnected());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  ASSERT_EQ(GetContentsManager(instance)->error_type(),
            mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini);

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  // Still waiting for the user.
  WaitForDuration(base::Milliseconds(100));
  EXPECT_FALSE(success_future.IsReady());
  EXPECT_FALSE(error_future.IsReady());

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnProviderSwitchNoticeContinueClicked();

  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
  EXPECT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
}

// Verifies the overlay switch-notice -> Gemini Enterprise in-client FRE handoff
// when transitioning from `vertexaisearch.cloud.google.com` to a trailing-slash
// `enterprise.gemini.google.com/cid/<cid>/side-panel/` policy URL.
class GlicProviderSwitchNoticeVertexToEnterpriseGeminiPanelBrowserTest
    : public GlicProviderSwitchNoticePanelBrowserTest {
 public:
  GlicProviderSwitchNoticeVertexToEnterpriseGeminiPanelBrowserTest() {
    glic_test_environment().SetFreStatusForNewProfiles(std::nullopt);
  }

 protected:
  std::optional<std::string_view> GetPreTestPolicyUrl() const override {
    return kVertexPolicyUrl;
  }
  std::optional<std::string_view> GetMainPolicyUrl() const override {
    return kEnterpriseGeminiTrailingSlashPolicyUrl;
  }
};

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeVertexToEnterpriseGeminiPanelBrowserTest,
    PRE_ContinueHandoffClearsNoticeWithFreReset) {
  OnboardToGeic();
}

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeVertexToEnterpriseGeminiPanelBrowserTest,
    ContinueHandoffClearsNoticeWithFreReset) {
  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));
  EXPECT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kReady);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeicToOtherGeic, instance));

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnProviderSwitchNoticeContinueClicked();

  EXPECT_EQ(KnownProviderKey(),
            GlicProviderKey::GeminiEnterprise(kEnterpriseGeminiCanonicalKey));
  EXPECT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));
  // No host resolver rule is set for `enterprise.gemini.google.com`, so the
  // navigation itself fails; verify the guest WebContents requested the
  // canonicalized URL with the trailing `/side-panel/` slash stripped.
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::WebContents* guest =
        GetContentsManager(instance)->guest_contents();
    if (!guest) {
      return false;
    }
    const GURL& url = guest->GetVisibleURL();
    return url.SchemeIs(url::kHttpsScheme) &&
           url.host() == "enterprise.gemini.google.com" &&
           url.path() == "/cid/abc123/side-panel";
  }));
}

// Verifies the overlay switch-notice -> Gemini Enterprise in-client FRE handoff
// when transitioning from consumer Gemini to a trailing-slash
// `enterprise.gemini.google.com/cid/<cid>/side-panel/` policy URL.
class GlicProviderSwitchNoticeGeminiToEnterpriseGeminiPanelBrowserTest
    : public GlicProviderSwitchNoticePanelBrowserTest {
 public:
  GlicProviderSwitchNoticeGeminiToEnterpriseGeminiPanelBrowserTest() {
    glic_test_environment().SetFreStatusForNewProfiles(std::nullopt);
  }

  void SetUpOnMainThread() override {
    GlicProviderSwitchNoticePanelBrowserTest::SetUpOnMainThread();
    // Avoid spawning an async default-browser check during consumer Gemini
    // onboarding in `PRE_`, which can race browser shutdown in branded builds.
    GlicLauncherConfiguration::SetCheckDefaultBrowserCallbackForTesting(
        base::DoNothing());
  }

  void TearDownOnMainThread() override {
    GlicLauncherConfiguration::SetCheckDefaultBrowserCallbackForTesting({});
    GlicProviderSwitchNoticePanelBrowserTest::TearDownOnMainThread();
  }

 protected:
  std::optional<std::string_view> GetPreTestPolicyUrl() const override {
    return std::nullopt;
  }
  std::optional<std::string_view> GetMainPolicyUrl() const override {
    return kEnterpriseGeminiTrailingSlashPolicyUrl;
  }
};

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeGeminiToEnterpriseGeminiPanelBrowserTest,
    PRE_ContinueHandoffClearsNoticeWithFreReset) {
  ASSERT_EQ(GetGlicProviderSpec(GetProfile()).GetProviderKeyForTesting(),
            GlicProviderKey::Gemini());
  GetGlicProviderSpec(GetProfile())
      .GetFreStore()
      .CompleteOnboarding(GetProfile());
  ASSERT_EQ(KnownProviderKey(), GlicProviderKey::Gemini());
}

IN_PROC_BROWSER_TEST_F(
    GlicProviderSwitchNoticeGeminiToEnterpriseGeminiPanelBrowserTest,
    ContinueHandoffClearsNoticeWithFreReset) {
  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));
  EXPECT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kReady);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kProviderSwitchNoticeGeminiToGeic, instance));

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnProviderSwitchNoticeContinueClicked();

  EXPECT_EQ(KnownProviderKey(),
            GlicProviderKey::GeminiEnterprise(kEnterpriseGeminiCanonicalKey));
  EXPECT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));
  // No host resolver rule is set for `enterprise.gemini.google.com`, so the
  // navigation itself fails; verify the guest WebContents requested the
  // canonicalized URL with the trailing `/side-panel/` slash stripped.
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::WebContents* guest =
        GetContentsManager(instance)->guest_contents();
    if (!guest) {
      return false;
    }
    const GURL& url = guest->GetVisibleURL();
    return url.SchemeIs(url::kHttpsScheme) &&
           url.host() == "enterprise.gemini.google.com" &&
           url.path() == "/cid/abc123/side-panel";
  }));
}

// A personal profile on a browser with a machine-scoped `GeminiEnterpriseUrl`
// policy, which hasn't chosen a provider, so it's latched to Gemini Enterprise
// and asked which provider to use. The policy URL's allowlisted host resolves
// to the test server, so the Gemini Enterprise client loads.
class GlicAssistantChoicePromptBrowserTest : public GlicBrowserTest {
 public:
  GlicAssistantChoicePromptBrowserTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kGeic, true},
         {features::kGeicSidePanelAssistantChoice, true},
         {features::kGeicProviderSwitchNotice, true},
         {features::kGeicProviderChangePrompt, true}});
    // Must be configured before `GlicBrowserTest::SetUpCommandLine()` binds the
    // HTTPS test server.
    embedded_https_test_server().SetCertHostnames({kPolicyHost, "127.0.0.1"});
  }

  // GlicBrowserTest:
  void SetUpInProcessBrowserTestFixture() override {
    GlicBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    SetPolicy();
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule(kPolicyHost, "127.0.0.1");
  }

 protected:
  static constexpr char kPolicyHost[] = "business.gemini.google";

  // The test server's guest page, on the allowlisted Gemini Enterprise host.
  GURL PolicyUrl() {
    GURL::Replacements replacements;
    replacements.SetHostStr(kPolicyHost);
    return GetGuestURL().ReplaceComponents(replacements);
  }

  void SetPolicy() {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiEnterpriseUrl,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(PolicyUrl().spec()),
                 nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  void RemovePolicy() {
    policy_provider_.UpdateChromePolicy(policy::PolicyMap());
  }

  int AssistantSelection() const {
    return GetProfile()->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection);
  }

  GlicWebContentsManagerImpl* GetContentsManager(GlicInstanceImpl* instance) {
    return static_cast<GlicWebContentsManagerImpl*>(
        instance->host().contents_manager());
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// "Switch to Gemini Enterprise" keeps the latched provider, so no relaunch is
// needed and the client loads.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       AcceptLoadsClientWithoutRelaunch) {
  int restart_count = 0;
  base::AutoReset<base::RepeatingClosure> reset_restart =
      SetRestartCallbackForTesting(
          base::BindLambdaForTesting([&] { ++restart_count; }));
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*GetProfile()),
            GlicProvider::kGeminiEnterprise);
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(GetProfile()),
            GlicProviderChange::kNone);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kAssistantChoicePrompt);

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceAcceptClicked();

  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_EQ(GlicEnabling::GetPendingProviderChange(GetProfile()),
            GlicProviderChange::kNone);
  EXPECT_EQ(instance->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_OK(WaitUntilGuestIsShowing(instance));
  EXPECT_EQ(restart_count, 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.AssistantChoice", 1);
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.AssistantChoice.SwitchClicked"),
      1);
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.AssistantChoice.NotNowClicked"),
      0);
}

// "Not now" chooses consumer Gemini, which the profile isn't latched to, so it
// shows the relaunch panel for that choice, and Chrome restarts only when the
// user clicks "Relaunch Chrome".
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       DeclineShowsRelaunchToGeminiPanel) {
  int restart_count = 0;
  base::AutoReset<base::RepeatingClosure> reset_restart =
      SetRestartCallbackForTesting(
          base::BindLambdaForTesting([&] { ++restart_count; }));
  base::UserActionTester user_action_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));

  auto* page_handler =
      GetContentsManager(instance)->GetOverlayPageHandlerForTesting();
  page_handler->OnAssistantChoiceDeclineClicked();
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.AssistantChoice.NotNowClicked"),
      1);
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.AssistantChoice.SwitchClicked"),
      0);

  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_EQ(instance->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kRelaunchToGemini);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeicToGeminiUserInitiated,
      instance));
  EXPECT_EQ(restart_count, 0);

  page_handler->OnRelaunchClicked();
  EXPECT_EQ(restart_count, 1);
}

// Closing without choosing keeps the selection `kAuto`, so reopening asks
// again.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       ReopeningWithoutChoiceKeepsPrompt) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));

  ASSERT_OK(CloseGlicForTabAndWait(tab));
  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kAuto));

  ASSERT_OK_AND_ASSIGN(instance, OpenGlicForActiveTab());
  EXPECT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
}

// Choosing in one instance updates other open instances.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       DeclineShowsRelaunchPanelInOtherInstance) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * first, OpenGlicForActiveTab());
  ASSERT_OK(
      WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice, first));
  // A second window keeps `first` visible, so it can't hibernate.
  BrowserWindowInterface* window = CreateAdditionalBrowserWindow();
  ASSERT_OK_AND_ASSIGN(
      GlicInstanceImpl * second,
      OpenGlicForTab(TabListInterface::From(window)->GetActiveTab()));
  ASSERT_NE(first, second);
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     second));

  GetContentsManager(second)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();

  EXPECT_EQ(first->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kRelaunchToGemini);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeicToGeminiUserInitiated,
      first));
}

// A new instance after "Not now" shows the same relaunch panel instead of the
// generic one for the pending change to Gemini.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       NewInstanceAfterDeclineShowsRelaunchToGeminiPanel) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();
  const InstanceId first_id = instance->id();
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  BrowserWindowInterface* window = CreateAdditionalBrowserWindow();
  ASSERT_OK_AND_ASSIGN(
      GlicInstanceImpl * other,
      OpenGlicForTab(TabListInterface::From(window)->GetActiveTab()));
  ASSERT_NE(other->id(), first_id);
  EXPECT_EQ(other->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kRelaunchToGemini);
  EXPECT_EQ(other->host().provider_change_state().pending_provider_change(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeicToGeminiUserInitiated,
      other));
}

// If the profile can no longer choose (here the policy was removed), the
// buttons still drop the prompt instead of doing nothing.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       AcceptAfterLosingEligibilityDropsPrompt) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  RemovePolicy();
  ASSERT_EQ(GetAssistantChoiceState(*GetProfile()),
            AssistantChoiceState::kNone);

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceAcceptClicked();

  EXPECT_EQ(instance->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kNone);
  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
}

IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       DeclineAfterLosingEligibilityDropsPrompt) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  RemovePolicy();
  ASSERT_EQ(GetAssistantChoiceState(*GetProfile()),
            AssistantChoiceState::kNone);

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();

  EXPECT_EQ(instance->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kNone);
  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
}

// The prompt is not a failed load: an invocation that only shows the panel is
// done once the prompt is up.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       ShowOnlyInvokeSucceedsOnPrompt) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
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
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kAssistantChoicePrompt);
  EXPECT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
}

// An invocation that needs the client waits for the user to choose, and
// completes once the latched Gemini Enterprise client loads.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       InvokeWithPromptWaitsForAccept) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  // Still waiting: the prompt does not end the invocation.
  WaitForDuration(base::Milliseconds(100));
  EXPECT_FALSE(success_future.IsReady());
  EXPECT_FALSE(error_future.IsReady());

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceAcceptClicked();

  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
}

// If the choice needs a relaunch, the client can't load until then, so an
// invocation waiting on the prompt fails instead of waiting until it times out.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoicePromptBrowserTest,
                       InvokeWithPromptFailsWhenChoiceNeedsRelaunch) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));
  WaitForDuration(base::Milliseconds(100));
  ASSERT_FALSE(error_future.IsReady());

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(success_future.IsReady());
}

// Like `GlicAssistantChoicePromptBrowserTest`, but the profile is latched to
// consumer Gemini, e.g. because the admin set the policy after Chrome launched.
class GlicAssistantChoiceLatchedToGeminiBrowserTest
    : public GlicAssistantChoicePromptBrowserTest {
 private:
  ScopedGlicProviderOverride gemini_latch_{GlicProvider::kGemini};
};

// Serves the API bundle to the guest, so its client boots as soon as the page
// loads, prompt or not.
class GlicAssistantChoiceApiBundleBrowserTest
    : public GlicAssistantChoiceLatchedToGeminiBrowserTest {
 public:
  GlicAssistantChoiceApiBundleBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicApiBundleResource);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// The guest keeps loading behind the prompt, but its client doesn't connect
// there, since choosing reloads the guest. So an invocation that needs the
// client waits for the user and completes with the reloaded client.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceApiBundleBrowserTest,
                       InvokeWithPromptWaitsForGuestLoadedBehindPrompt) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  ASSERT_TRUE(
      content::WaitForLoadStop(GetContentsManager(instance)->guest_contents()));
  // Give the client time to boot, as it would without the prompt.
  WaitForDuration(base::Milliseconds(100));
  EXPECT_FALSE(instance->host().IsWebClientConnected());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  // Still waiting for the user.
  WaitForDuration(base::Milliseconds(100));
  EXPECT_FALSE(success_future.IsReady());
  EXPECT_FALSE(error_future.IsReady());

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();

  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
}

// Like `InvokeWithPromptFailsWhenChoiceNeedsRelaunch`, but the guest already
// loaded behind the prompt. Its client doesn't connect behind the relaunch
// panel either.
IN_PROC_BROWSER_TEST_F(
    GlicAssistantChoiceApiBundleBrowserTest,
    InvokeWithPromptFailsWhenChoiceNeedsRelaunchAfterGuestLoad) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  ASSERT_TRUE(
      content::WaitForLoadStop(GetContentsManager(instance)->guest_contents()));

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));
  WaitForDuration(base::Milliseconds(100));
  ASSERT_FALSE(error_future.IsReady());

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceAcceptClicked();

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(success_future.IsReady());
  EXPECT_FALSE(instance->host().IsWebClientConnected());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kPendingProviderChange);
}

// Like `GlicAssistantChoiceLatchedToGeminiBrowserTest`, but an ineligible
// profile isn't anchored, so it shows the transient unavailable panel.
class GlicAssistantChoiceNotAnchoredBrowserTest
    : public GlicAssistantChoiceLatchedToGeminiBrowserTest {
 public:
  GlicAssistantChoiceNotAnchoredBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kGlicAnchorEntryPointForOnboardedUsers);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// If the profile became ineligible while the prompt was up, its error panel
// replaces the prompt once the user chooses, even though that error is
// transient.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceNotAnchoredBrowserTest,
                       DeclineShowsUnavailableAfterLosingCapability) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  base::HistogramTester histogram_tester;
  SetGlicCapability(GetProfile(), false);
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kIneligible);

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();

  EXPECT_OK(
      WaitForOverlayErrorPanel(mojom::ErrorPanelType::kUnavailable, instance));
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.AssistantChoice", 1);
}

// "Not now" keeps the latched provider, so the client loads.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceLatchedToGeminiBrowserTest,
                       DeclineLoadsClient) {
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*GetProfile()),
            GlicProvider::kGemini);
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(GetProfile()),
            GlicProviderChange::kGeminiToGeic);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  EXPECT_EQ(instance->host().provider_change_state().pending_provider_change(),
            GlicProviderChange::kNone);

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();

  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_EQ(instance->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_OK(WaitUntilGuestIsShowing(instance));
}

// Switching shows the relaunch panel, in this and other open instances, and
// Chrome restarts only when the user clicks "Relaunch Chrome".
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceLatchedToGeminiBrowserTest,
                       AcceptShowsRelaunchPanel) {
  int restart_count = 0;
  base::AutoReset<base::RepeatingClosure> reset_restart =
      SetRestartCallbackForTesting(
          base::BindLambdaForTesting([&] { ++restart_count; }));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * first, OpenGlicForActiveTab());
  ASSERT_OK(
      WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice, first));
  BrowserWindowInterface* window = CreateAdditionalBrowserWindow();
  ASSERT_OK_AND_ASSIGN(
      GlicInstanceImpl * second,
      OpenGlicForTab(TabListInterface::From(window)->GetActiveTab()));
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     second));

  base::HistogramTester histogram_tester;
  GetContentsManager(second)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceAcceptClicked();

  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_EQ(restart_count, 0);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicUserInitiated,
      second));
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicUserInitiated,
      first));
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.AssistantChoice", 2);

  GetContentsManager(second)
      ->GetOverlayPageHandlerForTesting()
      ->OnRelaunchClicked();
  EXPECT_EQ(restart_count, 1);
}

// A new instance after the user switched shows the same relaunch panel.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceLatchedToGeminiBrowserTest,
                       NewInstanceAfterAcceptShowsRelaunchPanel) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceAcceptClicked();
  const InstanceId first_id = instance->id();
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  BrowserWindowInterface* window = CreateAdditionalBrowserWindow();
  ASSERT_OK_AND_ASSIGN(
      GlicInstanceImpl * other,
      OpenGlicForTab(TabListInterface::From(window)->GetActiveTab()));
  ASSERT_NE(other->id(), first_id);
  EXPECT_EQ(other->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kRelaunchToGeminiEnterprise);
  EXPECT_EQ(other->host().provider_change_state().pending_provider_change(),
            GlicProviderChange::kNone);
  EXPECT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicUserInitiated,
      other));
}

// The user switches to Gemini Enterprise, closes the side panel, reopens it
// (showing the relaunch prompt), then selects Gemini again before relaunching
// (e.g. in Settings). The reopened side panel drops the prompt and loads the
// client.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceLatchedToGeminiBrowserTest,
                       NewInstanceAfterAcceptThenUndoLoadsClient) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceAcceptClicked();
  const InstanceId first_id = instance->id();
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  BrowserWindowInterface* window = CreateAdditionalBrowserWindow();
  ASSERT_OK_AND_ASSIGN(
      GlicInstanceImpl * other,
      OpenGlicForTab(TabListInterface::From(window)->GetActiveTab()));
  ASSERT_NE(other->id(), first_id);
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicUserInitiated,
      other));

  GetProfile()->GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kConsumer));

  EXPECT_EQ(other->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, other));
  EXPECT_OK(WaitUntilGuestIsShowing(other));
}

// Selecting Gemini again before relaunch (e.g. in Settings) drops the relaunch
// panel and loads the client. While the relaunch panel is up, choice IPCs are
// ignored.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceLatchedToGeminiBrowserTest,
                       AcceptThenUndoBeforeRelaunchLoadsClient) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));

  auto* page_handler =
      GetContentsManager(instance)->GetOverlayPageHandlerForTesting();
  page_handler->OnAssistantChoiceAcceptClicked();
  ASSERT_OK(WaitForOverlayErrorPanel(
      mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicUserInitiated,
      instance));
  ASSERT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  page_handler->OnAssistantChoiceDeclineClicked();
  EXPECT_EQ(AssistantSelection(),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  // The ignored click on the relaunch panel isn't recorded.
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.AssistantChoice.SwitchClicked"),
      1);
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.AssistantChoice.NotNowClicked"),
      0);

  GetProfile()->GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kConsumer));

  EXPECT_EQ(instance->host().provider_change_state().assistant_choice(),
            AssistantChoiceState::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
  EXPECT_OK(WaitUntilGuestIsShowing(instance));
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.PendingProviderChange", 1);
}

// The prompt takes priority over a due provider switch notice (e.g. the user
// used Gemini Enterprise before the prompt), and declining acknowledges it.
IN_PROC_BROWSER_TEST_F(GlicAssistantChoiceLatchedToGeminiBrowserTest,
                       TakesPriorityOverProviderSwitchNotice) {
  GetProfile()->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, PolicyUrl().spec());
  ASSERT_EQ(GetProviderSwitchNotice(*GetProfile()),
            GlicProviderChange::kGeicToGemini);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kAssistantChoice,
                                     instance));
  EXPECT_EQ(instance->host().provider_change_state().provider_switch_notice(),
            GlicProviderChange::kNone);

  GetContentsManager(instance)
      ->GetOverlayPageHandlerForTesting()
      ->OnAssistantChoiceDeclineClicked();

  EXPECT_EQ(GetProviderSwitchNotice(*GetProfile()), GlicProviderChange::kNone);
  EXPECT_OK(WaitForErrorPanelType(std::nullopt, instance));
}

}  // namespace
}  // namespace glic
