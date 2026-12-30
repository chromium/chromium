// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './settings_ui/settings_ui.js';

export {CrPolicyPrefIndicatorElement} from '/shared/settings/controls/cr_policy_pref_indicator.js';
export {ExtensionControlledIndicatorElement} from '/shared/settings/controls/extension_controlled_indicator.js';
export {ExtensionControlBrowserProxyImpl} from '/shared/settings/extension_control_browser_proxy.js';
export type {ExtensionControlBrowserProxy} from '/shared/settings/extension_control_browser_proxy.js';
export {LifetimeBrowserProxyImpl} from '/shared/settings/lifetime_browser_proxy.js';
export type {LifetimeBrowserProxy} from '/shared/settings/lifetime_browser_proxy.js';
export {ProfileInfoBrowserProxyImpl} from '/shared/settings/people_page/profile_info_browser_proxy.js';
export type {ProfileInfo, ProfileInfoBrowserProxy} from '/shared/settings/people_page/profile_info_browser_proxy.js';
export {ChromeSigninAccessPoint, ChromeSigninUserChoice, PageStatus, SignedInState, StatusAction, SyncBrowserProxyImpl, syncPrefsIndividualDataTypes, TrustedVaultBannerState, UserSelectableType} from '/shared/settings/people_page/sync_browser_proxy.js';
export type {ChromeSigninUserChoiceInfo, StoredAccount, SyncBrowserProxy, SyncPrefs, SyncStatus} from '/shared/settings/people_page/sync_browser_proxy.js';
export {prefToString, stringToPrefValue} from '/shared/settings/prefs/pref_util.js';
export {PrefKeyObserverMixinLit} from '/shared/settings/prefs2/pref_key_observer_mixin_lit.js';
export type {PrefKeyObserverMixinLitInterface} from '/shared/settings/prefs2/pref_key_observer_mixin_lit.js';
export {PrefService} from '/shared/settings/prefs2/pref_service.js';
export {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
export type {PrefServiceObserverMixinLitInterface} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
export {PrefsBrowserProxy} from '/shared/settings/prefs2/prefs_browser_proxy.js';
export {SecureDnsMode, SecureDnsUiManagementMode, SecurityPageBrowserProxyImpl} from '/shared/settings/security_page/security_page_browser_proxy.js';
export type {ResolverOption, SecureDnsSetting, SecurityPageBrowserProxy} from '/shared/settings/security_page/security_page_browser_proxy.js';
export {browserProxyFactory as customizeColorSchemeModeBrowserProxyFactory, ColorSchemeMode, CustomizeColorSchemeModeClientCallbackRouter, CustomizeColorSchemeModeClientRemote, CustomizeColorSchemeModeHandlerRemote} from 'chrome://resources/cr_components/customize_color_scheme_mode/customize_color_scheme_mode.mojom-webui.js';
export type {BrowserProxy as CustomizeColorSchemeModeBrowserProxy} from 'chrome://resources/cr_components/customize_color_scheme_mode/customize_color_scheme_mode.mojom-webui.js';
export {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
export type {CrA11yAnnouncerMessagesSentEvent} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
export {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
export {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
export {CrDialogElement} from 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
export {CrDrawerElement} from 'chrome://resources/cr_elements/cr_drawer/cr_drawer.js';
export {CrLinkRowElement} from 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
export {CrRadioButtonElement} from 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button.js';
export {CrRadioGroupElement} from 'chrome://resources/cr_elements/cr_radio_group/cr_radio_group.js';
export {CrToggleElement} from 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
export {CrToolbarElement} from 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar.js';
export {CrToolbarSearchFieldElement} from 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar_search_field.js';
export {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
export {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
export type {OpenWindowProxy} from 'chrome://resources/js/open_window_proxy.js';
export {PluralStringProxyImpl} from 'chrome://resources/js/plural_string_proxy.js';
export {getTrustedHTML} from 'chrome://resources/js/static_types.js';
export {SettingsAboutPageElement} from './about_page/about_page.js';
export {ControlledRadioButtonElement} from './controls/controlled_radio_button.js';
export {DEFAULT_CHECKED_VALUE, DEFAULT_UNCHECKED_VALUE} from './controls/settings_boolean_control_mixin.js';
export {SettingsDropdownMenuElement} from './controls/settings_dropdown_menu.js';
export {SettingsRadioGroupElement} from './controls/settings_radio_group.js';
export {SettingsToggleButtonElement} from './controls/settings_toggle_button.js';
// clang-format off
// <if expr="_google_chrome">
export {ABOUT_PAGE_PRIVACY_POLICY_URL} from './about_page/about_page.js';
// </if>
export {AboutPageBrowserProxyImpl, UpdateStatus} from './about_page/about_page_browser_proxy.js';
export type {AboutPageBrowserProxy} from './about_page/about_page_browser_proxy.js';
// <if expr="_google_chrome and is_macosx">
export type {PromoteUpdaterStatus} from './about_page/about_page_browser_proxy.js';
// </if>
// clang-format on
export {ActiveTimer} from './active_timer.js';
export {SettingsAiInfoCardElement} from './ai_page/ai_info_card.js';
export {SettingsAiLoggingInfoBulletElement} from './ai_page/ai_logging_info_bullet.js';
export {SettingsAiPageElement} from './ai_page/ai_page.js';
export {SettingsAiPageIndexElement} from './ai_page/ai_page_index.js';
export {ChromeSuggestionsSettingsValue, GlicAssistantSelection, ModelExecutionEnterprisePolicyValue} from './ai_page/constants.js';
export {AppearanceBrowserProxyImpl, SystemTheme} from './appearance_page/appearance_browser_proxy.js';
export type {AppearanceBrowserProxy} from './appearance_page/appearance_browser_proxy.js';
export {SettingsAppearancePageElement} from './appearance_page/appearance_page.js';
export {SettingsAppearancePageIndexElement} from './appearance_page/appearance_page_index.js';
export {SettingsAppearancePageV2Element} from './appearance_page/appearance_page_v2.js';
export {HomeUrlInputElement} from './appearance_page/home_url_input.js';
export {SettingsAutofillAiEntriesListElement} from './autofill_page/autofill_ai_entries_list.js';
export {SettingsAutofillPageElement} from './autofill_page/autofill_page.js';
export {SettingsAutofillPageIndexElement} from './autofill_page/autofill_page_index.js';
export {SettingsAutofillPageV2Element} from './autofill_page/autofill_page_v2.js';
export {CollapsibleAutofillSettingsCardElement} from './autofill_page/collapsible_autofill_settings_card.js';
export {PasswordManagerImpl, PasswordManagerPage} from './autofill_page/passwords/password_manager_proxy.js';
export type {PasswordManagerProxy} from './autofill_page/passwords/password_manager_proxy.js';
export {DataManagementSurvey, SavedInfoHandlerImpl} from './autofill_page/saved_info_handler_proxy.js';
export type {PasswordCount, SavedInfoHandlerProxy} from './autofill_page/saved_info_handler_proxy.js';
// <if expr="not is_chromeos">
export {DefaultBrowserBrowserProxyImpl} from './default_browser_page/default_browser_browser_proxy.js';
export type {DefaultBrowserBrowserProxy, DefaultBrowserInfo} from './default_browser_page/default_browser_browser_proxy.js';
export {SettingsDefaultBrowserPageElement} from './default_browser_page/default_browser_page.js';
// </if>
export {SettingsFocusListContainerElement} from './focus_list_container.js';
export {SettingsGeicAssistantSwitcherElement} from './geic_page/geic_assistant_switcher.js';
export {SettingsGeicSubpageElement} from './geic_page/geic_subpage.js';
export {GlicBrowserProxyImpl} from './glic_page/glic_browser_proxy.js';
export type {GlicBrowserProxy, LoginPermission} from './glic_page/glic_browser_proxy.js';
export {SettingsGlicPageElement} from './glic_page/glic_page.js';
export {SettingsGlicPageFeaturePrefName, SettingsGlicSubpageElement} from './glic_page/glic_subpage.js';
export {SettingsGlicWebActuationSectionElement} from './glic_page/glic_web_actuation_section.js';
export {resetGlobalScrollTargetForTesting, setGlobalScrollTarget} from './global_scroll_target_mixin.js';
export {SettingsHomePageElement} from './home_page/home_page.js';
export {SettingsHomePageIndexElement} from './home_page/home_page_index.js';
export {ProfileHeaderElement} from './home_page/profile_header.js';
export {QuickActionChipElement} from './home_page/quick_action_chip.js';
export {loadTimeData} from './i18n_setup.js';
// <if expr="not is_chromeos">
export {convertLanguageCodeForChrome, convertLanguageCodeForTranslate, getBaseLanguage, isTranslateBaseLanguage} from './languages_page/languages_util.js';
// </if>
// clang-format off
export {AiPageComposeInteractions, AiPageInteractions, AiPageSuggestionsInteractions, AutofillAiWalletNoticeFunnelEvents, AutofillSettingsReferrer, CardBenefitsUserAction, CvcDeletionUserAction, DeleteBrowsingDataAction, MetricsBrowserProxyImpl, PrivacyElementInteractions, PrivacyGuideInteractions, PrivacyGuideSettingsStates, PrivacyGuideStepsEligibleAndReached, SafeBrowsingInteractions, SafetyCheckUnusedSitePermissionsModuleInteractions, SafetyHubCardState, SafetyHubEntryPoint, SafetyHubModuleType, SafetyHubSurfaces, SettingsSearchExitReasonDesktop, SuggestionsFromGeminiAction, SuggestionsFromGeminiEntryPoint, YourSavedInfoDataCategory, YourSavedInfoDataChip, YourSavedInfoRelatedService} from './metrics_browser_proxy.js';
export type {MetricsBrowserProxy} from './metrics_browser_proxy.js';
// <if expr="_google_chrome">
export {AiPageOnDeviceAiTurnOffDialogAction} from './metrics_browser_proxy.js';
// </if>
// clang-format on
export {OnStartupBrowserProxyImpl} from './on_startup_page/on_startup_browser_proxy.js';
export type {NtpExtension, OnStartupBrowserProxy} from './on_startup_page/on_startup_browser_proxy.js';
export {PrefValues, SettingsOnStartupPageElement} from './on_startup_page/on_startup_page.js';
export {SettingsStartupUrlDialogElement} from './on_startup_page/startup_url_dialog.js';
export {EDIT_STARTUP_URL_EVENT, SettingsStartupUrlEntryElement} from './on_startup_page/startup_url_entry.js';
export {SettingsStartupUrlsPageElement} from './on_startup_page/startup_urls_page.js';
export {StartupUrlsPageBrowserProxyImpl} from './on_startup_page/startup_urls_page_browser_proxy.js';
export type {StartupPageInfo, StartupUrlsPageBrowserProxy} from './on_startup_page/startup_urls_page_browser_proxy.js';
export {pageVisibility, resetPageVisibilityForTesting} from './page_visibility.js';
export type {PageVisibility} from './page_visibility.js';
// <if expr="is_chromeos">
export {AccountManagerBrowserProxyImpl} from './people_page/account_manager_browser_proxy.js';
export type {Account, AccountManagerBrowserProxy} from './people_page/account_manager_browser_proxy.js';
// </if>
export {SettingsPeoplePageElement} from './people_page/people_page.js';
export {SettingsPeoplePageIndexElement} from './people_page/people_page_index.js';
export {SettingsSyncAccountControlElement} from './people_page/sync_account_control.js';
export {BATTERY_SAVER_MODE_PREF, SettingsBatteryPageElement} from './performance_page/battery_page.js';
export {MEMORY_SAVER_MODE_AGGRESSIVENESS_PREF, MEMORY_SAVER_MODE_PREF, SettingsMemoryPageElement} from './performance_page/memory_page.js';
export {PerformanceBrowserProxyImpl, PerformanceFeedbackCategory} from './performance_page/performance_browser_proxy.js';
export type {CpuPerformanceInfo, PerformanceBrowserProxy} from './performance_page/performance_browser_proxy.js';
export {BatterySaverModeState, MemorySaverModeAggressiveness, MemorySaverModeExceptionListAction, MemorySaverModeState, PerformanceMetricsProxyImpl} from './performance_page/performance_metrics_proxy.js';
export type {PerformanceMetricsProxy} from './performance_page/performance_metrics_proxy.js';
export {DISCARD_RING_PREF, PERFORMANCE_INTERVENTION_NOTIFICATION_PREF, SettingsPerformancePageElement} from './performance_page/performance_page.js';
export {SettingsPerformancePageIndexElement} from './performance_page/performance_page_index.js';
export {SpeedPageElement} from './performance_page/speed_page.js';
export {ExceptionEditDialogElement} from './performance_page/tab_discard/exception_edit_dialog.js';
export {ExceptionEntryElement} from './performance_page/tab_discard/exception_entry.js';
export {ExceptionListElement, TAB_DISCARD_EXCEPTIONS_OVERFLOW_SIZE} from './performance_page/tab_discard/exception_list.js';
export {ExceptionAddDialogTabs, ExceptionTabbedAddDialogElement} from './performance_page/tab_discard/exception_tabbed_add_dialog.js';
export {MAX_TAB_DISCARD_EXCEPTION_RULE_LENGTH, TAB_DISCARD_EXCEPTIONS_MANAGED_PREF, TAB_DISCARD_EXCEPTIONS_PREF} from './performance_page/tab_discard/exception_validation_mixin.js';
export {HOVER_CARD_IMAGES_PREF, HOVER_CARD_MEMORY_USAGE_PREF, SettingsTabHoverPreviewPageElement} from './performance_page/tab_hover_preview_page.js';
export {HatsBrowserProxyImpl, SecurityPageInteraction, TrustSafetyInteraction} from './privacy_page/hats_browser_proxy.js';
export type {HatsBrowserProxy} from './privacy_page/hats_browser_proxy.js';
export {PrivacyGuideBrowserProxyImpl} from './privacy_page/privacy_guide/privacy_guide_browser_proxy.js';
export type {PrivacyGuideBrowserProxy} from './privacy_page/privacy_guide/privacy_guide_browser_proxy.js';
export {SettingsPrivacyPageElement} from './privacy_page/privacy_page.js';
export {PrivacyPageBrowserProxyImpl} from './privacy_page/privacy_page_browser_proxy.js';
export type {MetricsReporting, PrivacyPageBrowserProxy} from './privacy_page/privacy_page_browser_proxy.js';
export {SettingsPrivacyPageIndexElement} from './privacy_page/privacy_page_index.js';
export {SafeBrowsingSetting} from './privacy_page/security/safe_browsing_types.js';
export {RelaunchMixinLit, RestartType} from './relaunch_mixin_lit.js';
export {ResetBrowserProxyImpl} from './reset_page/reset_browser_proxy.js';
export type {ResetBrowserProxy} from './reset_page/reset_browser_proxy.js';
export {SettingsResetProfileBannerElement} from './reset_page/reset_profile_banner.js';
export {AiSettingsSection, buildRouter, getTopLevelRoute, resetRouterForTesting, routes} from './route.js';
export {Route, Router} from './router.js';
export type {SettingsRoutes} from './router.js';
export {getDeepLinkSettingId, showDeepLinkedSetting} from './search/deep_link.js';
export {SettingsSearchDropdownElement} from './search/settings_search_dropdown.js';
export {MAX_SEARCH_RESULTS, SettingsSearchManagerImpl} from './search/settings_search_manager.js';
export type {SettingsSearchManager, SettingsSearchRequest} from './search/settings_search_manager.js';
export {MAX_DWELL_TIME_MS, QUERY_SUBMITTED_DELAY_MS, SearchMetricsRecorder} from './search_metrics_recorder.js';
export {ExtensionControlledMessageElement} from './search_page/extension_controlled_message.js';
export {FeatureShortcutsPageElement} from './search_page/feature_shortcuts_page.js';
export {KeyboardShortcutPageElement} from './search_page/keyboard_shortcut_page.js';
export {OmniboxEverywhereBrowserProxyImpl} from './search_page/omnibox_everywhere_browser_proxy.js';
export type {OmniboxEverywhereBrowserProxy} from './search_page/omnibox_everywhere_browser_proxy.js';
export {SettingsOmniboxEverywhereSectionElement} from './search_page/omnibox_everywhere_section.js';
export {SettingsSearchEngineListDialogElement} from './search_page/search_engine_list_dialog.js';
export {SettingsSearchEngineMoreEnginesDialogElement} from './search_page/search_engine_more_engines_dialog.js';
export {ChoiceMadeLocation, SearchEnginesBrowserProxyImpl, SearchEnginesInteractions} from './search_page/search_engines_browser_proxy.js';
export type {CategorizedTemplateUrls, DefaultSearchEnginePickerData, SearchEngine, SearchEngineId, SearchEnginesBrowserProxy, SearchEnginesInfo} from './search_page/search_engines_browser_proxy.js';
export {SettingsSearchPageElement} from './search_page/search_page.js';
export {SettingsSearchPageIndexElement} from './search_page/search_page_index.js';
export {SiteShortcutsPageElement} from './search_page/site_shortcuts_page.js';
export {getSearchManager, SearchRequest, setSearchManagerForTesting, showBubble} from './search_settings.js';
export type {SearchManager} from './search_settings.js';
export {SettingId} from './setting_id.mojom-webui.js';
export {SettingsMainElement} from './settings_main/settings_main.js';
export {SettingsMenuElement} from './settings_menu/settings_menu.js';
export {RelatedSettingsButtonElement} from './settings_page/related_settings_button.js';
export {RelatedSettingsSectionElement} from './settings_page/related_settings_section.js';
export {SearchableViewContainerMixinLit} from './settings_page/searchable_view_container_mixin_lit.js';
export {SettingsSectionElement} from './settings_page/settings_section.js';
export {SettingsViewMixinLit} from './settings_page/settings_view_mixin_lit.js';
export {browserProxyFactory as settingsSearchBrowserProxyFactory} from './settings_search.mojom-webui.js';
export type {SearchResult, SettingsSearchHandlerInterface} from './settings_search.mojom-webui.js';
export {MAX_QUERY_LENGTH, SettingsUiElement} from './settings_ui/settings_ui.js';
export {SiteFaviconElement} from './site_favicon.js';
export {convertDateToWindowsEpoch} from './time.js';
export {WindowProxyImpl} from './window_proxy.js';
export type {WindowProxy} from './window_proxy.js';
