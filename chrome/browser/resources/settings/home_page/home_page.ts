// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import 'chrome://resources/cr_elements/icons.html.js';
// <if expr="not is_chromeos">
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
// </if>
import '../icons.html.js';
import '../settings_page/settings_section.js';
import './profile_header.js';
import './quick_action_chip.js';

import type {SyncBrowserProxy, SyncStatus} from '/shared/settings/people_page/sync_browser_proxy.js';
import {SignedInState, SyncBrowserProxyImpl} from '/shared/settings/people_page/sync_browser_proxy.js';
// <if expr="not is_chromeos">
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
// </if>
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert, assertNotReached} from 'chrome://resources/js/assert.js';
// <if expr="not is_chromeos">
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
// </if>
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

// clang-format off
// <if expr="not is_chromeos">
import type {DefaultBrowserBrowserProxy, DefaultBrowserInfo} from '../default_browser_page/default_browser_browser_proxy.js';
import {DefaultBrowserBrowserProxyImpl} from '../default_browser_page/default_browser_browser_proxy.js';
import {loadTimeData} from '../i18n_setup.js';
// </if>
// clang-format on
import type {FocusConfig} from '../focus_config.js';
import {routes} from '../route.js';
// <if expr="not is_chromeos">
import type {Route} from '../router.js';
// </if>
import {Router} from '../router.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './home_page.css.js';
import {getHtml} from './home_page.html.js';

// <if expr="not is_chromeos">
export interface SettingsHomePageElement {
  $: {
    importDataDialogTrigger: CrButtonElement,
    toast: CrToastElement,
  };
}
// </if>

const SettingsHomePageElementBase =
    SettingsViewMixinLit(WebUiListenerMixinLit(CrLitElement));

export class SettingsHomePageElement extends SettingsHomePageElementBase {
  static get is() {
    return 'settings-home-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * The current sync status, supplied by SyncBrowserProxy.
       */
      syncStatus_: {type: Object},

      // <if expr="not is_chromeos">
      canPin_: {type: Boolean},
      isDefault_: {type: Boolean},
      isSecondaryInstall_: {type: Boolean},
      isUnknownError_: {type: Boolean},
      maySetDefaultBrowser_: {type: Boolean},
      showImportDataDialog_: {type: Boolean},
      // </if>
    };
  }

  private accessor syncStatus_: SyncStatus|null = null;
  // <if expr="not is_chromeos">
  private accessor canPin_: boolean = false;
  protected accessor isDefault_: boolean = false;
  protected accessor isSecondaryInstall_: boolean = false;
  protected accessor isUnknownError_: boolean = false;
  protected accessor maySetDefaultBrowser_: boolean = false;
  protected accessor showImportDataDialog_: boolean = false;

  private defaultBrowserProxy_: DefaultBrowserBrowserProxy =
      DefaultBrowserBrowserProxyImpl.getInstance();
  private defaultBrowserStatePromise_: Promise<void>|null = null;
  protected readonly showWhatsNewChip_: boolean =
      loadTimeData.getBoolean('showWhatsNewChip');
  // </if>

  private syncBrowserProxy_: SyncBrowserProxy =
      SyncBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    this.syncBrowserProxy_.getSyncStatus().then(
        this.handleSyncStatus_.bind(this));
    this.addWebUiListener(
        'sync-status-changed', this.handleSyncStatus_.bind(this));

    // <if expr="not is_chromeos">
    this.addWebUiListener('sync-settings-saved', () => {
      this.$.toast.show();
    });

    this.addWebUiListener(
        'browser-default-state-changed',
        this.updateDefaultBrowserState_.bind(this));
    // </if>
  }

  // <if expr="not is_chromeos">
  override currentRouteChanged(newRoute: Route, oldRoute?: Route) {
    super.currentRouteChanged(newRoute, oldRoute);

    this.showImportDataDialog_ =
        Router.getInstance().getCurrentRoute() === routes.IMPORT_DATA;

    if (newRoute === routes.BASIC || newRoute === routes.IMPORT_DATA) {
      this.ensureDefaultBrowserState();
    }
  }

  async ensureDefaultBrowserState(): Promise<void> {
    if (!this.defaultBrowserStatePromise_) {
      this.defaultBrowserStatePromise_ =
          this.defaultBrowserProxy_.requestDefaultBrowserState().then(
              defaultBrowserState => {
                this.updateDefaultBrowserState_(defaultBrowserState);
              });
    }
    await this.defaultBrowserStatePromise_;
    await this.updateComplete;
  }

  private updateDefaultBrowserState_(defaultBrowserState: DefaultBrowserInfo) {
    this.canPin_ = defaultBrowserState.canPin;
    this.isDefault_ = false;
    this.isSecondaryInstall_ = false;
    this.isUnknownError_ = false;
    this.maySetDefaultBrowser_ = false;

    if (defaultBrowserState.isDefault) {
      this.isDefault_ = true;
    } else if (!defaultBrowserState.canBeDefault) {
      this.isSecondaryInstall_ = true;
    } else if (
        !defaultBrowserState.isDisabledByPolicy &&
        !defaultBrowserState.isUnknownError) {
      this.maySetDefaultBrowser_ = true;
    } else {
      this.isUnknownError_ = true;
    }
  }

  protected getMakeDefaultLabel_(): string {
    return loadTimeData.getString(
        this.canPin_ ? 'defaultBrowserMakeDefaultAndPin' :
                       'defaultBrowserMakeDefault');
  }

  protected onSetDefaultBrowserClick_() {
    this.defaultBrowserProxy_.setAsDefaultBrowser(this.canPin_);
  }
  // </if>

  /**
   * Handler for when the sync state is pushed from the browser.
   */
  private handleSyncStatus_(syncStatus: SyncStatus) {
    this.syncStatus_ = syncStatus;
  }

  protected onSyncClick_() {
    // Users can go to sync subpage regardless of sync status.
    Router.getInstance().navigateTo(routes.SYNC);
  }

  protected onAccountClick_() {
    Router.getInstance().navigateTo(routes.ACCOUNT);
  }

  protected onGoogleServicesClick_() {
    Router.getInstance().navigateTo(routes.GOOGLE_SERVICES);
  }

  // <if expr="not is_chromeos">
  protected onImportDataClick_() {
    Router.getInstance().navigateTo(routes.IMPORT_DATA);
  }

  protected onImportDataDialogClose_() {
    Router.getInstance().navigateToPreviousRoute();
    focusWithoutInk(this.$.importDataDialogTrigger);
  }
  // </if>

  protected isSyncing_(): boolean {
    return !!this.syncStatus_ &&
        this.syncStatus_.signedInState === SignedInState.SYNCING;
  }

  protected shouldLinkToAccountSettingsPage_(): boolean {
    return !!this.syncStatus_ &&
        this.syncStatus_.signedInState === SignedInState.SIGNED_IN;
  }

  protected getSyncAndNonPersonalizedServicesSubtext_(): string {
    // <if expr="is_chromeos">
    if (this.syncStatus_ && this.syncStatus_.hasError &&
        this.syncStatus_.statusText) {
      return this.syncStatus_.statusText;
    }
    // </if>
    return '';
  }

  // SettingsViewMixin implementation.
  override getFocusConfig() {
    const map: FocusConfig = new Map([
      [routes.SYNC.path, '#sync-setup'],
      [routes.ACCOUNT.path, '#account-subpage-row'],
      [routes.GOOGLE_SERVICES.path, '#google-services'],
    ]);
    // <if expr="not is_chromeos">
    if (routes.MANAGE_PROFILE) {
      map.set(routes.MANAGE_PROFILE.path, () => {
        const profileHeader = this.shadowRoot.querySelector('profile-header');
        assert(profileHeader);
        focusWithoutInk(profileHeader.$.editButton);
      });
    }
    // </if>
    return map;
  }

  // SettingsViewMixin implementation.
  override getAssociatedControlFor(childViewId: string): HTMLElement {
    let triggerId: string;
    switch (childViewId) {
      case 'sync':
      case 'syncControls':
        triggerId = 'sync-setup';
        break;
      case 'account':
      case 'deviceTabVisibility':
        triggerId = 'account-subpage-row';
        break;
      case 'googleServices':
        triggerId = 'google-services';
        break;
      // <if expr="not is_chromeos">
      case 'manageProfile': {
        const profileHeader = this.shadowRoot.querySelector('profile-header');
        assert(profileHeader);
        return profileHeader.$.editButtonContainer;
      }
      // </if>
      default:
        assertNotReached();
    }

    const control = this.shadowRoot.querySelector<HTMLElement>(`#${triggerId}`);
    assert(
        control,
        `Failed to find associated control for child '${childViewId}'`);
    return control;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-home-page': SettingsHomePageElement;
  }
}

customElements.define(SettingsHomePageElement.is, SettingsHomePageElement);
