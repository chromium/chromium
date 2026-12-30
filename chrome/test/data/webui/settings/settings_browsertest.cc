// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/command_line.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "build/config/coverage/buildflags.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/performance_manager/public/user_tuning/battery_saver_mode_manager.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/subscription_eligibility/subscription_eligibility_service_factory.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_sections.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/browsing_data/core/features.h"
#include "components/compose/buildflags.h"
#include "components/compose/core/browser/compose_features.h"
#include "components/content_settings/core/common/features.h"
#include "components/history/core/browser/features.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/permissions/features.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "components/variations/service/variations_service.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "crypto/crypto_buildflags.h"
#include "device/fido/public/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/compositor/compositor_switches.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/toasts/toast_features.h"  // nogncheck
#endif

#if BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/browser_features.h"
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)

#if BUILDFLAG(ENABLE_COMPOSE)
#include "chrome/browser/compose/compose_enabling.h"
#endif  // BUILDFLAG(ENABLE_COMPOSE)

class SettingsBrowserTest : public WebUIMochaBrowserTest {
 protected:
  SettingsBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kGlicDefaultTabContextSetting);
    set_test_loader_host(chrome::kChromeUISettingsHost);
  }

 private:
  glic::GlicTestEnvironment glic_test_environment_{
      {.force_signin_and_glic_capability = false}};
  base::test::ScopedFeatureList scoped_feature_list_;
};

using SettingsTest = SettingsBrowserTest;

// Note: Keep tests below in alphabetical ordering.

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SettingsTest, A11yCaptionsPage) {
  RunTest("settings/a11y_captions_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, A11yPage) {
  RunTest("settings/a11y_page_test.js", "mocha.run()");
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(SettingsTest, A11yPageIndex) {
  RunTest("settings/a11y_page_index_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AccountPage) {
  RunTest("settings/account_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GoogleServicesPage) {
  RunTest("settings/google_services_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AntiAbusePage) {
  RunTest("settings/anti_abuse_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AppearanceFontsPage) {
  RunTest("settings/appearance_fonts_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AppearancePageIndex) {
  RunTest("settings/appearance_page_index_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/40856240) Test is flaky on ChromeOS
IN_PROC_BROWSER_TEST_F(SettingsTest, AppearancePage) {
  RunTest("settings/appearance_page_test.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, ContactInfoAddressValidation) {
  RunTest("settings/contact_info_page_address_validation_test.js",
          "mocha.run()");
}

// TODO(https://crbug.com/593502937): Flaky timeouts on Linux and ChromeOS debug
// builds.
#if (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)) && !defined(NDEBUG)
#define MAYBE_ContactInfoPage DISABLED_ContactInfoPage
#else
#define MAYBE_ContactInfoPage ContactInfoPage
#endif
IN_PROC_BROWSER_TEST_F(SettingsTest, MAYBE_ContactInfoPage) {
  RunTest("settings/contact_info_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AutofillAiEntriesList) {
  RunTest("settings/autofill_ai_entries_list_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AutofillAiAddOrEditDialog) {
  RunTest("settings/autofill_ai_add_or_edit_dialog_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, WalletablePassDetectionToggle) {
  RunTest("settings/walletable_pass_detection_toggle_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, BatteryPage) {
  RunTest("settings/battery_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, CategorySettingExceptions) {
  RunTest("settings/category_setting_exceptions_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, MediaPicker) {
  RunTest("settings/media_picker_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, Checkbox) {
  RunTest("settings/checkbox_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ChooserExceptionList) {
  RunTest("settings/chooser_exception_list_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ChooserExceptionListEntry) {
  RunTest("settings/chooser_exception_list_entry_test.js",
          "runMochaSuite('ChooserExceptionListEntry')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, CollapseRadioButton) {
  RunTest("settings/collapse_radio_button_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ControlledButton) {
  RunTest("settings/controlled_button_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ControlledRadioButton) {
  RunTest("settings/controlled_radio_button_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, CrPolicyPrefIndicator) {
  RunTest("settings/cr_policy_pref_indicator_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, DefaultBrowser) {
  RunTest("settings/default_browser_test.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, DeviceTabVisibilityPage) {
  RunTest("settings/device_tab_visibility_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, DoNotTrackToggle) {
  RunTest("settings/do_not_track_toggle_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, DownloadsPage) {
  RunTest("settings/downloads_page_test.js",
          "runMochaSuite('DownloadsHandler')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, DownloadsPageWithBubblePartialView) {
  RunTest("settings/downloads_page_test.js",
          "runMochaSuite('DownloadsHandlerWithBubblePartialView')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, DropdownMenu) {
  RunTest("settings/dropdown_menu_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, EditDictionaryPage) {
  RunTest("settings/edit_dictionary_page_test.js",
          "runMochaSuite('EditDictionaryPage')");
}
#endif

// TODO(crbug.com/448517054): Flaky on Linux debug builds.
#if (BUILDFLAG(IS_LINUX) && !defined(NDEBUG))
#define MAYBE_AiPageIndex DISABLED_AiPageIndex
#else
#define MAYBE_AiPageIndex AiPageIndex
#endif
IN_PROC_BROWSER_TEST_F(SettingsTest, MAYBE_AiPageIndex) {
  RunTest("settings/ai_page_index_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AiPage) {
  RunTest("settings/ai_page_test.js", "runMochaSuite('AiPage')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AiInfoCard) {
  RunTest("settings/ai_info_card_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AiModeSearchPage) {
  RunTest("settings/ai_mode_search_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, InlineCueMenuPage) {
  RunTest("settings/inline_cue_menu_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, DictationPage) {
  RunTest("settings/dictation_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, DictationSection) {
  RunTest("settings/dictation_section_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AgentsPage) {
  RunTest("settings/agents_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, VoiceFeaturesPage) {
  RunTest("settings/voice_features_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, AiSuggestionsPage) {
  RunTest("settings/ai_suggestions_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, LoggingInfoBullet) {
  RunTest("settings/ai_logging_info_bullet_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PolicyIndicator) {
  RunTest("settings/ai_policy_indicator_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SkillsPage) {
  RunTest("settings/skills_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ExtensionControlledIndicator) {
  RunTest("settings/extension_controlled_indicator_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ExtensionControlledMessage) {
  RunTest("settings/extension_controlled_message_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, FileSystemSettingsSiteDetails) {
  RunTest("settings/file_system_site_details_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, FileSystemSettingsList) {
  RunTest("settings/file_system_site_list_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, FileSystemSettingsListEntries) {
  RunTest("settings/file_system_site_entry_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, FileSystemSettingsListEntryItems) {
  RunTest("settings/file_system_site_entry_item_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GeneralPageIndex) {
  RunTest("settings/general_page_index_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, HelpPage) {
  RunTest("settings/help_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, HomePage) {
  RunTest("settings/home_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, HomePageIndex) {
  RunTest("settings/home_page_index_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, HomeUrlInput) {
  RunTest("settings/home_url_input_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, ImportDataDialog) {
  RunTest("settings/import_data_dialog_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, Languages) {
  RunTest("settings/languages_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, LiveCaption) {
  RunTest("settings/live_caption_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, LiveTranslate) {
  RunTest("settings/live_translate_test.js", "mocha.run()");
}
#endif

// Copied from Polymer 2 version of tests:
// Times out on Windows Tests (dbg). See https://crbug.com/41278078.
// Times out / crashes on chromium.linux/Linux Tests (dbg) crbug.com/41287641
// Flaky everywhere crbug.com/40760356
IN_PROC_BROWSER_TEST_F(SettingsTest, DISABLED_MainPage) {
  RunTest("settings/settings_main_test.js", "mocha.run()");
}

// TODO(crbug.com/454213441): Flaky on Linux builds and debug ChromeOS builds.
#if BUILDFLAG(IS_LINUX) || (BUILDFLAG(IS_CHROMEOS) && !defined(NDEBUG))
#define MAYBE_SettingsMain DISABLED_SettingsMain
#else
#define MAYBE_SettingsMain SettingsMain
#endif
IN_PROC_BROWSER_TEST_F(SettingsTest, MAYBE_SettingsMain) {
  RunTest("settings/settings_main_plugins_test.js", "mocha.run()");
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, MetricsReporting) {
  RunTest("settings/metrics_reporting_test.js",
          "runMochaSuite('MetricsReporting')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, MetricsConsentRestructureDisabled) {
  RunTest("settings/metrics_reporting_test.js",
          "runMochaSuite('MetricsConsentRestructureDisabled')");
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SettingsTest, PageContentPage) {
  RunTest("settings/page_content_page_test.js", "mocha.run()");
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SettingsTest, PasskeysPage) {
  RunTest("settings/passkeys_page_test.js", "mocha.run()");
}
#endif

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SettingsTest, PasskeyEditDialog) {
  RunTest("settings/passkey_edit_dialog_test.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, PaymentsPage) {
  RunTest("settings/payments_page_test.js", "mocha.run()");
}

// TODO(crbug.com/448517054): Flaky on Linux debug builds.
#if (BUILDFLAG(IS_LINUX) && !defined(NDEBUG))
#define MAYBE_PaymentsPageCardDialogs DISABLED_PaymentsPageCardDialogs
#else
#define MAYBE_PaymentsPageCardDialogs PaymentsPageCardDialogs
#endif
IN_PROC_BROWSER_TEST_F(SettingsTest, MAYBE_PaymentsPageCardDialogs) {
  RunTest("settings/payments_page_card_dialogs_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PaymentsPageCardRows) {
  RunTest("settings/payments_page_card_rows_test.js",
          "runMochaSuite('PaymentsPageCardRows')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PaymentsPageEditCreditCardLink) {
  RunTest("settings/payments_page_card_rows_test.js",
          "runMochaSuite('PaymentsPageEditCreditCardLink')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PaymentsPageIban) {
  RunTest("settings/payments_page_iban_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PaymentsPagePayOverTime) {
  RunTest("settings/payments_page_pay_over_time_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PaymentsPagePaymentsList) {
  RunTest("settings/payments_page_payments_list_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PdfDocumentsPage) {
  RunTest("settings/pdf_documents_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PerformancePageIndex) {
  RunTest("settings/performance_page_index_test.js",
          "runMochaSuite('PerformancePageIndex')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PeoplePage) {
  RunTest("settings/people_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PeoplePageIndex) {
  RunTest("settings/people_page_index_test.js", "mocha.run()");
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, PeoplePageChromeOS) {
  RunTest("settings/people_page_test_cros.js", "mocha.run()");
}
#endif

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, PeoplePageManageProfile) {
  RunTest("settings/people_page_manage_profile_test.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, PeoplePageSyncControls) {
  RunTest("settings/people_page_sync_controls_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PrivacyPageIndex) {
  RunTest("settings/privacy_page_index_test.js",
          "runMochaSuite('PrivacyPageIndex Main')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PrivacyPageIndexSearch) {
  RunTest("settings/privacy_page_index_test.js",
          "runMochaSuite('PrivacyPageIndex Search')");
}

// TODO(crbug.com/533057215): Flaky on Linux and ChromeOS debug builds.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
#define MAYBE_PrivacyPageIndexSiteSettings DISABLED_PrivacyPageIndexSiteSettings
#else
#define MAYBE_PrivacyPageIndexSiteSettings PrivacyPageIndexSiteSettings
#endif
IN_PROC_BROWSER_TEST_F(SettingsTest, MAYBE_PrivacyPageIndexSiteSettings) {
  RunTest("settings/privacy_page_index_test.js",
          "runMochaSuite('PrivacyPageIndex SiteSettings')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PrefKeyObserverMixinLit) {
  RunTest("settings/pref_key_observer_mixin_lit_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PrefService) {
  RunTest("settings/pref_service_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PrefServiceObserverMixinLit) {
  RunTest("settings/pref_service_observer_mixin_lit_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PrefUtils) {
  RunTest("settings/settings_pref_util_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ProfileHeader) {
  RunTest("settings/profile_header_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ProtectedContentPage) {
  RunTest("settings/protected_content_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, QuickActionChip) {
  RunTest("settings/quick_action_chip_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicPage) {
  RunTest("settings/glic_page_test.js", "runMochaSuite('GlicPage Default')");
}

// TODO(crbug.com/568786600): Flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_GlicSubpage DISABLED_GlicSubpage
#else
#define MAYBE_GlicSubpage GlicSubpage
#endif
IN_PROC_BROWSER_TEST_F(SettingsTest, MAYBE_GlicSubpage) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage Default')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest,
                       GlicSubpageMediaUnderstandingToggleVisible) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage MediaUnderstandingToggleVisible')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicSubpageExperimentalTriggeringToggle) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage ExperimentalTriggeringToggle')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicSubpageWebActuation) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage WebActuationSettingFeatureEnabled')");
}

class SettingsGlicShakeTriggerEnabledTest : public SettingsBrowserTest {
 public:
  SettingsGlicShakeTriggerEnabledTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicShakeTrigger);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicShakeTriggerEnabledTest,
                       GlicSubpageShakeTriggerEnabled) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage ShakeTriggerToggleEnabled')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicSubpageShakeTriggerHidden) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage ShakeTriggerToggleHidden')");
}

class SettingsGlicHotkeyLocalScopeEnabledTest : public SettingsBrowserTest {
 public:
  SettingsGlicHotkeyLocalScopeEnabledTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicHotkeyLocalScope);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicHotkeyLocalScopeEnabledTest,
                       GlicSubpageHotkeyLocalScopeEnabled) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage HotkeyLocalScopeEnabled')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicSubpageHotkeyLocalScopeDisabled) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage HotkeyLocalScopeDisabled')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicSubpageDevicePolicyToggle) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage DevicePolicyToggle')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicSubpageSettingsRefresh2026) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage SettingsRefresh2026')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicLoginPermissionsPage) {
  RunTest("settings/glic_login_permissions_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GmailOtpDisclaimerDialog) {
  RunTest("settings/gmail_otp_disclaimer_dialog_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SettingsRefresh2026) {
  RunTest("settings/settings_ui_test.js",
          "runMochaSuite('SettingsRefresh2026')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ActiveTimer) {
  RunTest("settings/active_timer_test.js", "mocha.run()");
}

class SettingsGlicSubpageLearnMoreTest : public SettingsBrowserTest {
 public:
  SettingsGlicSubpageLearnMoreTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicLearnMoreURLConfig,
          {
              {"glic-shortcuts-learn-more-url", "https://google.com/"},
          }}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicSubpageLearnMoreTest,
                       GlicSettingsLearnMoreEnabled) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage LearnMoreEnabled')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GeicAssistantSwitcher) {
  RunTest("settings/geic_assistant_switcher_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GlicWebActuationSection) {
  RunTest("settings/glic_web_actuation_section_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, GeicSubpage) {
  RunTest("settings/geic_subpage_test.js",
          "runMochaSuite('GeicSubpage Default')");
}

class SettingsGeicSubpageLearnMoreTest : public SettingsBrowserTest {
 public:
  SettingsGeicSubpageLearnMoreTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicLearnMoreURLConfig,
          {
              {"geic-default-tab-access-toggle-learn-more-url",
               "https://google.com/"},
          }}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGeicSubpageLearnMoreTest,
                       GeicSettingsLearnMoreEnabled) {
  RunTest("settings/geic_subpage_test.js",
          "runMochaSuite('GeicSubpage LearnMoreEnabled')");
}

class SettingsGlicPageHeaderLearnMoreTest : public SettingsBrowserTest {
 public:
  SettingsGlicPageHeaderLearnMoreTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicLearnMoreURLConfig,
          {
              {"glic-settings-page-learn-more-url", "https://google.com/"},
          }}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicPageHeaderLearnMoreTest,
                       HeaderLearnMoreEnabled) {
  RunTest("settings/glic_page_test.js",
          "runMochaSuite('GlicPage HeaderLearnMoreEnabled')");
}

class SettingsGlicSubpageLauncherToggleLearnMoreTest
    : public SettingsBrowserTest {
 public:
  SettingsGlicSubpageLauncherToggleLearnMoreTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicLearnMoreURLConfig,
          {
              {"glic-shortcuts-launcher-toggle-learn-more-url",
               "https://google.com/"},
          }}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicSubpageLauncherToggleLearnMoreTest,
                       GlicSettingsLauncherToggleLearnMoreEnabled) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage LauncherToggleLearnMoreEnabled')");
}

class SettingsGlicSubpageLocationToggleLearnMoreTest
    : public SettingsBrowserTest {
 public:
  SettingsGlicSubpageLocationToggleLearnMoreTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicLearnMoreURLConfig,
          {
              {"glic-shortcuts-location-toggle-learn-more-url",
               "https://google.com/"},
          }}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicSubpageLocationToggleLearnMoreTest,
                       GlicSettingsLocationToggleLearnMoreEnabled) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage LocationToggleLearnMoreEnabled')");
}

class SettingsGlicSubpageKeepSidepanelOpenOnNewTabsToggleTest
    : public SettingsBrowserTest {
 public:
  SettingsGlicSubpageKeepSidepanelOpenOnNewTabsToggleTest() {
    scoped_feature_list_.InitWithFeatures({features::kGlicDaisyChainNewTabs},
                                          /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SettingsGlicSubpageKeepSidepanelOpenOnNewTabsToggleTest,
    SettingsGlicSubpageKeepSidepanelOpenOnNewTabsToggleEnabled) {
  RunTest(
      "settings/glic_subpage_test.js",
      "runMochaSuite('GlicSubpage KeepSidepanelOpenOnNewTabsToggleEnabled')");
}

class SettingsGlicSubPageDefaultTabContextToggleTest
    : public SettingsBrowserTest {
 public:
  SettingsGlicSubPageDefaultTabContextToggleTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlicDefaultTabContextSetting},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicSubPageDefaultTabContextToggleTest,
                       SettingsGlicSubPageDefaultTabContextToggleEnabled) {
  RunTest(
      "settings/glic_subpage_test.js",
      "runMochaSuite('GlicSubpage DefaultTabContextSettingFeatureEnabled')");
}

class SettingsGlicSubPageTestBase : public SettingsBrowserTest {
 protected:
  void SigninAndEnableAccountCapability() {
    glic::SigninWithPrimaryAccount(GetProfile());

    auto* const identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile());
    AccountInfo primary_account =
        identity_manager->FindExtendedAccountInfoByAccountId(
            identity_manager->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin));

    AccountCapabilitiesTestMutator mutator(&primary_account);
    mutator.set_can_use_model_execution_features(true);

    signin::UpdateAccountInfoForAccount(identity_manager, primary_account);
  }
};

class SettingsGlicSubPageClosedCaptionsToggleTest
    : public SettingsGlicSubPageTestBase {};

IN_PROC_BROWSER_TEST_F(SettingsGlicSubPageClosedCaptionsToggleTest,
                       ToggleHiddenForUserWithoutAccountCapability) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage ClosedCaptionsToggleHidden')");
}

IN_PROC_BROWSER_TEST_F(SettingsGlicSubPageClosedCaptionsToggleTest,
                       ToggleVisibleForUserWithAccountCapability) {
  SigninAndEnableAccountCapability();
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage ClosedCaptionsToggleVisible')");
}

class SettingsGlicSubPageMicrophoneToggleTest
    : public SettingsGlicSubPageTestBase {};

IN_PROC_BROWSER_TEST_F(SettingsGlicSubPageMicrophoneToggleTest,
                       ToggleHiddenForUserWithoutAccountCapability) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage MicrophoneToggleHidden')");
}

IN_PROC_BROWSER_TEST_F(SettingsGlicSubPageMicrophoneToggleTest,
                       ToggleVisibleForUserWithAccountCapability) {
  SigninAndEnableAccountCapability();
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage MicrophoneToggleVisible')");
}

struct WebActuationTestParams {
  std::string test_name;
  // Command line override switch.
  bool force_show_switch = false;
  // kGlicWebActuationSetting (Global Gate).
  bool setting_feature_enabled = true;
  // Controls kGlicWebActuationSettingsToggle.
  bool toggle_feature_enabled = true;
  // kGlicActorPolicyControlExemption.
  bool policy_control_exemption = false;
  // Tiers that allow web actuation.
  std::string eligible_tiers = "100,200";
  // User subscription AI tier.
  int32_t user_tier = 100;
  // If false, blocks via kAccountCapabilityIneligible.
  bool has_account_capability = true;
  // Simulates a user who has already set the opt-in pref.
  bool consent_pref_set = false;
  // If true, simulates a device/browser managed by an admin.
  bool is_managed_browser = false;
  // Controls the 'GeminiActOnWebSettings' policy.
  // -1: Unset (Policy not applied)
  //  0: kEnabled
  //  1: kDisabled
  int policy_value = -1;
  // Simulate dogfood status.
  bool is_dogfooder = false;
  // Expected Result (The JS Mocha suite to run)
  std::string expected_suite;
};

class SettingsGlicSubPageWebActuationToggleTestBase
    : public SettingsGlicSubPageTestBase {
 protected:
  void SetUserTier(int32_t tier) {
    GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, tier);
  }
};

class SettingsGlicSubPageWebActuationTableTest
    : public SettingsGlicSubPageWebActuationToggleTestBase,
      public testing::WithParamInterface<WebActuationTestParams> {
 public:
  SettingsGlicSubPageWebActuationTableTest() {
    const WebActuationTestParams& p = GetParam();

    std::vector<base::test::FeatureRefAndParams> enabled;
    std::vector<base::test::FeatureRef> disabled;

    if (p.force_show_switch) {
      base::CommandLine::ForCurrentProcess()->AppendSwitch(
          ::switches::kGlicAlwaysShowWebActuationToggle);
    }
    if (p.setting_feature_enabled) {
      enabled.push_back({features::kGlicWebActuationSetting, {}});
    } else {
      disabled.emplace_back(features::kGlicWebActuationSetting);
    }
    if (p.toggle_feature_enabled) {
      enabled.push_back({features::kGlicWebActuationSettingsToggle, {}});
    } else {
      disabled.emplace_back(features::kGlicWebActuationSettingsToggle);
    }

    if (p.policy_control_exemption) {
      enabled.push_back({features::kGlicActorPolicyControlExemption, {}});
    } else {
      disabled.emplace_back(features::kGlicActorPolicyControlExemption);
    }
    enabled.push_back(
        {features::kGlicActor,
         {{features::kGlicActorEligibleTiers.name, p.eligible_tiers}}});
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled, disabled);
  }

  // Register the Mock Policy Provider
  void SetUpInProcessBrowserTestFixture() override {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpOnMainThread() override {
    // Setup Policy Service
    policy_provider_.SetupPolicyServiceForPolicyUpdates(
        GetProfile()->GetProfilePolicyConnector()->policy_service());

    SettingsBrowserTest::SetUpOnMainThread();
    const WebActuationTestParams& p = GetParam();

    // Simulate Managed Browser (Identity/Platform Management)
    if (p.is_managed_browser) {
      scoped_management_service_override_ =
          std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
              policy::ManagementServiceFactory::GetForProfile(GetProfile()),
              policy::EnterpriseManagementAuthority::CLOUD);
    }

    // Apply Enterprise Policy
    if (p.policy_value != -1) {
      policy::PolicyMap policies;
      policies.Set(policy::key::kGeminiActOnWebSettings,
                   policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                   policy::POLICY_SOURCE_ENTERPRISE_DEFAULT,
                   base::Value(p.policy_value), nullptr);
      policy_provider_.UpdateChromePolicy(policies);
    }

    // Standard Account & Tier Setup
    if (p.has_account_capability) {
      SigninAndEnableAccountCapability();
    } else {
      // Just sign in.
      glic::SigninWithPrimaryAccount(GetProfile());
    }

    SetUserTier(p.user_tier);
    if (p.consent_pref_set) {
      glic::GlicKeyedService::Get(GetProfile())
          ->enabling()
          .SetUserEnabledActuationOnWeb(true);
    }
    if (p.is_dogfooder) {
      auto* variations_service = g_browser_process->variations_service();
      CHECK(variations_service);
      variations_service->SetIsLikelyDogfoodClientForTesting(true);
    }
  }

  void TearDownOnMainThread() override {
    // Clean up policy overrides
    scoped_management_service_override_.reset();
    policy_provider_.SetupPolicyServiceForPolicyUpdates(nullptr);
    SettingsBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_management_service_override_;
};

IN_PROC_BROWSER_TEST_P(SettingsGlicSubPageWebActuationTableTest,
                       ToggleVisibilityLogic) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('" + GetParam().expected_suite + "')");
}

std::string GenerateWebActuationSettingsToggleTestName(
    const testing::TestParamInfo<WebActuationTestParams>& info) {
  return info.param.test_name;
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SettingsGlicSubPageWebActuationTableTest,
    testing::Values(
        // --- 1. GATEKEEPERS (Top-level overrides) ---
        WebActuationTestParams{
            .test_name = "SwitchOverride_ForcesVisible",
            .force_show_switch = true,
            .setting_feature_enabled = false,  // Even if feature is off
            .expected_suite = "GlicSubpage WebActuationToggleVisible"},

        WebActuationTestParams{
            .test_name = "FeatureDisabled_ForcesHidden",
            .setting_feature_enabled = false,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"},

        // --- 2. CAPABILITY (Hard security gate) ---
        WebActuationTestParams{
            .test_name = "IneligibleCapability_Hidden",
            .has_account_capability = false,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"},

        // --- 3. ENFORCEMENT (New Rollout: toggle_feature_on = true) ---
        WebActuationTestParams{
            .test_name = "Enforced_TierEligible_Visible",
            .toggle_feature_enabled = true,
            .user_tier = 100,
            .expected_suite = "GlicSubpage WebActuationToggleVisible"},

        // Stored preference keeps the toggle visible.
        WebActuationTestParams{
            .test_name = "Enforced_TierDisallowed_WithPref_Visible",
            .toggle_feature_enabled = true,
            .user_tier = 999,
            .consent_pref_set = true,
            .expected_suite = "GlicSubpage WebActuationToggleVisible"},

        WebActuationTestParams{
            .test_name = "Enforced_NoTiersConfigured_Hidden",
            .eligible_tiers = "",  // Empty allowed list
            .consent_pref_set = true,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"},

        // --- 4. LEGACY / MIGRATION (toggle_feature_on = false) ---
        WebActuationTestParams{
            .test_name = "Legacy_WithPref_Visible",
            .toggle_feature_enabled = false,
            .user_tier = 999,  // Tier ignored in legacy mode
            .consent_pref_set = true,
            .expected_suite = "GlicSubpage WebActuationToggleVisible"},

        WebActuationTestParams{
            .test_name = "Legacy_NoPref_Hidden",
            .toggle_feature_enabled = false,
            .user_tier = 100,  // Valid tier but no pref = hidden
            .consent_pref_set = false,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"},

        WebActuationTestParams{
            .test_name = "Legacy_NoTiersConfigured_Hidden",
            .toggle_feature_enabled = false,
            .eligible_tiers = "",  // Empty allowed list
            .consent_pref_set = true,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"},

        // --- 5. EDGE CASES ---
        WebActuationTestParams{
            .test_name = "SimulateCanActOnWebOnAndOff",
            .policy_control_exemption = true,
            .consent_pref_set = true,
            .expected_suite = "GlicSubpage SimulateCanActOnWebOnAndOff"},

        WebActuationTestParams{
            .test_name = "TierAllowed_ButCapabilityMissing_Hidden",
            .user_tier = 100,
            .has_account_capability = false,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"},

        WebActuationTestParams{
            .test_name = "SmokeTest_DefaultState_Hidden",
            .toggle_feature_enabled = false,
            .user_tier = 0,
            .consent_pref_set = false,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"},

        // --- 6. ENTERPRISE CASES ---
        WebActuationTestParams{
            .test_name = "Managed_PolicyEnabled_Visible",
            .user_tier = 100,
            .is_managed_browser = true,
            .policy_value = 0,  // kEnabled
            .expected_suite = "GlicSubpage WebActuationToggleVisible"},

        WebActuationTestParams{
            .test_name = "Managed_PolicyDisabled_Hidden",
            .user_tier = 100,
            .is_managed_browser = true,
            .policy_value = 1,  // kDisabled
            .expected_suite = "GlicSubpage WebActuationToggleVisibleLocked"},
        // TODO(crbug.com/482100275): Update this test at M148 when the policy
        // pref default value changes.
        WebActuationTestParams{
            .test_name = "Managed_PolicyUnset_DefaultBehavior",
            .user_tier = 100,
            .is_managed_browser = true,
            .policy_value = -1,  // Unset
            .expected_suite = "GlicSubpage WebActuationToggleVisibleLocked"},
        // --- DOGFOOD BYPASS CASES ---
        WebActuationTestParams{
            .test_name = "Dogfooder_BypassesStrictTierCheck_Visible",
            .toggle_feature_enabled = true,
            .user_tier = 999,
            .is_dogfooder = true,
            .expected_suite = "GlicSubpage WebActuationToggleVisible"},

        WebActuationTestParams{
            .test_name = "NonDogfooder_FailsStrictTierCheck_Hidden",
            .toggle_feature_enabled = true,
            .user_tier = 999,
            .is_dogfooder = false,
            .expected_suite = "GlicSubpage WebActuationToggleHidden"}),
    GenerateWebActuationSettingsToggleTestName);

class SettingsGlicSubageDataProtectionTest : public SettingsBrowserTest {
 public:
  SettingsGlicSubageDataProtectionTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicUserStatusCheck, {}},
         {features::kGlicLearnMoreURLConfig,
          {
              {features::kGlicTabAccessToggleLearnMoreURL.name,
               "https://example.com/tab-access"},
              {features::kGlicTabAccessToggleLearnMoreURLDataProtected.name,
               "https://example.com/data-protection"},
          }}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsGlicSubageDataProtectionTest, Strings) {
  RunTest("settings/glic_subpage_test.js",
          "runMochaSuite('GlicSubpage DataProtection_UserStatusCheckEnabled')");
}

class SettingsGlicSubageDataProtectionTest_UserStatusCheckDisabled
    : public SettingsBrowserTest {
 public:
  SettingsGlicSubageDataProtectionTest_UserStatusCheckDisabled() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicLearnMoreURLConfig,
          {
              {features::kGlicTabAccessToggleLearnMoreURL.name,
               "https://example.com/tab-access"},
              {features::kGlicTabAccessToggleLearnMoreURLDataProtected.name,
               "https://example.com/data-protection"},
          }}},
        {features::kGlicUserStatusCheck});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SettingsGlicSubageDataProtectionTest_UserStatusCheckDisabled,
    Strings) {
  RunTest(
      "settings/glic_subpage_test.js",
      "runMochaSuite('GlicSubpage DataProtection_UserStatusCheckDisabled')");
}

// Timeout on Linux dbg bots: https://crbug.com/40881745
#if !(BUILDFLAG(IS_LINUX) && !defined(NDEBUG))
IN_PROC_BROWSER_TEST_F(SettingsTest, SyncSettings) {
  RunTest("settings/people_page_sync_page_test.js",
          "runMochaSuite('SyncSettings')");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, EEAChoiceCountry) {
  RunTest("settings/people_page_sync_page_test.js",
          "runMochaSuite('EEAChoiceCountry')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, FeatureShortcutsPage) {
  RunTest("settings/feature_shortcuts_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, KeyboardShortcutPage) {
  RunTest("settings/keyboard_shortcut_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, OmniboxEverywhereSection) {
  RunTest("settings/omnibox_everywhere_section_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ProtocolHandlers) {
  RunTest("settings/protocol_handlers_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, RecentSitePermissions) {
  RunTest("settings/recent_site_permissions_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, RelatedSettings) {
  RunTest("settings/related_settings_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, RelaunchConfirmationDialog) {
  RunTest("settings/relaunch_confirmation_dialog_test.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, ResetPage) {
  RunTest("settings/reset_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ResetProfileBanner) {
  RunTest("settings/reset_profile_banner_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, Search) {
  RunTest("settings/search_settings_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchableViewContainerMixinLit) {
  RunTest("settings/searchable_view_container_mixin_lit_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchEngineEditDialog) {
  RunTest("settings/search_engine_edit_dialog_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchEngineEntry) {
  RunTest("settings/search_engine_entry_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchEngineIcon) {
  RunTest("settings/search_engine_icon_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchEngineListDialog) {
  RunTest("settings/search_engine_list_dialog_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchEngineMoreEnginesDialog) {
  RunTest("settings/search_engine_more_engines_dialog_test.js", "mocha.run()");
}

// TODO(crbug.com/448517054): Flaky on Linux debug builds.
#if (BUILDFLAG(IS_LINUX) && !defined(NDEBUG))
#define MAYBE_SearchEngines DISABLED_SearchEngines
#else
#define MAYBE_SearchEngines SearchEngines
#endif
IN_PROC_BROWSER_TEST_F(SettingsTest, MAYBE_SearchEngines) {
  RunTest("settings/search_engines_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchMetricsRecorder) {
  RunTest("settings/search_metrics_recorder_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchPageIndex) {
  RunTest("settings/search_page_index_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SearchPage) {
  RunTest("settings/search_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, Section) {
  RunTest("settings/settings_section_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsTest, SecureDnsInput) {
  RunTest("settings/security/secure_dns_test.js",
          "runMochaSuite('SettingsSecureDnsInput')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SecureDns) {
  RunTest("settings/security/secure_dns_test.js",
          "runMochaSuite('SettingsSecureDns')");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, SecurityKeysBioEnrollment) {
  RunTest("settings/security/security_keys_bio_enrollment_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SecurityKeysCredentialManagement) {
  RunTest("settings/security/security_keys_credential_management_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SecurityKeysResetDialog) {
  RunTest("settings/security/security_keys_reset_dialog_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SecurityKeysSetPinDialog) {
  RunTest("settings/security/security_keys_set_pin_dialog_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SettingsCategoryDefaultRadioGroup) {
  RunTest("settings/settings_category_default_radio_group_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SettingsMenu) {
  RunTest("settings/settings_menu_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SettingsRadioGroup) {
  RunTest("settings/settings_radio_group_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SettingsSearchDropdown) {
  RunTest("settings/settings_search_dropdown_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SettingsSearchManager) {
  RunTest("settings/settings_search_manager_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SimpleConfirmationDialog) {
  RunTest("settings/simple_confirmation_dialog_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteDataTest) {
  RunTest("settings/site_data_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteDetailsPermission) {
  RunTest("settings/site_details_permission_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteDetailsPermissionDeviceEntry) {
  RunTest("settings/site_details_permission_device_entry_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteEntry) {
  RunTest("settings/site_entry_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteFavicon) {
  RunTest("settings/site_favicon_test.js", "mocha.run()");
}

#if BUILDFLAG(IS_CHROMEOS)
// Copied from Polymer 2 test. TODO(crbug.com/41439813): flaky, fix.
IN_PROC_BROWSER_TEST_F(SettingsTest, DISABLED_SiteListChromeOS) {
  RunTest("settings/site_list_tests_cros.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteListEntry) {
  RunTest("settings/site_list_entry_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteSettingsMixinLit) {
  RunTest("settings/site_settings_mixin_lit_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SiteShortcutsPage) {
  RunTest("settings/site_shortcuts_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, Slider) {
  RunTest("settings/settings_slider_test.js", "mocha.run()");
}

#if BUILDFLAG(ENABLE_SMART_CARD)
IN_PROC_BROWSER_TEST_F(SettingsTest, SmartCardReadersPage) {
  RunTest("settings/smart_card_readers_page_test.js", "mocha.run()");
}
#endif  // BUILDFLAG(ENABLE_SMART_CARD)

IN_PROC_BROWSER_TEST_F(SettingsTest, SpeedPage) {
  RunTest("settings/speed_page_test.js", "runMochaSuite('SpeedPage')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, CpuPerformanceOverride) {
  RunTest("settings/speed_page_test.js",
          "runMochaSuite('CpuPerformanceOverride')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, CpuPerformanceOverrideFeatureDisabled) {
  RunTest("settings/speed_page_test.js",
          "runMochaSuite('CpuPerformanceOverrideFeatureDisabled')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, OnStartupPage) {
  RunTest("settings/on_startup_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, StartupUrlsPage) {
  RunTest("settings/startup_urls_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, StorageAccessStaticSiteListEntry) {
  RunTest("settings/storage_access_static_site_list_entry_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, StorageAccessSiteListEntry) {
  RunTest("settings/storage_access_site_list_entry_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, StorageAccessSiteList) {
  RunTest("settings/storage_access_site_list_test.js", "mocha.run()");
}
// Flaky on all OSes. TODO(crbug.com/40825327): Enable the test.
IN_PROC_BROWSER_TEST_F(SettingsTest, DISABLED_Subpage) {
  RunTest("settings/settings_subpage_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SyncAccountControl) {
  RunTest("settings/sync_account_control_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, SyncEncryptionOptions) {
  RunTest("settings/sync_encryption_options_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, TabDiscardExceptionDialog) {
  RunTest("settings/tab_discard_exception_dialog_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, ToggleButton) {
  RunTest("settings/settings_toggle_button_test.js", "mocha.run()");
}

#if BUILDFLAG(ENABLE_COMPOSE)
class SettingsComposePageTest : public SettingsBrowserTest {
 public:
  SettingsComposePageTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{compose::features::kEnableComposeProactiveNudge},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    SettingsBrowserTest::SetUpOnMainThread();
    scoped_enable_compose_ = ComposeEnabling::ScopedEnableComposeForTesting();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  ComposeEnabling::ScopedOverride scoped_enable_compose_;
};

IN_PROC_BROWSER_TEST_F(SettingsComposePageTest, ComposePage) {
  RunTest("settings/offer_writing_help_page_test.js",
          "runMochaSuite('ComposePage')");
}
#endif  // BUILDFLAG(ENABLE_COMPOSE)

IN_PROC_BROWSER_TEST_F(SettingsTest, ZoomLevels) {
  RunTest("settings/zoom_levels_test.js", "runMochaSuite('ZoomLevels')");
}

#if !BUILDFLAG(IS_CHROMEOS)
class SettingsSystemPageTest : public SettingsBrowserTest {
 private:
#if BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kRegisterOsUpdateHandlerWin};
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
};

IN_PROC_BROWSER_TEST_F(SettingsSystemPageTest, SystemPage) {
  RunTest("settings/system_page_test.js", "mocha.run()");
}
#endif  //! BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
using SettingsAiPageOfficialTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsAiPageOfficialTest, AiPageOfficial) {
  RunTest("settings/ai_page_official_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsAiPageOfficialTest, OnDeviceAiPage) {
  RunTest("settings/on_device_ai_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsAiPageOfficialTest, OnDeviceAiPageEntry) {
  RunTest("settings/on_device_ai_page_entry_test.js", "mocha.run()");
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

using SettingsAboutPageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsAboutPageTest, AllBuilds) {
  RunTest("settings/about_page_test.js", "runMochaSuite('AllBuilds')");
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
IN_PROC_BROWSER_TEST_F(SettingsAboutPageTest, OfficialBuild) {
  RunTest("settings/about_page_test.js", "runMochaSuite('OfficialBuild')");
}
#endif

using SettingsAllSitesTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsAllSitesTest, AllSites) {
  RunTest("settings/all_sites_test.js", "runMochaSuite('AllSites')");
}

IN_PROC_BROWSER_TEST_F(SettingsTest, PrivacyGuidePromoVisibility) {
  RunTest("settings/privacy_guide_promo_visibility_test.js", "mocha.run()");
}

using SettingsClearBrowsingDataTest = SettingsBrowserTest;

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsClearBrowsingDataTest,
                       DeleteBrowsingDataAccountIndicator) {
  RunTest("settings/clear_browsing_data_account_indicator_test.js",
          "runMochaSuite('DeleteBrowsingDataAccountIndicator')");
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(SettingsClearBrowsingDataTest,
                       DeleteBrowsingDataDialog) {
  RunTest("settings/clear_browsing_data_dialog_test.js",
          "runMochaSuite('DeleteBrowsingDataDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsClearBrowsingDataTest, OtherGoogleDataDialog) {
  RunTest("settings/other_google_data_dialog_test.js",
          "runMochaSuite('OtherGoogleDataDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsClearBrowsingDataTest,
                       DeleteBrowsingDataTimePicker) {
  RunTest("settings/clear_browsing_data_time_picker_test.js",
          "runMochaSuite('DeleteBrowsingDataTimePicker')");
}

using SettingsCookiesPageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsCookiesPageTest, CookiesPageTest) {
  RunTest("settings/cookies_page_test.js", "runMochaSuite('CookiesPageTest')");
}

IN_PROC_BROWSER_TEST_F(SettingsCookiesPageTest, ExceptionsList) {
  RunTest("settings/cookies_page_test.js", "runMochaSuite('ExceptionsList')");
}

IN_PROC_BROWSER_TEST_F(SettingsCookiesPageTest, UniversalOptOut) {
  RunTest("settings/cookies_page_test.js", "runMochaSuite('UniversalOptOut')");
}

// Test with --enable-pixel-output-in-tests enabled, required by fingerprint
// element test using HTML canvas.
class SettingsWithPixelOutputTest : public SettingsBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(::switches::kEnablePixelOutputInTests);
    SettingsBrowserTest::SetUpCommandLine(command_line);
  }
};

// https://crbug.com/40115579 - maybe flaky on Mac?
#if BUILDFLAG(IS_MAC)
#define MAYBE_FingerprintProgressArc DISABLED_FingerprintProgressArc
#else
#define MAYBE_FingerprintProgressArc FingerprintProgressArc
#endif
IN_PROC_BROWSER_TEST_F(SettingsWithPixelOutputTest,
                       MAYBE_FingerprintProgressArc) {
  RunTest("settings/security/fingerprint_progress_arc_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_CHROMEOS)
using SettingsLanguagePageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsLanguagePageTest, AddLanguagesDialog) {
  RunTest("settings/languages_page_test.js",
          "runMochaSuite('LanguagesPage AddLanguagesDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsLanguagePageTest, LanguageMenu) {
  RunTest("settings/languages_page_test.js",
          "runMochaSuite('LanguagesPage LanguageMenu')");
}

IN_PROC_BROWSER_TEST_F(SettingsLanguagePageTest, MetricsBrowser) {
  RunTest("settings/languages_page_metrics_test_browser.js", "mocha.run()");
}
#endif

using SettingsPerformancePageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsPerformancePageTest, TabDiscardExceptionList) {
  RunTest("settings/performance_page_test.js",
          "runMochaSuite('TabDiscardExceptionList')");
}

IN_PROC_BROWSER_TEST_F(SettingsBrowserTest, DiscardIndicator) {
  RunTest("settings/performance_page_test.js",
          "runMochaSuite('DiscardIndicator')");
}

IN_PROC_BROWSER_TEST_F(SettingsPerformancePageTest, PerformanceIntervention) {
  RunTest("settings/performance_page_test.js",
          "runMochaSuite('PerformanceIntervention')");
}

using SettingsMemoryPageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsMemoryPageTest, MemorySaver) {
  RunTest("settings/memory_page_test.js", "runMochaSuite('MemorySaver')");
}

IN_PROC_BROWSER_TEST_F(SettingsBrowserTest, MemorySaverAggressiveness) {
  RunTest("settings/memory_page_test.js",
          "runMochaSuite('MemorySaverAggressiveness')");
}

class SettingsPersonalizationOptionsTest : public SettingsBrowserTest {};

IN_PROC_BROWSER_TEST_F(SettingsPersonalizationOptionsTest, AllBuilds) {
  RunTest("settings/personalization_options_test.js",
          "runMochaSuite('AllBuilds')");
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
IN_PROC_BROWSER_TEST_F(SettingsPersonalizationOptionsTest, OfficialBuild) {
  RunTest("settings/personalization_options_test.js",
          "runMochaSuite('OfficialBuild')");
}
#endif

// Privacy guide page tests.
class SettingsPrivacyGuideTest : public SettingsBrowserTest {
 protected:
  SettingsPrivacyGuideTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kPrivacyGuideForceAvailable}, {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, PrivacyGuidePage) {
  RunTest("settings/privacy_guide_page_test.js",
          "runMochaSuite('PrivacyGuidePage')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, FlowLength) {
  RunTest("settings/privacy_guide_page_test.js", "runMochaSuite('FlowLength')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, MsbbCardNavigations) {
  RunTest("settings/privacy_guide_page_test.js",
          "runMochaSuite('MsbbCardNavigations')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, HistorySyncCardNavigations) {
  RunTest("settings/privacy_guide_page_test.js",
          "runMochaSuite('HistorySyncCardNavigations')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, SafeBrowsingCardNavigations) {
  RunTest("settings/privacy_guide_page_test.js",
          "runMochaSuite('SafeBrowsingCardNavigations')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, CookiesCardNavigations) {
  RunTest("settings/privacy_guide_page_test.js",
          "runMochaSuite('CookiesCardNavigations')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, PrivacyGuideDialog) {
  RunTest("settings/privacy_guide_page_test.js",
          "runMochaSuite('PrivacyGuideDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, Integration) {
  RunTest("settings/privacy_guide_integration_test.js",
          "runMochaSuite('PrivacyGuideEligibleReachedMetrics')");
}

// Privacy guide fragment tests.
IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, WelcomeFragment) {
  RunTest("settings/privacy_guide_welcome_fragment_test.js",
          "runMochaSuite('WelcomeFragment')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, MsbbFragment) {
  RunTest("settings/privacy_guide_msbb_fragment_test.js",
          "runMochaSuite('MsbbFragment')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, HistorySyncFragment) {
  RunTest("settings/privacy_guide_history_sync_fragment_test.js",
          "runMochaSuite('HistorySyncFragment')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, SafeBrowsingFragment) {
  RunTest("settings/privacy_guide_safe_browsing_fragment_test.js",
          "runMochaSuite('SafeBrowsingFragment')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, CookiesFragment) {
  RunTest("settings/privacy_guide_cookies_fragment_test.js",
          "runMochaSuite('CookiesFragment')");
}

// TODO(b/565007916): Fix test.
#if BUILDFLAG(IS_MAC)
#define MAYBE_CompletionFragment DISABLED_CompletionFragment
#else
#define MAYBE_CompletionFragment CompletionFragment
#endif  // BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SettingsPrivacyGuideTest, MAYBE_CompletionFragment) {
  RunTest("settings/privacy_guide_completion_fragment_test.js",
          "runMochaSuite('CompletionFragment')");
}

class SettingsPrivacyPageTest : public SettingsBrowserTest {
 protected:
  SettingsPrivacyPageTest() {
    scoped_feature_list1_.InitWithFeatures(
        {
#if BUILDFLAG(IS_CHROMEOS)
            blink::features::kWebPrinting,
#endif
        },
        {});
    scoped_feature_list2_.InitAndEnableFeatureWithParameters(
        features::kFedCm, {
                              {"DesktopSettings", "true"},
                          });
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list1_;
  base::test::ScopedFeatureList scoped_feature_list2_;
};

IN_PROC_BROWSER_TEST_F(SettingsPrivacyPageTest, PrivacyPage) {
  RunTest("settings/privacy_page_test.js", "runMochaSuite('PrivacyPage')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyPageTest,
                       CookiesSubpageRedesignDisabled) {
  RunTest("settings/privacy_page_test.js",
          "runMochaSuite('CookiesSubpageRedesignDisabled')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyPageTest, CookiesSubpage) {
  RunTest("settings/privacy_page_test.js", "runMochaSuite('CookiesSubpage')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyPageTest, PrivacyGuideRow) {
  RunTest("settings/privacy_page_test.js", "runMochaSuite('PrivacyGuideRow')");
}

IN_PROC_BROWSER_TEST_F(SettingsPrivacyPageTest, HappinessTrackingSurveys) {
  RunTest("settings/privacy_page_test.js",
          "runMochaSuite('HappinessTrackingSurveys')");
}

class SettingsNotificationsPageTest : public SettingsBrowserTest {};

IN_PROC_BROWSER_TEST_F(SettingsNotificationsPageTest, NotificationsPage) {
  RunTest("settings/notifications_page_test.js",
          "runMochaSuite('NotificationsPage')");
}

class SettingsGeolocationPageTest : public SettingsBrowserTest {};

IN_PROC_BROWSER_TEST_F(SettingsGeolocationPageTest, GeolocationPage) {
  RunTest("settings/geolocation_page_test.js",
          "runMochaSuite('GeolocationPage')");
}

class JavascriptOptimizerPageTest : public SettingsBrowserTest {
 public:
  JavascriptOptimizerPageTest() {
    scoped_feature_list_.InitAndDisableFeature(
        content_settings::features::kBlockV8OptimizerOnUnfamiliarSites);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(JavascriptOptimizerPageTest, JavascriptOptimizerPage) {
  RunTest("settings/v8_page_test.js", "runMochaSuite('V8Page')");
}

// TODO(crbug.com/570186404): Remove once kBlockV8OptimizerOnUnfamiliarSites is
// removed.
IN_PROC_BROWSER_TEST_F(JavascriptOptimizerPageTest,
                       BlockOnUnfamiliarSitesFeatureEnabled) {
  RunTest("settings/v8_page_test.js",
          "runMochaSuite('V8Page_BlockOnUnfamiliarSitesFeatureEnabled')");
}

using SettingsRouteTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsRouteTest, Basic) {
  RunTest("settings/route_test.js", "runMochaSuite('Basic')");
}

IN_PROC_BROWSER_TEST_F(SettingsRouteTest, DynamicParameters) {
  RunTest("settings/route_test.js", "runMochaSuite('DynamicParameters')");
}

IN_PROC_BROWSER_TEST_F(SettingsRouteTest, SafetyHub) {
  RunTest("settings/route_test.js", "runMochaSuite('SafetyHub')");
}

// Copied from Polymer 2 test:
// Failing on ChromiumOS dbg. https://crbug.com/263415119
#if (BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)) && !defined(NDEBUG)
#define MAYBE_NonExistentRoute DISABLED_NonExistentRoute
#else
#define MAYBE_NonExistentRoute NonExistentRoute
#endif
IN_PROC_BROWSER_TEST_F(SettingsRouteTest, MAYBE_NonExistentRoute) {
  RunTest("settings/route_test.js", "runMochaSuite('NonExistentRoute')");
}

using SettingsSafetyHubTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsSafetyHubTest, SafetyHubCard) {
  RunTest("settings/safety_hub_card_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsSafetyHubTest, SafetyHubEntryPoint) {
  RunTest("settings/safety_hub_entry_point_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsSafetyHubTest, SafetyHubModule) {
  RunTest("settings/safety_hub_module_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsSafetyHubTest, SafetyHubPage) {
  RunTest("settings/safety_hub_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsSafetyHubTest, UnusedSitePermissionsModule) {
  RunTest("settings/safety_hub_unused_site_permissions_module_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsSafetyHubTest, SafetyHubExtensions) {
  RunTest("settings/safety_hub_extensions_module_test.js", "mocha.run()");
}

// Inherits directly from WebUIMochaBrowserTest (not SettingsBrowserTest) to
// avoid GlicTestEnvironment and feature overrides, keeping default profile
// state aside from the Settings Refresh/Search 2026 flags.
class SettingsSearchDomCoverageTest : public WebUIMochaBrowserTest {
 protected:
  SettingsSearchDomCoverageTest() {
    set_test_loader_host(chrome::kChromeUISettingsHost);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIMochaBrowserTest::SetUpCommandLine(command_line);
    // Forces DeviceHasBattery() to true synchronously so PerformanceSection
    // and <settings-battery-page> agree without async battery-sampling races.
    command_line->AppendSwitch(
        performance_manager::user_tuning::BatterySaverModeManager::
            kForceDeviceHasBatterySwitch);
  }

  std::string GetRegisteredSettingIdsJson() {
    settings_search::SettingsSearchRegistry registry;
    auto sections =
        settings_search::CreateSettingsSections(&registry, GetProfile());

    base::DictValue by_route;
    for (const settings_search::SettingsSearchItem* item :
         registry.GetItems()) {
      by_route.EnsureList(item->route_path())
          ->Append(static_cast<int>(item->id()));
    }
    return base::WriteJson(by_route).value();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      {features::kSettingsRefresh2026, features::kSettingsSearch2026},
      {}};
};

// Verifies bidirectional alignment between C++ SettingsSearchRegistry items and
// visible [data-setting-id] elements in chrome://settings DOM.
IN_PROC_BROWSER_TEST_F(SettingsSearchDomCoverageTest, All) {
  RunTest("settings/settings_search_dom_coverage_test.js",
          base::StrCat({"setRegisteredSettingIds(",
                        GetRegisteredSettingIdsJson(), "); mocha.run();"}));
}

using SettingsSecurityPageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest, Main) {
  RunTest("settings/security/security_page_test.js", "runMochaSuite('Main')");
}

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest, FlagsDisabled) {
  RunTest("settings/security/security_page_test.js",
          "runMochaSuite('FlagsDisabled')");
}

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest,
                       SecurityPageHappinessTrackingSurveys) {
  RunTest("settings/security/security_page_test.js",
          "runMochaSuite('SecurityPageHappinessTrackingSurveys')");
}

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest, JavascriptOptimizer) {
  RunTest("settings/security/security_page_test.js",
          "runMochaSuite('JavascriptOptimizer')");
}

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest, SafeBrowsingDialog) {
  RunTest("settings/security/security_page_test.js",
          "runMochaSuite('SafeBrowsingDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest, SafeBrowsingLabelsAndToggles) {
  RunTest("settings/security/security_page_test.js",
          "runMochaSuite('SafeBrowsingLabelsAndToggles')");
}

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest, SafeBrowsingMetrics) {
  RunTest("settings/security/security_page_test.js",
          "runMochaSuite('SafeBrowsingMetrics')");
}

IN_PROC_BROWSER_TEST_F(SettingsSecurityPageTest, SafeBrowsingRadio) {
  RunTest("settings/security/security_page_test.js",
          "runMochaSuite('SafeBrowsingRadio')");
}

#if !BUILDFLAG(IS_CHROMEOS)
using SettingsSpellCheckPageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsSpellCheckPageTest, AllBuilds) {
  RunTest("settings/spell_check_page_test.js",
          "runMochaSuite('SpellCheck AllBuilds')");
}

IN_PROC_BROWSER_TEST_F(SettingsSpellCheckPageTest, Metrics) {
  RunTest("settings/spell_check_page_metrics_test_browser.js",
          "runMochaSuite('SpellCheckPageMetricsBrowser Metrics')");
}

#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SettingsSpellCheckPageTest, MetricsNotMacOS) {
  RunTest("settings/spell_check_page_metrics_test_browser.js",
          "runMochaSuite('SpellCheckPageMetricsBrowser MetricsNotMacOS')");
}
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
IN_PROC_BROWSER_TEST_F(SettingsSpellCheckPageTest, MetricsOfficialBuild) {
  RunTest("settings/spell_check_page_metrics_test_browser.js",
          "runMochaSuite('SpellCheckPageMetricsBrowser MetricsOfficialBuild')");
}

IN_PROC_BROWSER_TEST_F(SettingsSpellCheckPageTest, OfficialBuild) {
  RunTest("settings/spell_check_page_test.js",
          "runMochaSuite('SpellCheck OfficialBuild')");
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
#endif  // !BUILDFLAG(IS_CHROMEOS)

class SettingsSiteDetailsTest : public SettingsBrowserTest {};

// Disabling on debug due to flaky timeout on Win7 Tests (dbg)(1) bot.
// https://crbug.com/41378604 - later for other platforms in crbug.com/40106090.
// TODO(https://crbug.com/510377224): Re-enable test on windows
// TODO(crbug.com/543717125): Re-enable test on Mac.
#if !defined(NDEBUG) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_SiteDetails DISABLED_SiteDetails
#else
#define MAYBE_SiteDetails SiteDetails
#endif
IN_PROC_BROWSER_TEST_F(SettingsSiteDetailsTest, MAYBE_SiteDetails) {
  RunTest("settings/site_details_test.js", "mocha.run()");
}

class SettingsSiteListTest : public SettingsBrowserTest {};

// TODO(crbug.com/452036455): Disabled on Linux dbg due to flakiness.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_SiteList DISABLED_SiteList
#else
#define MAYBE_SiteList SiteList
#endif
IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, MAYBE_SiteList) {
  RunTest("settings/site_list_test.js", "runMochaSuite('SiteList')");
}

// TODO(crbug.com/41439813, crbug.com/40123519): Flaky test. When it is fixed,
// merge SiteListDisabled back into SiteList.
IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, DISABLED_SiteListDisabled) {
  RunTest("settings/site_list_test.js", "runMochaSuite('DISABLED_SiteList')");
}

IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, SiteListEmbargoedOrigin) {
  RunTest("settings/site_list_test.js",
          "runMochaSuite('SiteListEmbargoedOrigin')");
}

// TODO(crbug.com/41439813): When the bug is fixed, merge
// SiteListCookiesExceptionTypes into SiteList.
IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, SiteListCookiesExceptionTypes) {
  RunTest("settings/site_list_test.js",
          "runMochaSuite('SiteListCookiesExceptionTypes')");
}

IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, SiteListPopulatedWhileHidden) {
  RunTest("settings/site_list_test.js",
          "runMochaSuite('SiteListPopulatedWhileHidden')");
}

IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, SiteListSearchTests) {
  RunTest("settings/site_list_test.js", "runMochaSuite('SiteListSearchTests')");
}

IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, EditExceptionDialog) {
  RunTest("settings/site_list_test.js", "runMochaSuite('EditExceptionDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsSiteListTest, AddExceptionDialog) {
  RunTest("settings/site_list_test.js", "runMochaSuite('AddExceptionDialog')");
}

class SettingsSiteSettingsPageTest : public SettingsBrowserTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      content_settings::features::kSafetyCheckUnusedSitePermissions};
};

// TODO(crbug.com/40884439): Flaky.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_SiteSettingsPage DISABLED_SiteSettingsPage
#else
#define MAYBE_SiteSettingsPage SiteSettingsPage
#endif
IN_PROC_BROWSER_TEST_F(SettingsSiteSettingsPageTest, MAYBE_SiteSettingsPage) {
  RunTest("settings/site_settings_page_test.js",
          "runMochaSuite('SiteSettingsPage')");
}

// TODO(crbug.com/40884439): Flaky.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_UnusedSitePermissionsReview DISABLED_UnusedSitePermissionsReview
#else
#define MAYBE_UnusedSitePermissionsReview UnusedSitePermissionsReview
#endif
IN_PROC_BROWSER_TEST_F(SettingsSiteSettingsPageTest,
                       MAYBE_UnusedSitePermissionsReview) {
  RunTest("settings/site_settings_page_test.js",
          "runMochaSuite('UnusedSitePermissionsReview')");
}

IN_PROC_BROWSER_TEST_F(SettingsSiteSettingsPageTest,
                       ContentSettingsVisibility) {
  RunTest("settings/site_settings_page_test.js",
          "runMochaSuite('ContentSettingsVisibility')");
}

IN_PROC_BROWSER_TEST_F(SettingsSiteSettingsPageTest, SiteSettingsList) {
  RunTest("settings/site_settings_page_test.js",
          "runMochaSuite('SiteSettingsList')");
}

// Tests that the content settings page for Web Printing is not shown by
// default.
class SettingsSiteSettingsPageTestWithoutWebPrinting
    : public SettingsBrowserTest {};

IN_PROC_BROWSER_TEST_F(SettingsSiteSettingsPageTest, SoundPage) {
  RunTest("settings/sound_page_test.js", "runMochaSuite('SoundPage')");
}

#if !BUILDFLAG(IS_CHROMEOS)
using SettingsTranslatePageTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(SettingsTranslatePageTest, TranslateSettings) {
  RunTest("settings/translate_page_test.js",
          "runMochaSuite('TranslatePage TranslateSettings')");
}

IN_PROC_BROWSER_TEST_F(SettingsTranslatePageTest, AlwaysTranslateDialog) {
  RunTest("settings/translate_page_test.js",
          "runMochaSuite('TranslatePage AlwaysTranslateDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsTranslatePageTest, NeverTranslateDialog) {
  RunTest("settings/translate_page_test.js",
          "runMochaSuite('TranslatePage NeverTranslateDialog')");
}

IN_PROC_BROWSER_TEST_F(SettingsTranslatePageTest, SettingsRefresh2026) {
  RunTest("settings/translate_page_test.js",
          "runMochaSuite('TranslatePage SettingsRefresh2026')");
}

IN_PROC_BROWSER_TEST_F(SettingsTranslatePageTest, MetricsBrowser) {
  RunTest("settings/translate_page_metrics_test_browser.js", "mocha.run()");
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

using YourSavedInfoTest = SettingsBrowserTest;

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, AutofillAccount) {
  RunTest("settings/autofill_account_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, CollapsibleAutofillSettingsCard) {
  RunTest("settings/collapsible_autofill_settings_card_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, AutofillPage) {
  RunTest("settings/autofill_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, AutofillPageV2) {
  RunTest("settings/autofill_page_v2_test.js", "mocha.run()");
}

// TODO(crbug.com/545478765): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_AutofillPageIndex DISABLED_AutofillPageIndex
#else
#define MAYBE_AutofillPageIndex AutofillPageIndex
#endif
IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, MAYBE_AutofillPageIndex) {
  RunTest("settings/autofill_page_index_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, IdentityDocsPageTest) {
  RunTest("settings/identity_docs_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, OffersAndLoyaltyCardsPage) {
  RunTest("settings/offers_and_loyalty_cards_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, ShoppingPageTest) {
  RunTest("settings/shopping_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, SuggestionsFromGeminiPage) {
  RunTest("settings/suggestions_from_gemini_page_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(YourSavedInfoTest, TravelPageTest) {
  RunTest("settings/travel_page_test.js", "mocha.run()");
}
