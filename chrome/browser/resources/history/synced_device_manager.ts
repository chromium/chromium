// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/synced_device_card.js';
import 'ui/webui/resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import 'ui/webui/resources/cr_elements/cr_lazy_render/cr_lazy_render_lit.js';
import '/strings.m.js';

import {BrowserProxyImpl} from 'chrome/browser/resources/history/browser_proxy.js';
import {SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram} from 'chrome/browser/resources/history/constants.js';
import {eventToClickModifiers} from 'chrome/browser/resources/history/mouse_event_util.js';
import type {HistorySyncedDeviceCardElement} from 'chrome/browser/resources/history/synced_device_card.js';
import {getCss} from 'chrome/browser/resources/history/synced_device_manager.css.js';
import {getHtml} from 'chrome/browser/resources/history/synced_device_manager.html.js';
import type {PropertyValues} from 'third_party/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {ForeignSession, ForeignSessionTab, ForeignSessionWindow} from 'ui/webui/resources/cr_components/history/foreign_sessions.mojom-webui.js';
import {browserProxyFactory as foreignSessionBrowserProxyFactory} from 'ui/webui/resources/cr_components/history/foreign_sessions.mojom-webui.js';
import type {HistoryIdentityState} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
import {AccessPoint, browserProxyFactory, HistorySignInState, SyncState} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
// clang-format off
// <if expr="not is_chromeos">
import type {AccountInfo} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
// </if>
// clang-format on
import type {CrActionMenuElement} from 'ui/webui/resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrLazyRenderLitElement} from 'ui/webui/resources/cr_elements/cr_lazy_render/cr_lazy_render_lit.js';
import {assert} from 'ui/webui/resources/js/assert.js';
import {FocusGrid} from 'ui/webui/resources/js/focus_grid.js';
import type {FocusRow} from 'ui/webui/resources/js/focus_row.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

interface ForeignDeviceInternal {
  device: string;
  lastUpdateTime: string;
  opened: boolean;
  timestamp: number;
  windows: ForeignSessionWindow[];
  tag: string;
}

declare global {
  interface HTMLElementEventMap {
    'synced-device-card-open-menu':
        CustomEvent<{tag: string, target: HTMLElement}>;
  }
}

export interface HistorySyncedDeviceManagerElement {
  $: {
    menu: CrLazyRenderLitElement<CrActionMenuElement>,
    noSyncedTabs: HTMLElement,
  };
}

export class HistorySyncedDeviceManagerElement extends CrLitElement {
  static get is() {
    return 'history-synced-device-manager';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      sessionList: {type: Array},
      searchTerm: {type: String},
      /**
       * An array of synced devices with synced tab data.
       */
      syncedDevices_: {type: Array},
      historyIdentityState_: {type: Object},
      guestSession_: {type: Boolean},
      signInAllowed_: {type: Boolean},
      fetchingSyncedTabs_: {type: Boolean},
      hasSeenForeignData_: {type: Boolean},
      /**
       * The session ID referring to the currently active action menu.
       */
      actionMenuModel_: {type: String},

      // <if expr="not is_chromeos">
      accountInfo_: {type: Object},
      // </if>
    };
  }

  private focusGrid_: FocusGrid|null = null;
  private focusGridUpdateTimeout_: number|null = null;
  protected accessor syncedDevices_: ForeignDeviceInternal[] = [];
  private accessor hasSeenForeignData_: boolean = false;
  // <if expr="is_android">
  protected accessor fetchingSyncedTabs_: boolean = false;
  // </if>
  // <if expr="not is_android">
  private accessor fetchingSyncedTabs_: boolean = false;
  // </if>
  private accessor actionMenuModel_: string|null = null;
  private accessor guestSession_: boolean =
      loadTimeData.getBoolean('isGuestSession');
  private accessor signInAllowed_: boolean =
      loadTimeData.getBoolean('isSignInAllowed');
  protected readonly enableDeviceTabVisibilitySettings_: boolean =
      loadTimeData.getBoolean('enableDeviceTabVisibilitySettings');
  // <if expr="not is_android">
  private readonly historyPageRefreshEnabled_: boolean =
      loadTimeData.getBoolean('isHistoryPageRefreshEnabled');
  // </if>
  private signinPausedImpressionRecorded_: boolean = false;
  private onIdentityStateChangedListenerId_: number|null = null;
  // <if expr="not is_chromeos">
  protected accessor accountInfo_: AccountInfo|null = null;
  private onAccountInfoDataReceivedListenerId_: number|null = null;
  // </if>

  private accessor historyIdentityState_: HistoryIdentityState = {
    signIn: HistorySignInState.kSignedOut,
    tabsSync: SyncState.kTurnedOff,
    historySync: SyncState.kTurnedOff,
  };
  accessor searchTerm: string = '';
  accessor sessionList: ForeignSession[]|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.focusGrid_ = new FocusGrid();

    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.INITIALIZED,
        SyncedTabsHistogram.LIMIT);

    browserProxyFactory.getInstance().handler.getInitialIdentityState().then(
        ({identityState}) => {
          this.historyIdentityState_ = identityState;
        });

    this.onIdentityStateChangedListenerId_ =
        browserProxyFactory.getInstance()
            .callbackRouter.onIdentityStateChanged.addListener(
                (identityState: HistoryIdentityState) =>
                    this.historyIdentityState_ = identityState);

    // <if expr="not is_chromeos">
    this.onAccountInfoDataReceivedListenerId_ =
        browserProxyFactory.getInstance()
            .callbackRouter.sendAccountInfo.addListener(
                this.handleAccountInfoChanged_.bind(this));

    browserProxyFactory.getInstance().handler.requestAccountInfo().then(
        ({accountInfo}) => this.handleAccountInfoChanged_(accountInfo));
    // </if>
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.focusGrid_!.destroy();

    if (this.onIdentityStateChangedListenerId_ !== null) {
      browserProxyFactory.getInstance().callbackRouter.removeListener(
          this.onIdentityStateChangedListenerId_);
      this.onIdentityStateChangedListenerId_ = null;
    }

    // <if expr="not is_chromeos">
    if (this.onAccountInfoDataReceivedListenerId_ !== null) {
      browserProxyFactory.getInstance().callbackRouter.removeListener(
          this.onAccountInfoDataReceivedListenerId_);
      this.onAccountInfoDataReceivedListenerId_ = null;
    }
    // </if>
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedProperties.has('sessionList')) {
      this.updateSyncedDevices_();
    }
    if (changedProperties.has('searchTerm')) {
      this.searchTermChanged_();
    }
    if (changedPrivateProperties.has('historyIdentityState_')) {
      this.onIdentityStateChanged_(
          (changedPrivateProperties.get('historyIdentityState_') || null) as
              HistoryIdentityState |
          null);
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.addEventListener('synced-device-card-open-menu', this.onOpenMenu_);
    this.addEventListener('update-focus-grid', this.updateFocusGrid_);
  }

  configureSignInForTest(data: {
    signInAllowed: boolean,
    guestSession: boolean,
  }) {
    this.signInAllowed_ = data.signInAllowed;
    this.guestSession_ = data.guestSession;
  }

  private createInternalDevice_(session: ForeignSession):
      ForeignDeviceInternal {
    const windows: ForeignSessionWindow[] = [];
    for (let i = 0; i < session.windows.length; i++) {
      const win = session.windows[i]!;
      const windowId = win.sessionId;
      const newTabs = win.tabs;
      if (newTabs.length === 0) {
        continue;
      }

      newTabs.forEach(function(tab) {
        tab.windowId = windowId;
      });

      if (!this.searchTerm) {
        windows.push(win);
      } else {
        const searchText = this.searchTerm.toLowerCase();
        const windowTabs: ForeignSessionTab[] = [];
        for (let j = 0; j < newTabs.length; j++) {
          const tab = newTabs[j]!;
          if (tab.title.toLowerCase().indexOf(searchText) !== -1) {
            windowTabs.push(tab);
          }
        }
        if (windowTabs.length > 0) {
          windows.push({
            timestamp: win.timestamp,
            sessionId: windowId,
            tabs: windowTabs,
          });
        }
      }
    }
    let lastUpdateTime = '– ' + session.modifiedTime;
    // <if expr="not is_android">
    if (this.historyPageRefreshEnabled_) {
      lastUpdateTime = session.modifiedTime;
    }
    // </if>
    return {
      device: session.name,
      lastUpdateTime,
      opened: true,
      timestamp: session.timestamp,
      windows: windows,
      tag: session.tag,
    };
  }

  // <if expr="not is_chromeos">
  protected onTurnOnHistorySyncClick_() {
    browserProxyFactory.getInstance().handler.turnOnHistorySync(
        AccessPoint.kRecentTabs);
  }

  private handleAccountInfoChanged_(accountInfo: AccountInfo) {
    this.accountInfo_ = accountInfo;
  }
  // </if>

  private onOpenMenu_(e: CustomEvent<{tag: string, target: HTMLElement}>) {
    this.actionMenuModel_ = e.detail.tag;
    this.$.menu.get().showAt(e.detail.target);
    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.SHOW_SESSION_MENU,
        SyncedTabsHistogram.LIMIT);
  }

  protected onOpenAllClick_() {
    const menu = this.$.menu.getIfExists();
    assert(menu);
    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.OPEN_ALL,
        SyncedTabsHistogram.LIMIT);
    assert(this.actionMenuModel_);
    foreignSessionBrowserProxyFactory.getInstance()
        .handler.openForeignSessionAllTabs(this.actionMenuModel_);
    this.actionMenuModel_ = null;
    menu.close();
  }

  private updateFocusGrid_() {
    if (!this.focusGrid_) {
      return;
    }

    this.focusGrid_.destroy();

    if (this.focusGridUpdateTimeout_) {
      clearTimeout(this.focusGridUpdateTimeout_);
    }
    this.focusGridUpdateTimeout_ = setTimeout(() => {
      const cards =
          this.shadowRoot.querySelectorAll('history-synced-device-card');
      Array.from(cards)
          .reduce(
              (prev: FocusRow[], cur: HistorySyncedDeviceCardElement) =>
                  prev.concat(cur.createFocusRows()),
              [])
          .forEach((row) => {
            this.focusGrid_!.addRow(row);
          });
      this.focusGrid_!.ensureRowActive(1);
      this.focusGridUpdateTimeout_ = null;
    });
  }

  protected onDeleteSessionClick_() {
    const menu = this.$.menu.getIfExists();
    assert(menu);
    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.HIDE_FOR_NOW,
        SyncedTabsHistogram.LIMIT);
    assert(this.actionMenuModel_);
    foreignSessionBrowserProxyFactory.getInstance()
        .handler.deleteForeignSession(this.actionMenuModel_);
    this.actionMenuModel_ = null;
    menu.close();
  }

  protected onManageVisibilityClick_(e: MouseEvent) {
    const menu = this.$.menu.getIfExists();
    assert(menu);
    this.actionMenuModel_ = null;
    menu.close();
    browserProxyFactory.getInstance().handler.navigateToUrl(
        loadTimeData.getString('deviceTabVisibilitySettingsUrl'), true,
        eventToClickModifiers(e));
  }

  clearSyncedDevicesForTest() {
    this.clearDisplayedSyncedDevices_();
  }

  private clearDisplayedSyncedDevices_() {
    this.syncedDevices_ = [];
  }

  // <if expr="not is_chromeos">
  protected isSignInState_(state: HistorySignInState): boolean {
    return this.historyIdentityState_.signIn === state;
  }

  protected shouldShowHistorySyncOptIn_(): boolean {
    return !this.guestSession_ && this.signInAllowed_ &&
        !this.isTabsSyncDisabled_() &&
        !(this.isSignInState_(HistorySignInState.kSignedIn) &&
          this.isTabsSyncTurnedOn_());
  }

  protected isTabsSyncTurnedOn_(): boolean {
    return this.historyIdentityState_.tabsSync === SyncState.kTurnedOn;
  }
  // </if>
  // <if expr="is_chromeos">
  private isSignInState_(state: HistorySignInState): boolean {
    return this.historyIdentityState_.signIn === state;
  }

  private isTabsSyncTurnedOn_(): boolean {
    return this.historyIdentityState_.tabsSync === SyncState.kTurnedOn;
  }
  // </if>

  private isTabsSyncDisabled_(): boolean {
    return this.historyIdentityState_.tabsSync === SyncState.kDisabled;
  }

  /**
   * Decide whether or not should display no synced tabs message.
   */
  protected showNoSyncedMessage_(): boolean {
    if (this.guestSession_ || this.isTabsSyncDisabled_()) {
      return true;
    }

    return this.isSignInState_(HistorySignInState.kSignedIn) &&
        this.isTabsSyncTurnedOn_() && this.syncedDevices_.length === 0;
  }

  /**
   * Decide what message should be displayed when user is logged in and there
   * are no synced tabs.
   */
  protected noSyncedTabsMessage_(): string {
    let stringName = this.fetchingSyncedTabs_ ? 'loading' : 'noSyncedResults';
    if (this.searchTerm !== '') {
      stringName = 'noSearchResults';
    }
    return loadTimeData.getString(stringName);
  }

  /**
   * Replaces the currently displayed synced tabs with |sessionList|. It is
   * common for only a single session within the list to have changed, We try to
   * avoid doing extra work in this case. The logic could be more intelligent
   * about updating individual tabs rather than replacing whole sessions, but
   * this approach seems to have acceptable performance.
   */
  private updateSyncedDevices_() {
    // If the session list is null, the fetching is not done yet (otherwise it
    // would be an empty array)
    if (this.sessionList === null) {
      return;
    }

    this.fetchingSyncedTabs_ = false;

    if (this.sessionList.length > 0 && !this.hasSeenForeignData_) {
      this.hasSeenForeignData_ = true;
      BrowserProxyImpl.getInstance().recordHistogram(
          SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.HAS_FOREIGN_DATA,
          SyncedTabsHistogram.LIMIT);
    }

    const devices: ForeignDeviceInternal[] = [];
    this.sessionList.forEach((session) => {
      const device = this.createInternalDevice_(session);
      if (device.windows.length !== 0) {
        devices.push(device);
      }
    });

    this.syncedDevices_ = devices;
  }

  /**
   * Get called when user's sign in state changes, this will affect UI of synced
   * tabs page. Sign in promo gets displayed when user is signed out, and
   * different messages are shown when there are no synced tabs.
   */
  private onIdentityStateChanged_(previous: HistoryIdentityState|null) {
    this.maybeRecordSigninPendingOffered_();

    if (previous === null) {
      return;
    }

    this.fire('history-view-changed');

    // User signed out, syncing without tabs, or disabled sync in general =>
    // clear synced device list.
    if (this.isSignInState_(HistorySignInState.kSignedOut) ||
        this.isTabsSyncDisabled_()) {
      this.clearDisplayedSyncedDevices_();
      this.sessionList = null;
      return;
    }
    // If the session list is null, the fetching is not done yet. Set
    // fetchingSyncedTabs_ to true to show the loading message when querying.
    if (this.sessionList === null) {
      this.fetchingSyncedTabs_ = true;
    }
    this.updateSyncedDevices_();
  }

  private maybeRecordSigninPendingOffered_() {
    // Reset the flag if the state changes away from SIGNED_IN_PAUSED.
    if (!this.isSignInState_(HistorySignInState.kSignInPending)) {
      this.signinPausedImpressionRecorded_ = false;
      return;
    }

    // Don't record twice.
    if (this.signinPausedImpressionRecorded_) {
      return;
    }

    browserProxyFactory.getInstance().handler.recordSigninPendingOffered(
        AccessPoint.kRecentTabs);
    this.signinPausedImpressionRecorded_ = true;
  }

  private searchTermChanged_() {
    this.clearDisplayedSyncedDevices_();
    this.updateSyncedDevices_();
  }

  protected onCardOpenedChanged_(e: CustomEvent<{value: boolean}>) {
    const currentTarget = e.currentTarget as HTMLElement;
    const index = Number(currentTarget.dataset['index']);
    const device = this.syncedDevices_[index]!;
    device.opened = e.detail.value;
    this.requestUpdate();
  }
}

// Exported to be used in the autogenerated Lit template file
export type SyncedDeviceManagerElement = HistorySyncedDeviceManagerElement;

declare global {
  interface HTMLElementTagNameMap {
    'history-synced-device-manager': HistorySyncedDeviceManagerElement;
  }
}

customElements.define(
    HistorySyncedDeviceManagerElement.is, HistorySyncedDeviceManagerElement);
