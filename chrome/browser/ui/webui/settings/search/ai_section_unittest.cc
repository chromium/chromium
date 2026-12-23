// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/ai_section.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/enterprise/browser_management/management_identity.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch_factory.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/compose/buildflags.h"
#include "components/contextual_tasks/public/features.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/skills/features.h"
#include "components/strings/grit/components_strings.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "media/base/media_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(ENABLE_COMPOSE)
#include "chrome/browser/compose/compose_enabling.h"
#include "components/compose/core/browser/compose_features.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ui/webui/settings/on_device_ai_settings_handler.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/ash/test/glic_user_session_test_helper.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Not;

using AiSectionTest = SettingsSectionTestBase<AiSection>;

TEST_F(AiSectionTest, GuestRegistersNothing) {
  base::test::ScopedFeatureList feature_list(
      optimization_guide::features::kAiSettingsPageForceAvailable);
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  profile().SetGuestSession(true);
#endif
  RegisterItems();
  EXPECT_THAT(GetIds(), IsEmpty());
}

#if !BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(AiSectionTest, AllFeaturesDisabledRegistersNothing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {optimization_guide::features::kAiSettingsPageForceAvailable,
           contextual_cueing::kContextualCueingV2, features::kIndigo,
           features::kGoogleSearchAiModeWorkspace, features::kSkillsEnabled,
           features::kAgents});
  RegisterItems();
  EXPECT_THAT(GetIds(), IsEmpty());
}
#endif

TEST_F(AiSectionTest, RegistersForceAvailableFeatureItems) {
  base::test::ScopedFeatureList feature_list(
      optimization_guide::features::kAiSettingsPageForceAvailable);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kAi));
  EXPECT_THAT(GetIds(), Contains(SettingId::kAutomatedPasswordChange));
  EXPECT_THAT(GetIds(), Contains(SettingId::kHelpMeWrite));
  EXPECT_THAT(GetIds(), Contains(SettingId::kAiSuggestions));
  EXPECT_THAT(GetIds(), Contains(SettingId::kShowAiSuggestions));
  EXPECT_THAT(GetIds(), Contains(SettingId::kSkills));
  EXPECT_THAT(GetIds(), Contains(SettingId::kEnableSkills));
  EXPECT_THAT(GetIds(), Contains(SettingId::kSkillsGallery));
  EXPECT_THAT(GetIds(), Contains(SettingId::kTalkToType));
  EXPECT_THAT(GetIds(), Contains(SettingId::kTalkToTypeShortcut));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kTalkToTypeOnDeviceModel)));
  EXPECT_THAT(GetIds(), Contains(SettingId::kIndigo));
  EXPECT_THAT(GetIds(), Contains(SettingId::kAiModeConnectedApps));

  const SettingsSearchItem& ai = GetItem(SettingId::kAi);
  EXPECT_EQ("/ai", ai.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
            ai.GetTitle());
  EXPECT_THAT(ai.breadcrumbs(), IsEmpty());
  EXPECT_EQ(GetSynonyms(IDS_SETTINGS_TAG_AI_CONTROLS), ai.GetSynonyms());

  const SettingsSearchItem& help_me_write = GetItem(SettingId::kHelpMeWrite);
  EXPECT_EQ("/ai/helpMeWrite", help_me_write.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_COMPOSE_SUGGESTION_MAIN_TEXT),
            help_me_write.GetTitle());
  EXPECT_THAT(help_me_write.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE)));
  EXPECT_EQ(GetSynonyms(IDS_SETTINGS_TAG_HELP_ME_WRITE),
            help_me_write.GetSynonyms());

  const SettingsSearchItem& skills_gallery = GetItem(SettingId::kSkillsGallery);
  EXPECT_EQ("/ai/skills", skills_gallery.route_path());
  EXPECT_THAT(
      skills_gallery.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_SKILLS_SETTING_LABEL_V2)));

  const SettingsSearchItem& dictation_shortcut =
      GetItem(SettingId::kTalkToTypeShortcut);
  EXPECT_EQ("/ai/dictation", dictation_shortcut.route_path());
  EXPECT_THAT(
      dictation_shortcut.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_DICTATION_SETTING_LABEL)));

  const SettingsSearchItem& indigo = GetItem(SettingId::kIndigo);
  EXPECT_EQ("/ai", indigo.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_INDIGO_SETTINGS_LABEL),
            indigo.GetTitle());
}

TEST_F(AiSectionTest, FeatureFlagsGateStaticItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {contextual_cueing::kContextualCueingV2, features::kIndigo},
      {optimization_guide::features::kAiSettingsPageForceAvailable,
       features::kGoogleSearchAiModeWorkspace});
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kAi));
  EXPECT_THAT(GetIds(), Contains(SettingId::kAiSuggestions));
  EXPECT_THAT(GetIds(), Contains(SettingId::kShowAiSuggestions));
  EXPECT_THAT(GetIds(), Contains(SettingId::kIndigo));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAiModeConnectedApps)));
}

#if BUILDFLAG(ENABLE_COMPOSE)
TEST_F(AiSectionTest, RegistersHelpMeWriteProactiveNudgeItems) {
  auto compose_override = ComposeEnabling::ScopedEnableComposeForTesting();
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        compose::features::kEnableComposeProactiveNudge);
    RegisterItems();

    EXPECT_THAT(GetIds(), Contains(SettingId::kHelpMeWrite));
    EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOfferWritingHelp)));
    EXPECT_THAT(GetIds(),
                Not(Contains(SettingId::kOfferWritingHelpDisabledSites)));
  }
  {
    base::test::ScopedFeatureList feature_list(
        compose::features::kEnableComposeProactiveNudge);
    RegisterItems();

    ASSERT_THAT(GetIds(), Contains(SettingId::kHelpMeWrite));
    EXPECT_THAT(GetIds(), Contains(SettingId::kOfferWritingHelp));
    EXPECT_THAT(GetIds(), Contains(SettingId::kOfferWritingHelpDisabledSites));

    const SettingsSearchItem& offer = GetItem(SettingId::kOfferWritingHelp);
    EXPECT_EQ("/ai/helpMeWrite", offer.route_path());
    EXPECT_EQ(
        l10n_util::GetStringUTF16(IDS_SETTINGS_OFFER_WRITING_HELP_TOGGLE_LABEL),
        offer.GetTitle());
    EXPECT_THAT(
        offer.breadcrumbs(),
        ElementsAre(
            l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
            l10n_util::GetStringUTF16(IDS_COMPOSE_SUGGESTION_MAIN_TEXT)));

    const SettingsSearchItem& disabled_sites =
        GetItem(SettingId::kOfferWritingHelpDisabledSites);
    EXPECT_EQ("/ai/helpMeWrite", disabled_sites.route_path());
    EXPECT_EQ(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_OFFER_WRITING_HELP_DISABLED_SITES_LABEL_V2),
              disabled_sites.GetTitle());
  }
}
#endif

TEST_F(AiSectionTest, RegistersAiModeSearchItemsWhenSmartTabSharingEnabled) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {optimization_guide::features::kAiSettingsPageForceAvailable},
        {contextual_tasks::
             kContextualTasksContextSmartTabSharingDefaultOnAvailability});
    RegisterItems();
    EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAiModeShareOpenTabs)));
    EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAiModeNeverShareSites)));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasksForceEntryPointEligibility, {}},
         {contextual_tasks::kContextualTasksContext,
          {{contextual_tasks::kContextualTasksContextSmartTabSharing.name,
            "true"}}},
         {contextual_tasks::
              kContextualTasksContextSmartTabSharingDefaultOnAvailability,
          {}}},
        {});
    RegisterItems();

    ASSERT_THAT(GetIds(), Contains(SettingId::kAiModeShareOpenTabs));
    ASSERT_THAT(GetIds(), Contains(SettingId::kAiModeNeverShareSites));
    const SettingsSearchItem& share_tabs =
        GetItem(SettingId::kAiModeShareOpenTabs);
    EXPECT_EQ("/ai", share_tabs.route_path());
    EXPECT_EQ(
        l10n_util::GetStringUTF16(
            IDS_STS_SETTINGS_OPTION_1_SHARE_OPEN_TABS_FOR_EVERY_THREAD_V3),
        share_tabs.GetTitle());
    EXPECT_THAT(share_tabs.breadcrumbs(),
                ElementsAre(l10n_util::GetStringUTF16(
                    IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE)));

    const SettingsSearchItem& never_share =
        GetItem(SettingId::kAiModeNeverShareSites);
    EXPECT_EQ("/ai", never_share.route_path());
    EXPECT_EQ(l10n_util::GetStringUTF16(
                  IDS_STS_SETTINGS_OPTION_1_NEVER_SHARE_THESE_SITES),
              never_share.GetTitle());
    EXPECT_THAT(never_share.breadcrumbs(),
                ElementsAre(l10n_util::GetStringUTF16(
                    IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE)));
  }
}

TEST_F(AiSectionTest, RegistersTalkToTypeOnDeviceModelWhenDictationReady) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{dictation::kDictation,
        {{dictation::kUseComponentExtension.name, "false"}}},
       {dictation::kDictationOnDeviceSetting, {}}},
      {});
  TestingProfile dictation_profile;
  base::ScopedClosureRunner reset_section(
      base::BindOnce(&AiSectionTest::ResetSection, base::Unretained(this)));
  dictation_profile.GetPrefs()->SetBoolean(
      prefs::kPrefDictationOnboardingCompleted, true);

  RegisterItems(&dictation_profile);

  ASSERT_THAT(GetIds(), Contains(SettingId::kTalkToTypeOnDeviceModel));
  const SettingsSearchItem& on_device =
      GetItem(SettingId::kTalkToTypeOnDeviceModel);
  EXPECT_EQ("/ai/dictation", on_device.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_DICTATION_ON_DEVICE_LABEL),
            on_device.GetTitle());
  EXPECT_THAT(
      on_device.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_DICTATION_SETTING_LABEL)));
}

TEST_F(AiSectionTest, RegistersAgentsItemsWhenFeatureEnabled) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kAgents);
    TestingProfile agents_profile;
    base::ScopedClosureRunner reset_section(
        base::BindOnce(&AiSectionTest::ResetSection, base::Unretained(this)));
    RegisterItems(&agents_profile);
    EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAiAgents)));
    EXPECT_THAT(GetIds(),
                Not(Contains(SettingId::kAiAgentsAutoApprovePermissions)));
  }
  {
    base::test::ScopedFeatureList feature_list(features::kAgents);
    // AgentServiceFactory caches its null result per BrowserContext, so test
    // with a fresh profile created while the feature is enabled.
    TestingProfile agents_profile;
    base::ScopedClosureRunner reset_section(
        base::BindOnce(&AiSectionTest::ResetSection, base::Unretained(this)));
    RegisterItems(&agents_profile);

    ASSERT_THAT(GetIds(), Contains(SettingId::kAiAgents));
    ASSERT_THAT(GetIds(), Contains(SettingId::kAiAgentsAutoApprovePermissions));
    const SettingsSearchItem& agents_item = GetItem(SettingId::kAiAgents);
    const SettingsSearchItem& auto_approve_item =
        GetItem(SettingId::kAiAgentsAutoApprovePermissions);
    EXPECT_EQ("/ai/agents", agents_item.route_path());
    EXPECT_EQ("/ai/agents", auto_approve_item.route_path());
    EXPECT_THAT(
        auto_approve_item.breadcrumbs(),
        ElementsAre(
            l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
            l10n_util::GetStringUTF16(IDS_SETTINGS_AGENTS_SETTING_LABEL)));
  }
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(AiSectionTest, OnDeviceAiAdvancedSettingsEnabled) {
  base::test::ScopedFeatureList feature_list(
      features::kOnDeviceModelAdvancedSettings);
  RegisterItems();

  const SettingsSearchItem& on_device_ai = GetItem(SettingId::kOnDeviceAi);
  EXPECT_EQ("/ai/onDeviceAi", on_device_ai.route_path());
  EXPECT_THAT(on_device_ai.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE)));
  EXPECT_EQ(GetSynonyms(IDS_SETTINGS_TAG_ON_DEVICE_AI),
            on_device_ai.GetSynonyms());

  const SettingsSearchItem& use_on_device_ai =
      GetItem(SettingId::kUseOnDeviceAi);
  EXPECT_EQ("/ai/onDeviceAi", use_on_device_ai.route_path());
  EXPECT_THAT(
      use_on_device_ai.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(
              IDS_SETTINGS_SYSTEM_FEATURE_ON_DEVICE_AI_ENABLED_LABEL)));

  const SettingsSearchItem& models = GetItem(SettingId::kOnDeviceAiModels);
  EXPECT_EQ("/ai/onDeviceAi", models.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_ON_DEVICE_AI_MODELS_HEADER),
            models.GetTitle());
}

TEST_F(AiSectionTest, OnDeviceAiAdvancedSettingsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kOnDeviceModelAdvancedSettings);
  RegisterItems();

  const SettingsSearchItem& on_device_ai = GetItem(SettingId::kOnDeviceAi);
  EXPECT_EQ("/ai", on_device_ai.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_ON_DEVICE_AI_MODELS_TOGGLE_LABEL),
      on_device_ai.GetTitle());
  EXPECT_EQ(GetSynonyms(IDS_SETTINGS_TAG_ON_DEVICE_AI),
            on_device_ai.GetSynonyms());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kUseOnDeviceAi)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnDeviceAiModels)));
}
#endif

TEST_F(AiSectionTest, NonGlicEligibleProfileRegistersNoGlicItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kIndigo},
      {optimization_guide::features::kAiSettingsPageForceAvailable,
       features::kGlic});
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kAi));
  EXPECT_THAT(GetIds(), Contains(SettingId::kIndigo));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGemini)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiEnterprise)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiTabStripButton)));
}

struct ScopedFeatures {
  ScopedFeatures(std::vector<base::test::FeatureRefAndParams> enabled_features,
                 std::vector<base::test::FeatureRef> disabled_features) {
    if (!enabled_features.empty() || !disabled_features.empty()) {
      feature_list.InitWithFeaturesAndParameters(enabled_features,
                                                 disabled_features);
    }
  }
  base::test::ScopedFeatureList feature_list;
};

// Does not inherit from `SettingsSectionTestBase<AiSection>` because
// `GlicUnitTestEnvironment` and `ScopedFeatures` must initialize before
// `BrowserTaskEnvironment`, and Glic requires `TestingProfileManager` (and
// `GlicUserSessionTestHelper` on ChromeOS) before creating its profile.
class AiSectionGlicTest : public testing::Test {
 protected:
  explicit AiSectionGlicTest(
      const glic::GlicTestEnvironmentConfig& config = {},
      std::vector<base::test::FeatureRefAndParams> enabled_features = {},
      std::vector<base::test::FeatureRef> disabled_features = {})
      : glic_test_env_(config),
        scoped_features_(std::move(enabled_features),
                         std::move(disabled_features)) {}

  void SetUp() override {
    TestingProfileManager* testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PreProfileSetUp(
        testing_profile_manager->profile_manager());
#endif
    profile_ = testing_profile_manager->CreateTestingProfile(
        TestingProfile::kDefaultProfileUserName,
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories());
    glic_test_env_.SetupProfile(profile_);
  }

  void TearDown() override {
    section_.reset();
    registry_.reset();
    if (PrefService* local_state =
            TestingBrowserProcess::GetGlobal()->local_state()) {
      local_state->ClearPref(glic::prefs::kGlicLauncherEnabled);
      local_state->ClearPref(glic::prefs::kGlicLauncherHotkey);
      local_state->ClearPref(glic::prefs::kGlicSelectionHotkey);
    }
    profile_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PostProfileTearDown();
#endif
  }

  void RegisterItems() {
    section_.reset();
    registry_.emplace();
    section_ = std::make_unique<AiSection>(&*registry_, profile_);
  }

  std::vector<SettingId> GetIds() const {
    std::vector<SettingId> ids;
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      ids.push_back(item->id());
    }
    return ids;
  }

  const SettingsSearchItem& GetItem(SettingId id) const {
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      if (item->id() == id) {
        return *item;
      }
    }
    NOTREACHED();
  }

  TestingProfile* profile() { return profile_; }

 private:
  glic::GlicUnitTestEnvironment glic_test_env_;
  ScopedFeatures scoped_features_;
  content::BrowserTaskEnvironment task_environment_;
#if BUILDFLAG(IS_CHROMEOS)
  ash::GlicUserSessionTestHelper glic_user_session_test_helper_;
#endif
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::optional<SettingsSearchRegistry> registry_{std::in_place};
  std::unique_ptr<AiSection> section_;
};

TEST_F(AiSectionGlicTest, RegistersGeminiItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicDefaultTabContextSetting,
       features::kGlicDaisyChainNewTabs, features::kFedCmEmbedderInitiatedLogin,
       features::kGlicExtensions, features::kGlicHotkeyLocalScope,
       features::kGlicPersonalContext, features::kGlicShakeTrigger,
       media::kHeadlessLiveCaption,
       media::kLiveCaptionSpeechRecognitionSmallExpertModel},
      {});
  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kGemini));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiEnterprise)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiSwitchProvider)));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiTabStripButton));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiOsWidget));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiHotkeyGlobalScope));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiNavigationShortcut));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiClosedCaptioning));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiKeepSidePanelOpenOnNewTabs));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiShakeTrigger));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiLocation));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiMicrophone));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiShareCurrentTab));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiMediaUnderstanding));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiLoginPermissions));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiHistory));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiConnectedApps));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiPersonalContext));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiInstructions)));

  const SettingsSearchItem& gemini = GetItem(SettingId::kGemini);
  EXPECT_EQ("/ai/gemini", gemini.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_PAGE_TITLE),
            gemini.GetTitle());
  EXPECT_THAT(gemini.breadcrumbs(), ElementsAre(l10n_util::GetStringUTF16(
                                        IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE)));
  EXPECT_EQ(GetSynonyms(IDS_SETTINGS_TAG_GEMINI), gemini.GetSynonyms());

  const SettingsSearchItem& os_widget = GetItem(SettingId::kGeminiOsWidget);
  EXPECT_EQ("/ai/gemini", os_widget.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_GLIC_OS_WIDGET_TOGGLE_SHORTCUT_EXCLUDED),
            os_widget.GetTitle());
  EXPECT_THAT(
      os_widget.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_PAGE_TITLE)));

  const SettingsSearchItem& share_tab =
      GetItem(SettingId::kGeminiShareCurrentTab);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_GLIC_PERMISSIONS_DEFAULT_TAB_ACCESS_TOGGLE),
            share_tab.GetTitle());

  const SettingsSearchItem& login_permissions =
      GetItem(SettingId::kGeminiLoginPermissions);
  EXPECT_EQ("/ai/gemini/login", login_permissions.route_path());
  EXPECT_THAT(
      login_permissions.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_PAGE_TITLE)));
}

TEST_F(AiSectionGlicTest, GeminiFlagOffFallbacksAndInstructionsLink) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicGeminiInstructions},
      {features::kGlicDefaultTabContextSetting,
       features::kGlicDaisyChainNewTabs, features::kFedCmEmbedderInitiatedLogin,
       features::kGlicExtensions, features::kGlicHotkeyLocalScope,
       features::kGlicPersonalContext, features::kGlicShakeTrigger,
       media::kHeadlessLiveCaption});
  RegisterItems();

  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_OS_WIDGET_TOGGLE),
            GetItem(SettingId::kGeminiOsWidget).GetTitle());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_GLIC_PERMISSIONS_TAB_ACCESS_TOGGLE),
            GetItem(SettingId::kGeminiShareCurrentTab).GetTitle());
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiInstructions));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiPersonalContext)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiHotkeyGlobalScope)));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kGeminiKeepSidePanelOpenOnNewTabs)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiLoginPermissions)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiConnectedApps)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiShakeTrigger)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiMediaUnderstanding)));
}

class AiSectionGlicLiveDisabledTest : public AiSectionGlicTest {
 protected:
  AiSectionGlicLiveDisabledTest()
      : AiSectionGlicTest(/*config=*/{},
                          /*enabled_features=*/{},
                          /*disabled_features=*/{features::kGlicLiveMode}) {}
};

TEST_F(AiSectionGlicLiveDisabledTest,
       LiveIneligibleHidesCaptioningAndGatesMicrophoneOnAdminDisable) {
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kGemini));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiClosedCaptioning)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiMicrophone)));

  // When disallowed by admin, glic_subpage.html.ts renders the disabled
  // microphone toggle unconditionally, while closed captioning stays hidden.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiMicrophone));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiClosedCaptioning)));

  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiMicrophone)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiClosedCaptioning)));
}

TEST_F(AiSectionGlicTest, SelectTextItemsAndQuickAnswersGating) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicSelectionPrompt,
                                   features::kQuickAnswersSelectionSuggestions},
                                  {});
    RegisterItems();

    EXPECT_THAT(GetIds(), Contains(SettingId::kSelectTextToAskGemini));
    EXPECT_THAT(GetIds(), Contains(SettingId::kSelectTextExplain));
    EXPECT_THAT(GetIds(), Contains(SettingId::kSelectTextBlockedSites));
    const SettingsSearchItem& blocked =
        GetItem(SettingId::kSelectTextBlockedSites);
    EXPECT_EQ("/ai/inlineCueMenu", blocked.route_path());
    EXPECT_THAT(
        blocked.breadcrumbs(),
        ElementsAre(
            l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
            l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_INLINE_CUE_MENU)));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicSelectionPrompt},
        {features::kQuickAnswersSelectionSuggestions});
    RegisterItems();

    ASSERT_THAT(GetIds(), Contains(SettingId::kSelectTextToAskGemini));
    EXPECT_THAT(GetIds(), Contains(SettingId::kSelectTextBlockedSites));
    EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSelectTextExplain)));
  }
}

class AiSectionGlicFrePendingTest : public AiSectionGlicTest {
 protected:
  AiSectionGlicFrePendingTest()
      : AiSectionGlicTest(
            glic::GlicTestEnvironmentConfig{
                .fre_status = glic::prefs::FreStatus::kNotStarted},
            /*enabled_features=*/{{features::kGlicSelectionPrompt, {}}},
            /*disabled_features=*/
            {optimization_guide::features::kAiSettingsPageForceAvailable,
             contextual_cueing::kContextualCueingV2, features::kIndigo,
             features::kGoogleSearchAiModeWorkspace, features::kAgents,
             features::kSkillsEnabled}) {}
};

TEST_F(AiSectionGlicFrePendingTest, FrePendingStaysLatchedUntilReload) {
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGemini)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiTabStripButton)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSelectTextToAskGemini)));
#if !BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAi)));
#endif

  // Completing FRE while Settings is already open does not mutate load-time
  // routes (matching route.ts and SettingsUI::UpdateAiSettingsSection()).
  glic::SetFRECompletion(profile(), glic::prefs::FreStatus::kCompleted);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGemini)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSelectTextToAskGemini)));
#if !BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAi)));
#endif

  // Reloading Settings constructs a new AiSection, which picks up the new
  // load-time routes.
  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kAi));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGemini));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiTabStripButton));
  EXPECT_THAT(GetIds(), Contains(SettingId::kSelectTextToAskGemini));
}

TEST_F(AiSectionGlicTest, RuntimeDisallowedByAdminHidesNonPolicyControls) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicDefaultTabContextSetting,
                                 features::kGlicDaisyChainNewTabs},
                                {});
  RegisterItems();
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiTabStripButton));
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiHistory));

  // Admin policy disables Gemini: non-policy controls are hidden while
  // policy-disabled toggles remain registered.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  EXPECT_THAT(GetIds(), Contains(SettingId::kGemini));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiOsWidget));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiLocation));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiMicrophone));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiShareCurrentTab));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiKeepSidePanelOpenOnNewTabs));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiTabStripButton)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiNavigationShortcut)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiHistory)));

  // Re-enabling policy restores the hidden controls.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));

  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiTabStripButton));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiHistory));
}

class AiSectionGeicTest : public AiSectionGlicTest {
 private:
  glic::ScopedGlicProviderOverride provider_override_{
      glic::GlicProvider::kGeminiEnterprise};
};

TEST_F(AiSectionGeicTest, RegistersGeminiEnterpriseItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicDefaultTabContextSetting);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiEnterprise));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGemini)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiSwitchProvider)));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiTabStripButton));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiShareCurrentTab));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiOsWidget)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiHistory)));

  const SettingsSearchItem& geic = GetItem(SettingId::kGeminiEnterprise);
  EXPECT_EQ("/ai/geminienterprise", geic.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_GEIC_SECTION_TITLE),
            geic.GetTitle());
  EXPECT_EQ(GetSynonyms(IDS_SETTINGS_TAG_GEMINI), geic.GetSynonyms());

  const SettingsSearchItem& tab_strip =
      GetItem(SettingId::kGeminiTabStripButton);
  EXPECT_EQ("/ai/geminienterprise", tab_strip.route_path());
  EXPECT_THAT(
      tab_strip.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_GEIC_SECTION_TITLE)));

  // Gemini Enterprise always uses the default-tab-access label regardless of
  // kGlicDefaultTabContextSetting.
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_GLIC_PERMISSIONS_DEFAULT_TAB_ACCESS_TOGGLE),
            GetItem(SettingId::kGeminiShareCurrentTab).GetTitle());
}

class AiSectionSwitchableProviderTest : public AiSectionGlicTest {
 protected:
  explicit AiSectionSwitchableProviderTest(glic::GlicProvider provider)
      : AiSectionGlicTest(
            /*config=*/{},
            {{features::kGeic,
              {{"enabled", "true"},
               {"geic-guest-url",
                "https://business.gemini.google/side-panel"}}},
             {features::kGeicAllowAssistantSwitch, {}}}),
        provider_(provider) {}

  void SetUp() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                [](glic::GlicProvider provider,
                   content::BrowserContext* context) {
                  glic::GlicProviderLatchFactory::SetProviderForTesting(
                      context, provider,
                      {.geic_guest_url =
                           geic::GeicGuestUrl::FromPolicy(
                               "https://business.gemini.google/side-panel")
                               .value(),
                       .can_switch_between_gemini_providers = true});
                },
                provider_));
    AiSectionGlicTest::SetUp();
  }

 private:
  glic::GlicProvider provider_;
  base::CallbackListSubscription create_services_subscription_;
};

class AiSectionSwitchableGeminiTest : public AiSectionSwitchableProviderTest {
 protected:
  AiSectionSwitchableGeminiTest()
      : AiSectionSwitchableProviderTest(glic::GlicProvider::kGemini) {}
};

TEST_F(AiSectionSwitchableGeminiTest, RegistersProviderSwitcherItem) {
  ScopedDeviceManagerForTesting device_manager("example.com");
  ASSERT_TRUE(
      glic::GlicEnabling::ShouldShowProviderSwitcherInSettings(profile()));
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiSwitchProvider));
  const SettingsSearchItem& switcher =
      GetItem(SettingId::kGeminiSwitchProvider);
  EXPECT_EQ("/ai/gemini", switcher.route_path());
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_SETTINGS_GLIC_SWITCH_TO_GEIC_TOGGLE,
                                       u"example.com"),
            switcher.GetTitle());
  EXPECT_THAT(
      switcher.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_PAGE_TITLE)));
}

class AiSectionSwitchableGeicTest : public AiSectionSwitchableProviderTest {
 protected:
  AiSectionSwitchableGeicTest()
      : AiSectionSwitchableProviderTest(glic::GlicProvider::kGeminiEnterprise) {
  }
};

TEST_F(AiSectionSwitchableGeicTest, RegistersProviderSwitcherItem) {
  ScopedDeviceManagerForTesting device_manager("example.com");
  ASSERT_TRUE(
      glic::GlicEnabling::ShouldShowProviderSwitcherInSettings(profile()));
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiSwitchProvider));
  const SettingsSearchItem& switcher =
      GetItem(SettingId::kGeminiSwitchProvider);
  EXPECT_EQ("/ai/geminienterprise", switcher.route_path());
  EXPECT_EQ(
      l10n_util::GetStringFUTF16(
          IDS_SETTINGS_GEIC_ENABLED_BY_DEVICE_POLICY_TOGGLE, u"example.com"),
      switcher.GetTitle());
  EXPECT_THAT(
      switcher.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_GEIC_SECTION_TITLE)));
}

class AiSectionGlicActorDisabledTest : public AiSectionGlicTest {
 protected:
  AiSectionGlicActorDisabledTest()
      : AiSectionGlicTest(/*config=*/{},
                          /*enabled_features=*/{},
                          /*disabled_features=*/{features::kGlicActor}) {}
};

TEST_F(AiSectionGlicActorDisabledTest, DoesNotCrashWhenGlicActorDisabled) {
  auto* glic_service = glic::GlicKeyedService::Get(profile());
  ASSERT_NE(nullptr, glic_service);
  ASSERT_FALSE(glic_service->HasActorPolicyChecker());

  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kGemini));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kGeminiExperimentalTriggering)));
}

TEST_F(AiSectionGlicTest, RuntimeLauncherPrefTogglesShortcutItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicCaptureRegion},
                                {features::kGlicHotkeyLocalScope});
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  // Clear hotkey prefs so GlicBackgroundModeManager doesn't register an OS
  // global accelerator on headless test environments without a display server.
  local_state->SetString(glic::prefs::kGlicLauncherHotkey, "");
  local_state->SetString(glic::prefs::kGlicSelectionHotkey, "");
  local_state->SetBoolean(glic::prefs::kGlicLauncherEnabled, false);

  RegisterItems();
  ASSERT_THAT(GetIds(), Not(Contains(SettingId::kGeminiKeyboardShortcut)));
  ASSERT_THAT(GetIds(), Not(Contains(SettingId::kGeminiSelectionShortcut)));

  local_state->SetBoolean(glic::prefs::kGlicLauncherEnabled, true);
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiKeyboardShortcut));
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiSelectionShortcut));

  const SettingsSearchItem& shortcut =
      GetItem(SettingId::kGeminiKeyboardShortcut);
  EXPECT_EQ("/ai/gemini", shortcut.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_KEYBOARD_SHORTCUT),
            shortcut.GetTitle());

  const SettingsSearchItem& selection_shortcut =
      GetItem(SettingId::kGeminiSelectionShortcut);
  EXPECT_EQ("/ai/gemini", selection_shortcut.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_SELECTION_SHORTCUT),
            selection_shortcut.GetTitle());

  // Admin policy disabling Gemini removes both shortcut items even while the
  // launcher pref stays on, and re-enabling restores them.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiKeyboardShortcut)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiSelectionShortcut)));

  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiKeyboardShortcut));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiSelectionShortcut));

  local_state->SetBoolean(glic::prefs::kGlicLauncherEnabled, false);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiKeyboardShortcut)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiSelectionShortcut)));
}

TEST_F(AiSectionGlicTest, HotkeyLocalScopeShowsShortcutsWhenLauncherDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicHotkeyLocalScope},
                                {features::kGlicCaptureRegion});
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      glic::prefs::kGlicLauncherEnabled, false);

  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiKeyboardShortcut));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiSelectionShortcut)));

  // Disabling Gemini via policy still removes the shortcut item even though
  // kGlicLauncherEnabled is not observed when kGlicHotkeyLocalScope is on.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiKeyboardShortcut)));
}

TEST_F(AiSectionGlicTest, RuntimeWebActuationAddsAutoBrowseItem) {
  // Relies on kGlicActor and its default kGlicActorEligibleTiers ("1,2,3");
  // the parsed set is cached process-wide in
  // GlicActorPolicyChecker::GetActorEligibleTiers().
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicWebActuationSetting,
       features::kGlicWebActuationSettingsToggle},
      {features::kGlicSubscriptionBenefitsEligibility});
  auto* glic_service = glic::GlicKeyedService::Get(profile());
  ASSERT_NE(nullptr, glic_service);
  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);

  RegisterItems();
  ASSERT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));

  // Opting into web actuation updates the pref and surfaces Auto Browse.
  glic_service->enabling().SetUserEnabledActuationOnWeb(true);
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));
  const SettingsSearchItem& auto_browse = GetItem(SettingId::kGeminiAutoBrowse);
  EXPECT_EQ("/ai/gemini", auto_browse.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_GLIC_PERMISSIONS_CHROME_WEB_ACTUATION_TOGGLE),
            auto_browse.GetTitle());

  // Flipping the toggle off keeps a non-default pref stored, so
  // ShouldShowWebActuationToggle() keeps Auto Browse visible so the user can
  // re-enable it.
  glic_service->enabling().SetUserEnabledActuationOnWeb(false);
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));
}

TEST_F(AiSectionGlicTest, RuntimeSubscriptionTierUpdatesAutoBrowseItem) {
  // Relies on kGlicActor and its default kGlicActorEligibleTiers ("1,2,3");
  // the parsed set is cached process-wide in
  // GlicActorPolicyChecker::GetActorEligibleTiers().
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicWebActuationSetting,
       features::kGlicWebActuationSettingsToggle},
      {features::kGlicSubscriptionBenefitsEligibility});
  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);

  RegisterItems();
  ASSERT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));

  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));

  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));
}

TEST_F(AiSectionGlicTest, RuntimeActuationPolicyOnlyAppliesOnReload) {
  // Mirrors GlicHandler::OnWebActuationCapabilityChanged(), which does not
  // re-evaluate toggle visibility while Settings is open. Relies on kGlicActor
  // and its default kGlicActorEligibleTiers ("1,2,3").
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicWebActuationSetting,
       features::kGlicWebActuationSettingsToggle},
      {features::kGlicSubscriptionBenefitsEligibility});
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);
  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  profile()->GetPrefs()->SetInteger(
      glic::prefs::kGlicActuationOnWeb,
      std::to_underlying(
          glic::prefs::GlicActuationOnWebPolicyState::kDisabled));

  RegisterItems();
  ASSERT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));

  // Flipping policy while open does not surface Auto Browse until reload.
  profile()->GetPrefs()->SetInteger(
      glic::prefs::kGlicActuationOnWeb,
      std::to_underlying(glic::prefs::GlicActuationOnWebPolicyState::kEnabled));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));

  RegisterItems();
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));

  // Disabling policy while open keeps Auto Browse visible (disabled) until
  // reload, matching <settings-glic-web-actuation-section>.
  profile()->GetPrefs()->SetInteger(
      glic::prefs::kGlicActuationOnWeb,
      std::to_underlying(
          glic::prefs::GlicActuationOnWebPolicyState::kDisabled));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));

  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));
}

TEST_F(AiSectionGlicTest, WebActuationSwitchShowsAutoBrowseOnGemini) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kGlicAlwaysShowWebActuationToggle);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));
  // Auto Browse remains registered (shown disabled) when disallowed by admin.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));
}

TEST_F(AiSectionGlicTest,
       ExperimentalTriggeringRegisteredAndHiddenWhenAdminDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicWebActuationSetting,
       features::kGlicWebActuationSettingsToggle,
       features::kGlicExperimentalTriggering},
      {features::kGlicSubscriptionBenefitsEligibility});
  auto* glic_service = glic::GlicKeyedService::Get(profile());
  ASSERT_NE(nullptr, glic_service);
  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  // `showGlicExperimentalTriggering` is read once at load time (false while the
  // pref is at its default value), so enabling it after construction does not
  // surface the item until reload.
  RegisterItems();
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kGeminiExperimentalTriggering)));
  glic_service->enabling().SetExperimentalTriggeringEnabled(true);
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kGeminiExperimentalTriggering)));

  // Reloading picks up the enabled state.
  RegisterItems();
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiExperimentalTriggering));
  const SettingsSearchItem& triggering =
      GetItem(SettingId::kGeminiExperimentalTriggering);
  EXPECT_EQ("/ai/gemini", triggering.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_GLIC_EXPERIMENTAL_TRIGGERING_TOGGLE),
            triggering.GetTitle());
  EXPECT_THAT(
      triggering.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_PAGE_TITLE)));

  // Admin policy disables Gemini: experimental triggering is hidden while Auto
  // Browse remains visible (disabled).
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kGeminiExperimentalTriggering)));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));

  // Re-enabling admin policy restores experimental triggering.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_THAT(GetIds(), Contains(SettingId::kGeminiExperimentalTriggering));

  // Hiding Auto Browse at runtime also hides the slotted experimental
  // triggering toggle.
  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kGeminiExperimentalTriggering)));
}

TEST_F(AiSectionGeicTest, WebActuationSwitchShowsAutoBrowseOnEnterprise) {
  base::test::ScopedFeatureList feature_list(
      features::kGlicExperimentalTriggering);
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kGlicAlwaysShowWebActuationToggle);
  auto* glic_service = glic::GlicKeyedService::Get(profile());
  ASSERT_NE(nullptr, glic_service);
  glic_service->enabling().SetExperimentalTriggeringEnabled(true);
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kGeminiExperimentalTriggering)));
  const SettingsSearchItem& auto_browse = GetItem(SettingId::kGeminiAutoBrowse);
  EXPECT_EQ("/ai/geminienterprise", auto_browse.route_path());
  EXPECT_THAT(
      auto_browse.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE),
          l10n_util::GetStringUTF16(IDS_SETTINGS_GEIC_SECTION_TITLE)));
}

TEST_F(AiSectionGeicTest, RuntimeSubscriptionTierUpdatesAutoBrowseItem) {
  // Exercises direct kAiSubscriptionTier observation on non-switchable Gemini
  // Enterprise, where GlicEnabling does not observe
  // SubscriptionEligibilityService.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGeicActuation, features::kGlicWebActuationSetting,
       features::kGlicWebActuationSettingsToggle},
      {features::kGlicSubscriptionBenefitsEligibility});
  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);

  RegisterItems();
  ASSERT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));

  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  ASSERT_THAT(GetIds(), Contains(SettingId::kGeminiAutoBrowse));
  EXPECT_EQ("/ai/geminienterprise",
            GetItem(SettingId::kGeminiAutoBrowse).route_path());

  profile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGeminiAutoBrowse)));
}

}  // namespace

}  // namespace settings_search
