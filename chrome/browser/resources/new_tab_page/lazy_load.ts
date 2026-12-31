// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview This file holds dependencies that are deliberately excluded
 * from the main app.js module, to force them to load after other app.js
 * dependencies. This is done to improve performance of initial rendering of
 * core elements of the landing page, by delaying loading of non-core
 * elements (either not visible by default or not as performance critical).
 */

// LINT.IfChange(LazyLoadedModules)
import './action_chips/action_chips.js';
import './doodle_share_dialog.js';
import './focus_mode_toggle/focus_mode_toggle.js';
import './iframe.js';
import './lens_upload_dialog.js';
import './management_notice.js';
import './modules/module_descriptors.js';
import './modules/modules.js';
import './modules/widget_platform/browse_widgets.js';
import './modules/widget_platform/onboarding_banner.js';
import './modules/widget_platform/widget_sign_in_prompt.js';
import './ntp_composebox.js';
import './ntp_promo/individual_promos.js';
import './preset_chip/preset_chip.js';
import './voice_search_overlay.js';
import '/shared/customize_buttons/customize_buttons.js';
import 'chrome://resources/cr_components/composebox/composebox_voice_search.js';
import 'chrome://resources/cr_components/most_visited/most_visited.js';
import 'chrome://resources/cr_components/search/animated_glow.js';
import 'chrome://resources/cr_elements/cr_auto_img/cr_auto_img.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';

// LINT.ThenChange(
//     //chrome/browser/resources/new_tab_page/new_tab_page_eager.ts:LazyLoadedModules,
//     //chrome/test/data/webui/new_tab_page/lazy_load_test.ts:LazyLoadedModules
// )

export {CustomizeButtonsElement} from '/shared/customize_buttons/customize_buttons.js';
export {FooterElement as FooterClickElement} from '/shared/footer_utils.js';
export type {ComposeboxFile, ComposeboxFuseboxActionRequest} from 'chrome://resources/cr_components/composebox/common.js';
export {SubmitButtonIconType} from 'chrome://resources/cr_components/composebox/common.js';
export {AimButtonMode} from 'chrome://resources/cr_components/composebox/composebox_aim_button.js';
export {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
export {ComposeboxVoiceSearchElement} from 'chrome://resources/cr_components/composebox/composebox_voice_search.js';
export type {LhsRailConfig, LhsRailItem} from 'chrome://resources/cr_components/composebox/threads_rail.js';
export {LhsClientAction, LhsIconRenderMode, LhsItemPlacement, ThreadsRailAction, ThreadsRailElement} from 'chrome://resources/cr_components/composebox/threads_rail.js';
export {WindowProxy as ComposeboxWindowProxy} from 'chrome://resources/cr_components/composebox/window_proxy.js';
export {PageImageServiceBrowserProxy} from 'chrome://resources/cr_components/page_image_service/browser_proxy.js';
export {MojoPluralStringProxy as NTPPluralStringProxyImpl} from 'chrome://resources/cr_components/search/mojo_plural_string_proxy.js';
export {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
export {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
export type {ActionChipClickDetail} from './action_chips/action_chips.js';
export {ActionChipsElement, resetRequestTimingRecordedForTesting} from './action_chips/action_chips.js';
export {DoodleShareDialogElement} from './doodle_share_dialog.js';
export {FocusModeToggleElement} from './focus_mode_toggle/focus_mode_toggle.js';
export {IframeElement} from './iframe.js';
export type {PageRemote as LaunchpadPageRemote} from './launchpad.mojom-webui.js';
export {browserProxyFactory as launchpadProxyFactory, MAX_URLS_TO_OPEN_IN_TAB_GROUP, PageHandlerRemote as LaunchpadPageHandlerRemote} from './launchpad.mojom-webui.js';
export type {LaunchpadAction, LaunchpadTask, SourceReference as LaunchpadSourceReference, TasksGenerationMetadata as LaunchpadTasksGenerationMetadata} from './launchpad_types.mojom-webui.js';
export {TaskStatus as LaunchpadTaskStatus} from './launchpad_types.mojom-webui.js';
export {LensErrorType, LensFormElement, LensSubmitType} from './lens_form.js';
export {LensUploadDialogAction, LensUploadDialogElement, LensUploadDialogError} from './lens_upload_dialog.js';
export {ManagementNoticeElement, ManagementNoticeVariant} from './management_notice.js';
export {microsoftAuthModuleDescriptor, MicrosoftAuthModuleElement} from './modules/authentication/microsoft_auth_module.js';
export {CalendarElement} from './modules/calendar/calendar.js';
export {CalendarEventElement} from './modules/calendar/calendar_event.js';
export {CalendarTimelineElement} from './modules/calendar/calendar_timeline.js';
export {computeTimelineLayout} from './modules/calendar/calendar_timeline_utils.js';
export type {TimelineBlock, TimelineLayout, TimelineTick, TimelineWindow} from './modules/calendar/calendar_timeline_utils.js';
export {CalendarAction} from './modules/calendar/common.js';
export {googleCalendarDescriptor, GoogleCalendarModuleElement} from './modules/calendar/google_calendar_module.js';
export {GoogleCalendarProxyImpl} from './modules/calendar/google_calendar_proxy.js';
export {outlookCalendarDescriptor, OutlookCalendarModuleElement} from './modules/calendar/outlook_calendar_module.js';
export {OutlookCalendarProxyImpl} from './modules/calendar/outlook_calendar_proxy.js';
export {ChromeShortcutsProxyImpl} from './modules/chrome_shortcuts/chrome_shortcuts_proxy.js';
export {chromeShortcutsDescriptor, ChromeShortcutsWidgetElement} from './modules/chrome_shortcuts/chrome_shortcuts_widget.js';
// <if expr="not is_official_build">
export {FooProxy} from './modules/dummy/foo_proxy.js';
export {dummyV2Descriptor, ModuleElement as DummyModuleElement} from './modules/dummy/module.js';
// </if>
export {driveModuleDescriptor, DriveModuleElement} from './modules/file_suggestion/drive_module.js';
export {FileProxy} from './modules/file_suggestion/file_module_proxy.js';
export {FileAction, FileSuggestionElement} from './modules/file_suggestion/file_suggestion.js';
export {microsoftFilesModuleDescriptor, MicrosoftFilesModuleElement} from './modules/file_suggestion/microsoft_files_module.js';
export {MicrosoftFilesProxyImpl} from './modules/file_suggestion/microsoft_files_proxy.js';
export {InfoDialogElement} from './modules/info_dialog.js';
export {LaunchpadUserAction} from './modules/launchpad/launchpad_metrics.js';
export {LaunchpadTaskItemElement} from './modules/launchpad/launchpad_task_item.js';
export {LaunchpadTaskListElement} from './modules/launchpad/launchpad_task_list.js';
export {launchpadDescriptor, LaunchpadWidgetElement} from './modules/launchpad/launchpad_widget.js';
export {ParentTrustedDocumentProxy} from './modules/microsoft_auth_frame_connector.js';
export {ModuleDescriptor} from './modules/module_descriptor.js';
export type {InitializeModuleCallback, Module} from './modules/module_descriptor.js';
export {ModuleHeaderElement as ModuleHeaderElementV2} from './modules/module_header.js';
export type {WidgetResizeMenuState, WidgetResizeOption, WidgetResizeStateRequestEvent} from './modules/module_header.js';
export {ModuleRegistry} from './modules/module_registry.js';
export {ModuleWrapperElement} from './modules/module_wrapper.js';
export type {ModuleInstance, WidgetSpanChangedEvent} from './modules/module_wrapper.js';
export {ModulesElement, SUPPORTED_MODULE_WIDTHS} from './modules/modules.js';
export type {DisableModuleEvent, DismissModuleElementEvent, DismissModuleInstanceEvent, NamedWidth} from './modules/modules.js';
export {mostRelevantTabResumptionDescriptor, MostRelevantTabResumptionModuleElement} from './modules/most_relevant_tab_resumption/module.js';
export {MostRelevantTabResumptionProxyImpl} from './modules/most_relevant_tab_resumption/most_relevant_tab_resumption_proxy.js';
export {IconContainerElement} from './modules/tab_groups/icon_container.js';
export {COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_DOT_PREFIX, COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_PREFIX, colorIdToString, tabGroupsDescriptor, TabGroupsModuleElement} from './modules/tab_groups/module.js';
export {TabGroupsProxyImpl} from './modules/tab_groups/tab_groups_proxy.js';
export type {WidgetAutoScrollConfig} from './modules/widget_auto_scroller.js';
export {computeAutoScrollDelta, findScrollContainer, WidgetAutoScroller} from './modules/widget_auto_scroller.js';
export {BrowseWidgetsElement} from './modules/widget_platform/browse_widgets.js';
export {OnboardingBannerElement} from './modules/widget_platform/onboarding_banner.js';
export {computePackWaste, findBestOrder, isSameOrder, pickOptimalColumns, placeGridItems, reconcileOrder, simulateSlotDistance, WidgetDragController} from './modules/widget_platform/widget_drag_controller.js';
export type {DragPhase, DragState, GridPlacement, WidgetDragHost} from './modules/widget_platform/widget_drag_controller.js';
export {hideOverflowingRows, WidgetOverflowObserver} from './modules/widget_platform/widget_overflow_helper.js';
export {GRID_GAP_WIDTH, GRID_NARROW_COLUMN_WIDTH, GRID_ROW_HEIGHT, WidgetPlatformElement} from './modules/widget_platform/widget_platform.js';
export type {WidgetOrderChangedEvent} from './modules/widget_platform/widget_platform.js';
export {WidgetPlatformProxy} from './modules/widget_platform/widget_platform_proxy.js';
export type {PresetDetailsListener, WidgetPlatformStateListener} from './modules/widget_platform/widget_platform_proxy.js';
export {SIGN_IN_URL, WidgetSignInPromptElement} from './modules/widget_platform/widget_sign_in_prompt.js';
export {computeOpenWindowsGridLayout, openWindowsDescriptor, OpenWindowsWidgetElement} from './modules/widget_platform/widgets/open_windows/open_windows_widget.js';
export {recentlyClosedDescriptor, RecentlyClosedWidgetElement, REOPENED_DISPLAY_DURATION_MS} from './modules/widget_platform/widgets/recently_closed/recently_closed_widget.js';
export {calculateSnappedSpan} from './modules/widget_resize_controller.js';
export type {NewTabFooterDocumentRemote} from './new_tab_footer.mojom-webui.js';
export {browserProxyFactory as newTabFooterProxyFactory, NewTabFooterHandlerRemote} from './new_tab_footer.mojom-webui.js';
export {NtpComposeboxElement} from './ntp_composebox.js';
export {IndividualPromosElement} from './ntp_promo/individual_promos.js';
export type {PresetItem} from './preset_chip/preset_chip.js';
export {PresetChipElement} from './preset_chip/preset_chip.js';
export {ActionChipsRetrievalState} from './utils.js';
export {VoiceSearchOverlayElement} from './voice_search_overlay.js';
