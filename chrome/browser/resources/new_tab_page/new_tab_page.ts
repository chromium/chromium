// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview This file exists to make tests work. Optimizing the NTP
 * flattens most JS files into a single new_tab_page.rollup.js. Therefore, tests
 * cannot import things from individual modules anymore. This file exports the
 * things tests need.
 */

export {COLOR_PROVIDER_CHANGED, ColorChangeUpdater} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
export {GlifAnimationState} from 'chrome://resources/cr_components/composebox/common.js';
export {LhsClientAction, LhsItemPlacement, ThreadsRailAction} from 'chrome://resources/cr_components/composebox/threads_rail.js';
export {PlaceholderTextCycler} from 'chrome://resources/cr_components/searchbox/placeholder_text_cycler.js';
export {SearchboxBrowserProxy} from 'chrome://resources/cr_components/searchbox/searchbox_browser_proxy.js';
export {SearchboxIconElement} from 'chrome://resources/cr_components/searchbox/searchbox_icon.js';
export {SearchboxMatchElement} from 'chrome://resources/cr_components/searchbox/searchbox_match.js';
export type {CrA11yAnnouncerMessagesSentEvent} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
export {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
export type {CrAutoImgElement} from 'chrome://resources/cr_elements/cr_auto_img/cr_auto_img.js';
export type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
export {TooltipPosition} from 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
export {browserProxyFactory as browserCommandProxyFactory} from 'chrome://resources/js/browser_command.mojom-webui.js';
export {BrowserProxyImpl} from 'chrome://resources/js/metrics_reporter/browser_proxy.js';
export {MetricsReporterImpl} from 'chrome://resources/js/metrics_reporter/metrics_reporter.js';
export {getTrustedHTML} from 'chrome://resources/js/static_types.js';
export type {FuseboxAction} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
export {InputSource, QueryActionOverride, SearchboxOverride, SearchboxTutorial, SuggestInventory} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
export {IconType} from 'chrome://resources/mojo/components/omnibox/browser/suggest_template_info.mojom-webui.js';
export {AppElement, CONTEXTUAL_ENTRYPOINT_ELEMENT_ID, CUSTOMIZE_CHROME_BUTTON_ELEMENT_ID, NtpCustomizeChromeEntryPoint, NtpElement, WIDGET_PRESETS_CHIP_ELEMENT_ID} from './app.js';
export {BackgroundManager} from './background_manager.js';
export {CustomizeDialogPage} from './customize_dialog_types.js';
export {C2PA_MARKER, hasC2paMetadata, MAX_C2PA_PIXELS, MAX_C2PA_SEARCH_BYTES, processFile, SUPPORTED_C2PA_FILE_TYPES} from './image_processor.js';
export type {ProcessedFile} from './image_processor.js';
export {LeftHandSideElement, NtpLhsMessageType, ThreadsRailLoadError} from './left_hand_side.js';
export {LhsBrandmarkElement} from './lhs_brandmark.js';
export {LhsErrorViewElement} from './lhs_error_view.js';
export {LhsExpandedHeaderElement} from './lhs_expanded_header.js';
export {LhsGhostLoaderElement} from './lhs_ghost_loader.js';
export {LogoElement} from './logo.js';
export {recordBoolean, recordDuration, recordEnumeration, recordLinearValue, recordLogValue, recordOccurrence, recordPerdecage, recordSmallCount, recordSparseValueWithPersistentHash, recordThreadsRailExpandedAction, recordVoiceAction, ThreadsRailExpandedAction, VoiceAction, VoiceError} from './metrics_utils.js';
export {NtpSearchboxElement} from './ntp_searchbox.js';
export {checkTransparency, isBMP, isPNG, isWebP} from './transparency.js';
export {$$} from './utils.js';
export {WindowProxy} from './window_proxy.js';

export * from './new_tab_page.mojom-webui.js';
export {browserProxyFactory as newTabPageProxyFactory} from './new_tab_page.mojom-webui.js';
export type {ActionChip, PageRemote as ActionChipsPageRemote, TabInfo} from './action_chips.mojom-webui.js';
export {ActionChipsHandlerRemote, browserProxyFactory as actionChipsProxyFactory} from './action_chips.mojom-webui.js';
export type {CalendarEvent, Attachment} from './calendar_data.mojom-webui.js';
export type {ChromeShortcut} from './chrome_shortcuts.mojom-webui.js';
export {ChromeShortcutType, PageHandlerRemote as ChromeShortcutsPageHandlerRemote} from './chrome_shortcuts.mojom-webui.js';
export type {Promo as NtpPromo, NtpPromoHandlerInterface} from './ntp_promo.mojom-webui.js';
export {BrowserPromoType, browserProxyFactory as ntpPromoProxyFactory, ShowNtpPromosResult} from './ntp_promo.mojom-webui.js';
export type {CustomizeChromePageRemote} from './customize_chrome.mojom-webui.js';
export {CustomizeChromeSection} from './customize_chrome.mojom-webui.js';
export type {CustomizeButtonsDocumentRemote} from './customize_buttons.mojom-webui.js';
export {browserProxyFactory as customizeButtonsProxyFactory, CustomizeButtonsHandlerRemote, SidePanelOpenTrigger} from './customize_buttons.mojom-webui.js';
export {DriveSuggestionHandlerRemote} from './drive_suggestion.mojom-webui.js';
export type {File} from './file_suggestion.mojom-webui.js';
export {RecommendationType, TimeBucket} from './file_suggestion.mojom-webui.js';
export {GoogleCalendarPageHandlerRemote} from './google_calendar.mojom-webui.js';
export {MicrosoftFilesPageHandlerRemote} from './microsoft_files.mojom-webui.js';
export {PageHandlerRemote as TabResumptionPageHandlerRemote, ScoredURLUserAction} from './most_relevant_tab_resumption.mojom-webui.js';
export {AuthType, MicrosoftAuthUntrustedDocumentRemote} from './ntp_microsoft_auth_shared_ui.mojom-webui.js';
export type {OpenWindow, PageRemote as OpenWindowsPageRemote} from './open_windows.mojom-webui.js';
export {browserProxyFactory as openWindowsProxyFactory, PageHandlerRemote as OpenWindowsPageHandlerRemote} from './open_windows.mojom-webui.js';
export {OutlookCalendarPageHandlerRemote} from './outlook_calendar.mojom-webui.js';
export type {PageRemote as RecentlyClosedPageRemote, RecentlyClosedEntry} from './recently_closed.mojom-webui.js';
export {browserProxyFactory as recentlyClosedProxyFactory, EntryType as RecentlyClosedEntryType, PageHandlerRemote as RecentlyClosedPageHandlerRemote} from './recently_closed.mojom-webui.js';
export type {TabGroup} from './tab_groups.mojom-webui.js';
export {PageHandlerRemote as TabGroupsPageHandlerRemote} from './tab_groups.mojom-webui.js';
export {Color} from './tab_group_types.mojom-webui.js';
export type {URLVisit} from './url_visit_types.mojom-webui.js';
export {DecorationType, FormFactor, VisitSource} from './url_visit_types.mojom-webui.js';
export type {PageRemote as WidgetPlatformPageRemote, PresetDetails, WidgetLayoutItem, WidgetPlatformState, WidgetSize} from './widget_platform.mojom-webui.js';
export {browserProxyFactory as widgetPlatformProxyFactory, PageHandlerRemote as WidgetPlatformPageHandlerRemote} from './widget_platform.mojom-webui.js';
// <if expr="not is_official_build">
export {FooHandlerRemote} from './foo.mojom-webui.js';
// </if>
