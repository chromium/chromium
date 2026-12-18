// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/ai_section.h"

#include "base/check.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/strings/grit/components_strings.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kAiBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE};
constexpr int kHelpMeWriteBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
                                           IDS_COMPOSE_SUGGESTION_MAIN_TEXT};
constexpr int kAiSuggestionsBreadcrumbs[] = {
    IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE, IDS_SETTINGS_AI_SUGGESTIONS_LABEL_V2};
constexpr int kSkillsBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
                                      IDS_SETTINGS_SKILLS_SETTING_LABEL_V2};
constexpr int kTalkToTypeBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
                                          IDS_SETTINGS_DICTATION_SETTING_LABEL};
constexpr int kAiAgentsBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
                                        IDS_SETTINGS_AGENTS_SETTING_LABEL};
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
constexpr int kOnDeviceAiBreadcrumbs[] = {
    IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
    IDS_SETTINGS_SYSTEM_FEATURE_ON_DEVICE_AI_ENABLED_LABEL};
#endif

}  // namespace

AiSection::AiSection(SettingsSearchRegistry* registry, Profile* profile)
    : SettingsSection(registry), profile_(profile) {
  CHECK(profile_);
  RegisterSearchItems();
}

AiSection::~AiSection() = default;

void AiSection::RegisterSearchItems() {
  // Mirrors page_visibility.ts: guests don't get the AI page on any platform
  // (including ChromeOS).
  if (settings_utils::IsGuest(profile_)) {
    return;
  }

  // TODO(b/571673907): Pass the real Gemini visibility once Gemini items are
  // registered. Until then, the Gemini-only AI page and inline cue menu row are
  // not searchable.
  const settings_utils::AiPageVisibility visibility =
      settings_utils::GetAiPageVisibility(
          profile_, /*should_show_glic_settings_page=*/false);
  // Mirrors loadTimeData "showAiPage" for non-Gemini AI features.
  if (!visibility.show_ai_page) {
    return;
  }

  Page(registry(), chrome::kExperimentalAISettingsSubPage,
       /*breadcrumb_ids=*/{})
      .Add(SettingId::kAi, IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
           IDS_SETTINGS_TAG_AI_CONTROLS);

  Page ai_page(registry(), chrome::kExperimentalAISettingsSubPage,
               kAiBreadcrumbs);

  // Mirrors loadTimeData "enableAiModeSearchSetting". ai_mode_search_page is
  // rendered inline in ai_page_index.ts defaultViews on /ai rather than as a
  // separate subpage.
  if (visibility.enable_ai_mode_search_setting) {
    ai_page.Add(SettingId::kAiModeShareOpenTabs,
                IDS_STS_SETTINGS_OPTION_1_SHARE_OPEN_TABS_FOR_EVERY_THREAD_V3);
    ai_page.Add(SettingId::kAiModeNeverShareSites,
                IDS_STS_SETTINGS_OPTION_1_NEVER_SHARE_THESE_SITES);
  }

  // Mirrors loadTimeData "showPasswordChangeControl".
  if (visibility.show_password_change_control) {
    ai_page.Add(SettingId::kAutomatedPasswordChange,
                IDS_SETTINGS_PASSWORD_CHANGE_LABEL);
  }

  // Mirrors loadTimeData "showComposeControl" and
  // "enableComposeProactiveNudge". Also covers the "Offer writing help" link
  // on Site settings, which opens /ai/helpMeWrite.
  if (visibility.show_compose_control) {
    ai_page.AddLink(SettingId::kHelpMeWrite, chrome::kAiHelpMeWriteSubpage,
                    IDS_COMPOSE_SUGGESTION_MAIN_TEXT,
                    IDS_SETTINGS_TAG_HELP_ME_WRITE);
    if (visibility.enable_compose_proactive_nudge) {
      Page help_me_write(registry(), chrome::kAiHelpMeWriteSubpage,
                         kHelpMeWriteBreadcrumbs);
      help_me_write.Add(SettingId::kOfferWritingHelp,
                        IDS_SETTINGS_OFFER_WRITING_HELP_TOGGLE_LABEL);
      help_me_write.Add(
          SettingId::kOfferWritingHelpDisabledSites,
          IDS_SETTINGS_OFFER_WRITING_HELP_DISABLED_SITES_LABEL_V2);
    }
  }

  // Mirrors loadTimeData "showAiSuggestionsControl".
  if (visibility.show_ai_suggestions_control) {
    ai_page.AddLink(SettingId::kAiSuggestions, chrome::kSuggestionsSubPage,
                    IDS_SETTINGS_AI_SUGGESTIONS_LABEL_V2);
    Page suggestions(registry(), chrome::kSuggestionsSubPage,
                     kAiSuggestionsBreadcrumbs);
    suggestions.Add(SettingId::kShowAiSuggestions,
                    IDS_CONTEXTUAL_CUEING_SETTINGS_TOGGLE_LABEL);
  }

  // Mirrors loadTimeData "showSkillsSettingPage".
  if (visibility.show_skills_setting_page) {
    ai_page.AddLink(SettingId::kSkills, chrome::kSkillsSubPage,
                    IDS_SETTINGS_SKILLS_SETTING_LABEL_V2);
    Page skills(registry(), chrome::kSkillsSubPage, kSkillsBreadcrumbs);
    skills.Add(SettingId::kEnableSkills, IDS_SETTINGS_SKILLS_TOGGLE_LABEL);
    skills.Add(SettingId::kSkillsGallery, IDS_SETTINGS_SKILLS_GALLERY_HEADER);
  }

  // Mirrors loadTimeData "showDictationControl" and
  // "showDictationOnDeviceSetting".
  if (visibility.show_dictation_control) {
    ai_page.AddLink(SettingId::kTalkToType, chrome::kDictationSubPage,
                    IDS_SETTINGS_DICTATION_SETTING_LABEL);
    Page dictation(registry(), chrome::kDictationSubPage,
                   kTalkToTypeBreadcrumbs);
    dictation.Add(SettingId::kTalkToTypeShortcut,
                  IDS_SETTINGS_DICTATION_SHORTCUT_LABEL);
    if (visibility.show_dictation_on_device_setting) {
      dictation.Add(SettingId::kTalkToTypeOnDeviceModel,
                    IDS_SETTINGS_DICTATION_ON_DEVICE_LABEL);
    }
  }

  // Mirrors loadTimeData "showAgentsSettings".
  if (visibility.show_agents_settings) {
    ai_page.AddLink(SettingId::kAiAgents, chrome::kAiAgentsSubPage,
                    IDS_SETTINGS_AGENTS_SETTING_LABEL);
    Page agents(registry(), chrome::kAiAgentsSubPage, kAiAgentsBreadcrumbs);
    agents.Add(SettingId::kAiAgentsAutoApprovePermissions,
               IDS_SETTINGS_AGENTS_AUTO_APPROVE_PERMISSIONS_LABEL);
  }

  // Mirrors loadTimeData "showIndigoControl".
  if (visibility.show_indigo_control) {
    ai_page.Add(SettingId::kIndigo, IDS_INDIGO_SETTINGS_LABEL);
  }

  // Mirrors loadTimeData "showGoogleSearchAiModeWorkspaceControl".
  if (visibility.show_google_search_ai_mode_workspace_control) {
    ai_page.Add(SettingId::kAiModeConnectedApps,
                IDS_SETTINGS_AI_MODE_CONNECTED_CONTENT_APPS_LABEL);
  }

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Mirrors loadTimeData "showOnDeviceAiAdvancedSettings": with advanced
  // settings on, /ai shows a link row to /ai/onDeviceAi; otherwise /ai renders
  // the toggle inline under the refreshed "On-device models" label.
  if (visibility.show_on_device_ai_advanced_settings) {
    ai_page.AddLink(SettingId::kOnDeviceAi, chrome::kOnDeviceAiSubpage,
                    IDS_SETTINGS_SYSTEM_FEATURE_ON_DEVICE_AI_ENABLED_LABEL);
    Page on_device_ai(registry(), chrome::kOnDeviceAiSubpage,
                      kOnDeviceAiBreadcrumbs);
    on_device_ai.Add(SettingId::kUseOnDeviceAi,
                     IDS_SETTINGS_ON_DEVICE_AI_CAPABILITIES_LABEL);
    on_device_ai.Add(SettingId::kOnDeviceAiModels,
                     IDS_SETTINGS_ON_DEVICE_AI_MODELS_HEADER);
  } else {
    ai_page.Add(SettingId::kOnDeviceAi,
                IDS_SETTINGS_ON_DEVICE_AI_MODELS_TOGGLE_LABEL);
  }
#endif
}

}  // namespace settings_search
