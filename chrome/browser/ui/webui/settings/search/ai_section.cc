// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/ai_section.h"

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/live_caption/caption_util.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "content/public/common/content_features.h"
#include "ui/base/l10n/l10n_util.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kAiBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE};
constexpr int kGeminiBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
                                      IDS_SETTINGS_GLIC_PAGE_TITLE};
constexpr int kGeminiEnterpriseBreadcrumbs[] = {
    IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE, IDS_SETTINGS_GEIC_SECTION_TITLE};
constexpr int kSelectTextBreadcrumbs[] = {IDS_SETTINGS_AI_CONTROLS_PAGE_TITLE,
                                          IDS_SETTINGS_GLIC_INLINE_CUE_MENU};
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

  // Mirrors SettingsUI: route.ts and ai_page_index.ts evaluate "showAiPage",
  // "aiSettingsSection", and "showInlineCueMenuControl" once at load time.
  // Reloading Settings after a consent change creates a new SettingsUI and
  // AiSection.
  const auto glic_enablement =
      glic::GlicEnabling::EnablementForProfile(profile_);
  const settings_utils::AiPageVisibility visibility =
      settings_utils::GetAiPageVisibility(
          profile_, glic_enablement.ShouldShowSettingsPage());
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
                    IDS_SETTINGS_SYSTEM_FEATURE_ON_DEVICE_AI_ENABLED_LABEL,
                    IDS_SETTINGS_TAG_ON_DEVICE_AI);
    Page on_device_ai(registry(), chrome::kOnDeviceAiSubpage,
                      kOnDeviceAiBreadcrumbs);
    on_device_ai.Add(SettingId::kUseOnDeviceAi,
                     IDS_SETTINGS_ON_DEVICE_AI_CAPABILITIES_LABEL);
    on_device_ai.Add(SettingId::kOnDeviceAiModels,
                     IDS_SETTINGS_ON_DEVICE_AI_MODELS_HEADER);
  } else {
    ai_page.Add(SettingId::kOnDeviceAi,
                IDS_SETTINGS_ON_DEVICE_AI_MODELS_TOGGLE_LABEL,
                IDS_SETTINGS_TAG_ON_DEVICE_AI);
  }
#endif

  // Mirrors loadTimeData "showInlineCueMenuControl".
  if (visibility.show_inline_cue_menu_control) {
    RegisterInlineCueMenuItems();
  }

  // Mirrors loadTimeData "aiSettingsSection".
  if (visibility.ai_settings_section == glic::kGeminiSettingsSectionId) {
    active_glic_section_ = ActiveGlicSection::kGemini;
    can_use_live_at_load_ = glic_enablement.EligibleForLive();
    show_personal_context_at_load_ =
        settings_utils::ShouldShowGeminiPersonalContextLink(profile_);
    show_instructions_at_load_ =
        settings_utils::ShouldShowGeminiInstructionsLink(profile_);
    RegisterStaticGeminiItems();

    if (!base::FeatureList::IsEnabled(features::kGlicHotkeyLocalScope)) {
      PrefService* local_state = g_browser_process->local_state();
      CHECK(local_state);
      local_state_pref_change_registrar_.Init(local_state);
      local_state_pref_change_registrar_.Add(
          glic::prefs::kGlicLauncherEnabled,
          base::BindRepeating(&AiSection::UpdateGlicShortcutItems,
                              base::Unretained(this)));
    }
  } else if (visibility.ai_settings_section ==
             glic::kGeminiEnterpriseSettingsSectionId) {
    active_glic_section_ = ActiveGlicSection::kGeminiEnterprise;
    RegisterStaticGeminiEnterpriseItems();
  }

  if (active_glic_section_ != ActiveGlicSection::kNone) {
    if (auto* glic_service = glic::GlicKeyedService::Get(profile_)) {
      if (active_glic_section_ == ActiveGlicSection::kGemini) {
        show_experimental_triggering_at_load_ =
            glic_service->enabling().ShouldShowExperimentalTriggeringToggle();
      }
      // `base::Unretained(this)` is safe because the subscriptions and
      // registrar are owned by `this` and unregister on destruction. Mirrors
      // GlicHandler::OnGlicAllowedChanged(), which pushes disallowedByAdmin and
      // provider-switcher updates to the open Settings page.
      allowed_changed_subscription_ =
          glic_service->enabling().RegisterAllowedChanged(base::BindRepeating(
              &AiSection::UpdateGlicItems, base::Unretained(this)));
      // Mirrors GlicHandler::OnJavascriptAllowed() /
      // OnWebActuationPrefChanged(), which pushes web-actuation visibility
      // updates when the user-enabled pref or subscription tier changes.
      web_actuation_pref_subscription_ =
          glic_service->enabling().RegisterOnUserEnabledActuationOnWebChanged(
              base::BindRepeating(&AiSection::UpdateWebActuationItems,
                                  base::Unretained(this)));
      profile_pref_change_registrar_.Init(profile_->GetPrefs());
      profile_pref_change_registrar_.Add(
          subscription_eligibility::prefs::kAiSubscriptionTier,
          base::BindRepeating(&AiSection::UpdateWebActuationItems,
                              base::Unretained(this)));
    }
    UpdateGlicItems();
    UpdateWebActuationItems();
  }
}

void AiSection::RegisterInlineCueMenuItems() {
  Page ai_page(registry(), chrome::kExperimentalAISettingsSubPage,
               kAiBreadcrumbs);
  // The subpage's main toggle uses the same label as the /ai link row, so one
  // AddLink entry covers both.
  ai_page.AddLink(SettingId::kSelectTextToAskGemini,
                  chrome::kInlineCueMenuSubPage,
                  IDS_SETTINGS_GLIC_INLINE_CUE_MENU);
  Page inline_cue(registry(), chrome::kInlineCueMenuSubPage,
                  kSelectTextBreadcrumbs);
  // Mirrors loadTimeData "enableQuickAnswersSelectionSuggestions".
  if (base::FeatureList::IsEnabled(
          features::kQuickAnswersSelectionSuggestions)) {
    inline_cue.Add(SettingId::kSelectTextExplain,
                   IDS_SETTINGS_GLIC_INLINE_CUE_MENU_EXPLAIN_TOGGLE);
  }
  inline_cue.Add(SettingId::kSelectTextBlockedSites,
                 IDS_SETTINGS_GLIC_INLINE_CUE_MENU_BLOCKED_EXCEPTIONS);
}

void AiSection::RegisterStaticGeminiItems() {
  Page ai_page(registry(), chrome::kExperimentalAISettingsSubPage,
               kAiBreadcrumbs);
  ai_page.AddLink(SettingId::kGemini, chrome::kGlicSettingsSubpage,
                  IDS_SETTINGS_GLIC_PAGE_TITLE, IDS_SETTINGS_TAG_GEMINI);

  Page gemini(registry(), chrome::kGlicSettingsSubpage, kGeminiBreadcrumbs);
  // Mirrors glic_subpage.html.ts: OS widget, location, share current tab, and
  // keep-sidepanel-open toggles stay visible (disabled) when disallowed by
  // admin.
  gemini.Add(SettingId::kGeminiOsWidget,
             base::FeatureList::IsEnabled(features::kGlicHotkeyLocalScope)
                 ? IDS_SETTINGS_GLIC_OS_WIDGET_TOGGLE_SHORTCUT_EXCLUDED
                 : IDS_SETTINGS_GLIC_OS_WIDGET_TOGGLE);
  gemini.Add(SettingId::kGeminiLocation,
             IDS_SETTINGS_GLIC_PERMISSIONS_LOCATION_TOGGLE_V2);
  // Mirrors loadTimeData "showGlicDefaultTabContextSetting".
  gemini.Add(
      SettingId::kGeminiShareCurrentTab,
      base::FeatureList::IsEnabled(features::kGlicDefaultTabContextSetting)
          ? IDS_SETTINGS_GLIC_PERMISSIONS_DEFAULT_TAB_ACCESS_TOGGLE
          : IDS_SETTINGS_GLIC_PERMISSIONS_TAB_ACCESS_TOGGLE);
  // Mirrors loadTimeData "showGlicKeepSidepanelOpenOnNewTabsSetting".
  if (base::FeatureList::IsEnabled(features::kGlicDaisyChainNewTabs)) {
    gemini.Add(SettingId::kGeminiKeepSidePanelOpenOnNewTabs,
               IDS_SETTINGS_GLIC_KEEP_SIDEPANEL_OPEN_ON_NEW_TABS);
  }
}

void AiSection::RegisterStaticGeminiEnterpriseItems() {
  Page ai_page(registry(), chrome::kExperimentalAISettingsSubPage,
               kAiBreadcrumbs);
  ai_page.AddLink(SettingId::kGeminiEnterprise,
                  chrome::kGlicEnterpriseSettingsSubpage,
                  IDS_SETTINGS_GEIC_SECTION_TITLE, IDS_SETTINGS_TAG_GEMINI);

  Page geic(registry(), chrome::kGlicEnterpriseSettingsSubpage,
            kGeminiEnterpriseBreadcrumbs);
  geic.Add(SettingId::kGeminiTabStripButton, IDS_SETTINGS_GLIC_BUTTON_TOGGLE);
  geic.Add(SettingId::kGeminiShareCurrentTab,
           IDS_SETTINGS_GLIC_PERMISSIONS_DEFAULT_TAB_ACCESS_TOGGLE);
}

void AiSection::UpdateGlicItems() {
  const bool disallowed_by_admin =
      glic::GlicEnabling::EnablementForProfile(profile_).DisallowedByAdmin();
  const bool disallowed_changed =
      glic_disallowed_by_admin_ != disallowed_by_admin;
  glic_disallowed_by_admin_ = disallowed_by_admin;

  if (active_glic_section_ == ActiveGlicSection::kGemini &&
      disallowed_changed) {
    UpdateGeminiDynamicItems(disallowed_by_admin);
    UpdateGlicShortcutItems();
    UpdateExperimentalTriggeringItem();
  }
  UpdateProviderSwitcherItem();
}

void AiSection::UpdateGeminiDynamicItems(bool disallowed_by_admin) {
  for (SettingId id : gemini_dynamic_item_ids_) {
    registry()->RemoveItem(id);
  }
  gemini_dynamic_item_ids_.clear();

  Page gemini(registry(), chrome::kGlicSettingsSubpage, kGeminiBreadcrumbs);
  auto add_item = [&](SettingId id, int title_id) {
    gemini.Add(id, title_id);
    gemini_dynamic_item_ids_.push_back(id);
  };

  // Mirrors loadTimeData "glicCanUseLive" (unconditionally rendered disabled
  // when disallowedByAdmin).
  if (can_use_live_at_load_ || disallowed_by_admin) {
    add_item(SettingId::kGeminiMicrophone,
             IDS_SETTINGS_GLIC_PERMISSIONS_MICROPHONE_TOGGLE);
  }

  if (disallowed_by_admin) {
    return;
  }

  add_item(SettingId::kGeminiTabStripButton, IDS_SETTINGS_GLIC_BUTTON_TOGGLE);
  // Mirrors loadTimeData "glicHotkeyLocalScopeEnabled".
  if (base::FeatureList::IsEnabled(features::kGlicHotkeyLocalScope)) {
    add_item(SettingId::kGeminiHotkeyGlobalScope,
             IDS_SETTINGS_GLIC_HOTKEY_GLOBAL_SCOPE_DESCRIPTION);
  }
  add_item(SettingId::kGeminiNavigationShortcut,
           IDS_SETTINGS_GLIC_NAVIGATION_SHORTCUT);
  // Mirrors loadTimeData "glicCanUseLive".
  if (can_use_live_at_load_) {
    add_item(SettingId::kGeminiClosedCaptioning,
             IDS_SETTINGS_GLIC_CLOSED_CAPTIONING);
  }
  // Mirrors loadTimeData "showGlicShakeTrigger".
  if (settings_utils::ShouldShowGlicShakeTrigger()) {
    add_item(SettingId::kGeminiShakeTrigger,
             IDS_SETTINGS_GLIC_SHAKE_TRIGGER_TOGGLE);
  }
  // Mirrors loadTimeData "headlessCaptionsEnabled".
  if (captions::IsHeadlessCaptionFeatureSupported()) {
    add_item(SettingId::kGeminiMediaUnderstanding,
             IDS_SETTINGS_GLIC_MEDIA_UNDERSTANDING);
  }
  // Mirrors loadTimeData "actorLoginFederatedLoginSupportEnabled".
  if (base::FeatureList::IsEnabled(features::kFedCmEmbedderInitiatedLogin)) {
    gemini.AddLink(SettingId::kGeminiLoginPermissions,
                   chrome::kGlicLoginSettingsSubpage,
                   IDS_SETTINGS_GLIC_ACTOR_LOGIN_PERMISSIONS_SECTION_TITLE);
    gemini_dynamic_item_ids_.push_back(SettingId::kGeminiLoginPermissions);
  }
  add_item(SettingId::kGeminiHistory,
           IDS_SETTINGS_GLIC_PERMISSIONS_ACTIVITY_BUTTON);
  // Mirrors loadTimeData "glicExtensionsFeatureEnabled".
  if (base::FeatureList::IsEnabled(features::kGlicExtensions)) {
    add_item(SettingId::kGeminiConnectedApps,
             IDS_SETTINGS_GLIC_EXTENSIONS_BUTTON);
  }
  // Mirrors loadTimeData "showGeminiPersonalContextLink".
  if (show_personal_context_at_load_) {
    add_item(SettingId::kGeminiPersonalContext,
             IDS_SETTINGS_GLIC_PERSONAL_CONTEXT);
  }
  // Mirrors loadTimeData "showInstructionLink".
  if (show_instructions_at_load_) {
    add_item(SettingId::kGeminiInstructions,
             IDS_SETTINGS_GLIC_INSTRUCTIONS_BUTTON);
  }
}

void AiSection::UpdateProviderSwitcherItem() {
  // Mirrors GlicHandler::HandleGetShowGeicDevicePolicyToggle(); rendered
  // outside the disallowedByAdmin branch in glic_subpage.html.ts.
  const bool show_switcher =
      glic::GlicEnabling::ShouldShowProviderSwitcherInSettings(profile_);
  if (show_switcher == provider_switcher_registered_) {
    return;
  }
  if (!show_switcher) {
    registry()->RemoveItem(SettingId::kGeminiSwitchProvider);
    provider_switcher_registered_ = false;
    return;
  }

  switch (active_glic_section_) {
    case ActiveGlicSection::kGemini:
      Page(registry(), chrome::kGlicSettingsSubpage, kGeminiBreadcrumbs)
          .Add(SettingId::kGeminiSwitchProvider,
               l10n_util::GetStringFUTF16(
                   IDS_SETTINGS_GLIC_SWITCH_TO_GEIC_TOGGLE,
                   settings_utils::GetGeicDeviceManagerDomain()));
      break;
    case ActiveGlicSection::kGeminiEnterprise:
      Page(registry(), chrome::kGlicEnterpriseSettingsSubpage,
           kGeminiEnterpriseBreadcrumbs)
          .Add(SettingId::kGeminiSwitchProvider,
               l10n_util::GetStringFUTF16(
                   IDS_SETTINGS_GEIC_ENABLED_BY_DEVICE_POLICY_TOGGLE,
                   settings_utils::GetGeicDeviceManagerDomain()));
      break;
    case ActiveGlicSection::kNone:
      NOTREACHED();
  }
  provider_switcher_registered_ = true;
}

void AiSection::UpdateGlicShortcutItems() {
  CHECK_EQ(active_glic_section_, ActiveGlicSection::kGemini);
  CHECK(glic_disallowed_by_admin_.has_value());

  // Mirrors SettingsGlicSubpageElement::getMainShortcutOpened_(): the shortcut
  // collapse opens when kGlicHotkeyLocalScope is enabled or the OS launcher
  // pref is on.
  const bool show_shortcuts =
      !*glic_disallowed_by_admin_ &&
      (base::FeatureList::IsEnabled(features::kGlicHotkeyLocalScope) ||
       local_state_pref_change_registrar_.prefs()->GetBoolean(
           glic::prefs::kGlicLauncherEnabled));
  if (show_shortcuts == shortcuts_registered_) {
    return;
  }
  shortcuts_registered_ = show_shortcuts;
  if (!show_shortcuts) {
    registry()->RemoveItem(SettingId::kGeminiKeyboardShortcut);
    registry()->RemoveItem(SettingId::kGeminiSelectionShortcut);
    return;
  }

  Page gemini(registry(), chrome::kGlicSettingsSubpage, kGeminiBreadcrumbs);
  gemini.Add(SettingId::kGeminiKeyboardShortcut,
             IDS_SETTINGS_GLIC_KEYBOARD_SHORTCUT);
  // Mirrors loadTimeData "glicSelectionFeatureEnabled".
  if (glic::GetGlicProviderSpec(profile_).SupportsFeature(
          glic::GlicFeature::kCaptureRegion)) {
    gemini.Add(SettingId::kGeminiSelectionShortcut,
               IDS_SETTINGS_GLIC_SELECTION_SHORTCUT);
  }
}

void AiSection::UpdateWebActuationItems() {
  CHECK_NE(active_glic_section_, ActiveGlicSection::kNone);

  // Mirrors settings-glic-web-actuation-section: hidden when
  // ShouldShowWebActuationToggle() is false (including enterprise-disabled
  // managed profiles unless overridden by command-line switch), and kept
  // visible (disabled) when disallowedByAdmin.
  auto* glic_service = glic::GlicKeyedService::Get(profile_);
  const bool show_auto_browse =
      glic_service && glic_service->enabling().ShouldShowWebActuationToggle();
  if (show_auto_browse == auto_browse_registered_) {
    return;
  }

  if (show_auto_browse) {
    switch (active_glic_section_) {
      case ActiveGlicSection::kGemini:
        Page(registry(), chrome::kGlicSettingsSubpage, kGeminiBreadcrumbs)
            .Add(SettingId::kGeminiAutoBrowse,
                 IDS_SETTINGS_GLIC_PERMISSIONS_CHROME_WEB_ACTUATION_TOGGLE);
        break;
      case ActiveGlicSection::kGeminiEnterprise:
        Page(registry(), chrome::kGlicEnterpriseSettingsSubpage,
             kGeminiEnterpriseBreadcrumbs)
            .Add(SettingId::kGeminiAutoBrowse,
                 IDS_SETTINGS_GLIC_PERMISSIONS_CHROME_WEB_ACTUATION_TOGGLE);
        break;
      case ActiveGlicSection::kNone:
        NOTREACHED();
    }
  } else {
    registry()->RemoveItem(SettingId::kGeminiAutoBrowse);
  }
  auto_browse_registered_ = show_auto_browse;
  UpdateExperimentalTriggeringItem();
}

void AiSection::UpdateExperimentalTriggeringItem() {
  CHECK(glic_disallowed_by_admin_.has_value());

  // Mirrors glic_subpage.html.ts: slotted inside
  // <settings-glic-web-actuation-section>, so hidden whenever the host section
  // is hidden or when disallowedByAdmin;
  // `show_experimental_triggering_at_load_` is read once from loadTimeData and
  // is only ever set for kGemini.
  const bool show_experimental_triggering =
      auto_browse_registered_ && !*glic_disallowed_by_admin_ &&
      show_experimental_triggering_at_load_;
  if (show_experimental_triggering == experimental_triggering_registered_) {
    return;
  }
  experimental_triggering_registered_ = show_experimental_triggering;
  if (!show_experimental_triggering) {
    registry()->RemoveItem(SettingId::kGeminiExperimentalTriggering);
    return;
  }
  Page(registry(), chrome::kGlicSettingsSubpage, kGeminiBreadcrumbs)
      .Add(SettingId::kGeminiExperimentalTriggering,
           IDS_SETTINGS_GLIC_EXPERIMENTAL_TRIGGERING_TOGGLE);
}

}  // namespace settings_search
