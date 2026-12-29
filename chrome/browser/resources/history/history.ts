// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/app.js';

export {HistoryAppElement} from 'chrome/browser/resources/history/app.js';
export type {BrowserProxy} from 'chrome/browser/resources/history/browser_proxy.js';
export {BrowserProxyImpl} from 'chrome/browser/resources/history/browser_proxy.js';
export {HistoryPageViewHistogram, SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram, VisitContextMenuAction} from 'chrome/browser/resources/history/constants.js';
// <if expr="not is_chromeos and not is_android">
export {HistoryCrossDeviceSigninPromoElement} from 'chrome/browser/resources/history/history_cross_device_signin_promo.js';
export {HistoryCrossDeviceSigninPromoBrowserProxy} from 'chrome/browser/resources/history/history_cross_device_signin_promo_browser_proxy.js';
// </if>
export {HistoryFilterChipsElement} from 'chrome/browser/resources/history/history_filter_chips.js';
export {HistoryItemElement} from 'chrome/browser/resources/history/history_item.js';
export type {ActionMenuModel} from 'chrome/browser/resources/history/history_list.js';
export {HistoryListElement} from 'chrome/browser/resources/history/history_list.js';
export {HistoryToolbarElement} from 'chrome/browser/resources/history/history_toolbar.js';
export type {ChangeQueryEvent} from 'chrome/browser/resources/history/query_manager.js';
export {HistorySearchedLabelElement} from 'chrome/browser/resources/history/searched_label.js';
export {HistorySideBarElement} from 'chrome/browser/resources/history/side_bar.js';
export {HistorySyncedDeviceCardElement} from 'chrome/browser/resources/history/synced_device_card.js';
export {HistorySyncedDeviceManagerElement} from 'chrome/browser/resources/history/synced_device_manager.js';
// This is used to ensure that the same proxy factory is used in tests.
export {browserProxyFactory as userEducationProxyFactory} from 'components/user_education/webui/user_education.mojom-webui.js';
export type {ForeignSession, ForeignSessionTab, ForeignSessionWindow} from 'ui/webui/resources/cr_components/history/foreign_sessions.mojom-webui.js';
export {browserProxyFactory as foreignSessionBrowserProxyFactory} from 'ui/webui/resources/cr_components/history/foreign_sessions.mojom-webui.js';
export type {CriticalAction, HistoryEntry, HistoryIdentityState, QueryResult} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
export {AccessPoint, browserProxyFactory, CriticalActionType, HistorySignInState, OpenConversationResult, OpenConversationSource, PageHandlerRemote as HistoryPageHandlerRemote, SyncState, TimePeriodOptionId} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
export {browserProxyFactory as historyClustersBrowserProxyFactory, ClusterAction, PageCallbackRouter, PageHandlerRemote, RelatedSearchAction, VisitAction, VisitType} from 'ui/webui/resources/cr_components/history_clusters/history_clusters.mojom-webui.js';
export type {MetricsProxy} from 'ui/webui/resources/cr_components/history_clusters/metrics_proxy.js';
export {MetricsProxyImpl} from 'ui/webui/resources/cr_components/history_clusters/metrics_proxy.js';
export type {CrA11yAnnouncerMessagesSentEvent} from 'ui/webui/resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
export {CrActionMenuElement} from 'ui/webui/resources/cr_elements/cr_action_menu/cr_action_menu.js';
export {CrButtonElement} from 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
export {CrCheckboxElement} from 'ui/webui/resources/cr_elements/cr_checkbox/cr_checkbox.js';
export {CrChipElement} from 'ui/webui/resources/cr_elements/cr_chip/cr_chip.js';
export {CrDialogElement} from 'ui/webui/resources/cr_elements/cr_dialog/cr_dialog.js';
export {CrRouter} from 'ui/webui/resources/js/cr_router.js';
export {getTrustedHTML} from 'ui/webui/resources/js/static_types.js';
