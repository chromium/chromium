// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/ai_section.h"

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/compose/buildflags.h"
#include "components/contextual_tasks/public/features.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(ENABLE_COMPOSE)
#include "chrome/browser/compose/compose_enabling.h"
#include "components/compose/core/browser/compose_features.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ui/webui/settings/on_device_ai_settings_handler.h"
#else
#include "components/skills/features.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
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
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kUseOnDeviceAi)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnDeviceAiModels)));
}
#endif

}  // namespace

}  // namespace settings_search
