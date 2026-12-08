// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'privacy-guide-history-sync-fragment' is the fragment in a privacy guide
 * card that contains the history sync setting and its description.
 */

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import '../../controls/settings_toggle_button.js';
import '../../icons.html.js';

import type {SyncBrowserProxy, SyncPrefs, SyncStatus} from '/shared/settings/people_page/sync_browser_proxy.js';
import {SignedInState, SyncBrowserProxyImpl, syncPrefsIndividualDataTypes} from '/shared/settings/people_page/sync_browser_proxy.js';
import {PrefService} from '/shared/settings/prefs2/pref_service.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsToggleButtonElement} from '../../controls/settings_toggle_button.js';
import type {MetricsBrowserProxy} from '../../metrics_browser_proxy.js';
import {MetricsBrowserProxyImpl, PrivacyGuideSettingsStates, PrivacyGuideStepsEligibleAndReached} from '../../metrics_browser_proxy.js';
import {routes} from '../../route.js';
import type {Route} from '../../router.js';
import {RouteObserverMixinLit, Router} from '../../router.js';

import {PrivacyGuideStep} from './constants.js';
import {getCss as getPrivacyGuideFragmentSharedCss} from './privacy_guide_fragment_shared_lit.css.js';
import {getHtml} from './privacy_guide_history_sync_fragment.html.js';

export interface PrivacyGuideHistorySyncFragmentElement {
  $: {
    historyToggle: SettingsToggleButtonElement,
  };
}

const HISTORY_SYNC_VIRTUAL_PREF_KEY =
    'synthetic.settings.privacy_guide.history_sync';

const PrivacyGuideHistorySyncFragmentElementBase =
    RouteObserverMixinLit(WebUiListenerMixinLit(I18nMixinLit(CrLitElement)));

export class PrivacyGuideHistorySyncFragmentElement extends
    PrivacyGuideHistorySyncFragmentElementBase {
  static get is() {
    return 'privacy-guide-history-sync-fragment';
  }

  static override get styles() {
    return [
      getPrivacyGuideFragmentSharedCss(),
    ];
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      syncStatus_: {type: Object},
    };
  }

  private syncBrowserProxy_: SyncBrowserProxy =
      SyncBrowserProxyImpl.getInstance();
  private syncPrefs_: SyncPrefs|null = null;
  /*
   * |null| indicates that the value is currently unknown and that it will be
   * set with the next sync prefs update.
   */
  private syncAllCache_: boolean|null = null;
  private metricsBrowserProxy_: MetricsBrowserProxy =
      MetricsBrowserProxyImpl.getInstance();
  private startStateHistorySyncOn_: boolean = false;
  /*
   * This is needed as the nature of SyncPrefs means there is a chance they are
   * not actually initialized before view-enter-start, so the pref value is read
   * when the page fires its on-load update/initialization of SyncPrefs.
   */
  private firstSyncPrefUpdate_: boolean = true;

  private accessor syncStatus_: SyncStatus|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.addEventListener('view-enter-start', this.onViewEnterStart_);
    this.addEventListener('view-exit-finish', this.onViewExitFinish_);

    this.addWebUiListener(
        'sync-status-changed',
        (syncStatus: SyncStatus) => this.onSyncStatusChanged_(syncStatus));
    Promise
        .all([
          this.syncBrowserProxy_.getSyncStatus(),
          PrefService.getInstance().whenInitialized(),
        ])
        .then(([syncStatus]) => this.onSyncStatusChanged_(syncStatus));
    this.addWebUiListener(
        'sync-prefs-changed',
        (syncPrefs: SyncPrefs) => this.onSyncPrefsChange_(syncPrefs));
    this.syncBrowserProxy_.sendSyncPrefsChanged();
  }

  override focus() {
    // The fragment element is focused when it becomes visible. Move the focus
    // to the fragment header, so that the newly shown content of the fragment
    // is downwards from the focus position. This allows users of screen readers
    // to continue navigating the screen reader position downwards through the
    // newly visible content.
    this.shadowRoot.querySelector<HTMLElement>('[focus-element]')!.focus();
  }

  private onViewEnterStart_() {
    this.metricsBrowserProxy_
        .recordPrivacyGuideStepsEligibleAndReachedHistogram(
            PrivacyGuideStepsEligibleAndReached.HISTORY_SYNC_REACHED);
  }

  private onViewExitFinish_() {
    assert(this.syncPrefs_);
    const endStateHistorySyncOn = this.syncPrefs_.typedUrlsSynced;
    let state: PrivacyGuideSettingsStates|null = null;
    if (this.startStateHistorySyncOn_) {
      state = endStateHistorySyncOn ?
          PrivacyGuideSettingsStates.HISTORY_SYNC_ON_TO_ON :
          PrivacyGuideSettingsStates.HISTORY_SYNC_ON_TO_OFF;
    } else {
      state = endStateHistorySyncOn ?
          PrivacyGuideSettingsStates.HISTORY_SYNC_OFF_TO_ON :
          PrivacyGuideSettingsStates.HISTORY_SYNC_OFF_TO_OFF;
    }
    this.metricsBrowserProxy_.recordPrivacyGuideSettingsStatesHistogram(state);

    this.firstSyncPrefUpdate_ = true;
  }

  override currentRouteChanged(newRoute: Route) {
    if (newRoute === routes.PRIVACY_GUIDE &&
        Router.getInstance().getQueryParameters().get('step') ===
            PrivacyGuideStep.HISTORY_SYNC) {
      // Sync all should not be re-enabled via the history sync card if there
      // was a navigation since caching sync all.
      this.syncAllCache_ = null;
    }
  }

  private onSyncStatusChanged_(syncStatus: SyncStatus) {
    this.syncStatus_ = syncStatus;
    this.updateHistorySyncVirtualPrefValue_();
  }

  private onSyncPrefsChange_(syncPrefs: SyncPrefs) {
    this.syncPrefs_ = syncPrefs;
    if (this.syncAllCache_ === null) {
      this.syncAllCache_ = this.syncPrefs_.syncAllDataTypes;
    }
    if (this.firstSyncPrefUpdate_) {
      this.startStateHistorySyncOn_ = this.syncPrefs_.typedUrlsSynced;
      this.firstSyncPrefUpdate_ = false;
    }
    this.updateHistorySyncVirtualPrefValue_();
  }

  private updateHistorySyncVirtualPrefValue_() {
    if (!this.syncPrefs_) {
      return;
    }
    let val: boolean;
    if (!this.syncStatus_ ||
        this.syncStatus_.signedInState === SignedInState.SIGNED_IN) {
      val = this.syncPrefs_.typedUrlsSynced || this.syncPrefs_.tabsSynced ||
          this.syncPrefs_.savedTabGroupsSynced;
    } else {
      val = this.syncPrefs_.syncAllDataTypes || this.syncPrefs_.typedUrlsSynced;
    }
    PrefService.getInstance().setPrefValue(HISTORY_SYNC_VIRTUAL_PREF_KEY, val);
  }

  protected onToggleChange_() {
    assert(this.syncPrefs_);
    const checked = this.$.historyToggle.checked;
    if (!this.syncStatus_ ||
        this.syncStatus_.signedInState === SignedInState.SIGNED_IN) {
      this.syncPrefs_.tabsSynced = checked;
      this.syncPrefs_.savedTabGroupsSynced = checked;
    }
    this.syncPrefs_.typedUrlsSynced = checked;
    this.syncPrefs_.syncAllDataTypes = this.shouldSyncAllBeOn_();
    this.syncBrowserProxy_.setSyncDatatypes(this.syncPrefs_);
    if (this.syncPrefs_.typedUrlsSynced) {
      this.metricsBrowserProxy_.recordAction(
          'Settings.PrivacyGuide.ChangeHistorySyncOn');
    } else {
      this.metricsBrowserProxy_.recordAction(
          'Settings.PrivacyGuide.ChangeHistorySyncOff');
    }
  }

  /**
   * If sync all was on when the user reached the history sync card, then
   * disabling and re-enabling history sync while on the card should also
   * re-enable sync all in case all other sync datatypes are also still on.
   */
  private shouldSyncAllBeOn_(): boolean {
    if (!this.syncAllCache_) {
      return false;
    }
    assert(this.syncPrefs_);
    for (const datatype of syncPrefsIndividualDataTypes) {
      if (this.syncPrefs_[datatype as keyof SyncPrefs]) {
        continue;
      }
      if (datatype === 'wifiConfigurationsSynced' &&
          !this.syncPrefs_.wifiConfigurationsRegistered) {
        // Non-CrOS: |wifiConfigurationsRegistered| is false.
        // CrOS: If |wifiConfigurationsRegistered| is false then
        // |wifiConfigurationsSynced| is not shown in the advanced sync
        // controls UI. Hence it being false doesn't prevent re-enabling
        // sync all.
        continue;
      }
      return false;
    }
    return true;
  }

  /**
   * The header for the history sync card. It changes depending on whether the
   * user is signed in.
   */
  protected getHistorySyncCardHeader_(): string {
    if (this.syncStatus_ &&
        this.syncStatus_.signedInState === SignedInState.SIGNED_IN) {
      return this.i18n('privacyGuideHistoryAndTabsSyncCardHeader');
    }
    return this.i18n('privacyGuideHistorySyncCardHeader');
  }

  /**
   * The label for the history sync toggle. It changes depending on whether the
   * user is signed in.
   */
  protected getHistorySyncToggleLabel_(): string {
    if (this.syncStatus_ &&
        this.syncStatus_.signedInState === SignedInState.SIGNED_IN) {
      return this.i18n('privacyGuideHistoryAndTabsSyncSettingLabel');
    }
    return this.i18n('privacyGuideHistorySyncSettingLabel');
  }

  /**
   * The first line of the feature description. It changes depending on whether
   * the user is signed in.
   */
  protected getHistorySyncFeatureDescription1_(): string {
    if (this.syncStatus_ &&
        this.syncStatus_.signedInState === SignedInState.SIGNED_IN) {
      return this.i18n('privacyGuideHistoryAndTabsSyncFeatureDescription1');
    }
    return this.i18n('privacyGuideHistorySyncFeatureDescription1');
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'privacy-guide-history-sync-fragment':
        PrivacyGuideHistorySyncFragmentElement;
  }
}

customElements.define(
    PrivacyGuideHistorySyncFragmentElement.is,
    PrivacyGuideHistorySyncFragmentElement);
