// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
/**
 * @fileoverview
 * 'settings-account-card' component is a card that shows the user's account
 * name and picture with optional controls.
 * It's a slimmed down copy of
 * chrome/browser/resources/settings/people_page/people_page.ts
 */
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import 'chrome://resources/cr_elements/icons.html.js';
import 'chrome://resources/cr_elements/policy/cr_policy_indicator.js';
import '../controls/settings_toggle_button.js';
// <if expr="not is_chromeos">
import '../people_page/sync_account_control.js';
// </if>
import '../icons.html.js';

// <if expr="is_chromeos">
import type {ProfileInfo} from '/shared/settings/people_page/profile_info_browser_proxy.js';
import {ProfileInfoBrowserProxyImpl} from '/shared/settings/people_page/profile_info_browser_proxy.js';
// </if>
import type {SyncBrowserProxy, SyncStatus} from '/shared/settings/people_page/sync_browser_proxy.js';
import {SignedInState, SyncBrowserProxyImpl} from '/shared/settings/people_page/sync_browser_proxy.js';
// clang-format off
// <if expr="not is_chromeos">
import type {StoredAccount} from '/shared/settings/people_page/sync_browser_proxy.js';
import {StatusAction} from '/shared/settings/people_page/sync_browser_proxy.js';
// </if>
// clang-format on
// <if expr="is_chromeos">
import {convertImageSequenceToPng} from 'chrome://resources/ash/common/cr_picture/png.js';
// </if>
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {getImage} from 'chrome://resources/js/icon.js';
// <if expr="is_chromeos">
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
// </if>
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';

import {getCss} from './account_card.css.js';
import {getHtml} from './account_card.html.js';

// clang-format off
// <if expr="is_chromeos">
import {AccountManagerBrowserProxyImpl} from '../people_page/account_manager_browser_proxy.js';
// </if>
// <if expr="not is_chromeos">
import {routes} from '../route.js';
import {Router} from '../router.js';
// </if>
// clang-format on

const SettingsAccountCardElementBase = WebUiListenerMixinLit(CrLitElement);

export class SettingsAccountCardElement extends SettingsAccountCardElementBase {
  static get is() {
    return 'settings-account-card';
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
      syncStatus: {type: Object},

      // <if expr="not is_chromeos">
      /**
       * Stored accounts to the system, supplied by SyncBrowserProxy.
       */
      storedAccounts: {type: Array},

      primaryAccountName_: {type: String},
      primaryAccountEmail_: {type: String},
      primaryAccountIconUrl_: {type: String},
      // </if>

      // <if expr="is_chromeos">
      /**
       * The currently selected profile icon URL. May be a data URL.
       */
      profileIconUrl_: {type: String},

      /**
       * The current profile name.
       */
      profileName_: {type: String},

      // </if>
    };
  }

  accessor syncStatus: SyncStatus|null = null;

  // <if expr="not is_chromeos">
  accessor storedAccounts: StoredAccount[]|null = null;
  protected accessor primaryAccountName_: string = '';
  private accessor primaryAccountEmail_: string = '';
  protected accessor primaryAccountIconUrl_: string = '';

  /**
   * This flag is used to conditionally show a set of new sign-in UIs to the
   * profiles that have been migrated to be consistent with the web
   * sign-ins.
   */
  private readonly signinAllowed_: boolean =
      loadTimeData.getBoolean('signinAllowed');
  // </if>

  // <if expr="is_chromeos">
  protected accessor profileIconUrl_: string = '';
  protected accessor profileName_: string = '';
  /**
   * Whether the profile row is clickable. The behavior depends on the
   * platform.
   */
  protected readonly isProfileActionable_: boolean =
      loadTimeData.getBoolean('isAccountManagerEnabled');
  // </if>

  private syncBrowserProxy_: SyncBrowserProxy =
      SyncBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    // <if expr="is_chromeos">
    if (loadTimeData.getBoolean('isAccountManagerEnabled')) {
      // If this is SplitSettings and we have the Google Account manager,
      // prefer the GAIA name and icon.
      this.addWebUiListener(
          'accounts-changed', this.updateAccounts_.bind(this));
      this.updateAccounts_();
    } else {
      ProfileInfoBrowserProxyImpl.getInstance().getProfileInfo().then(
          this.handleProfileInfo_.bind(this));
      this.addWebUiListener(
          'profile-info-changed', this.handleProfileInfo_.bind(this));
    }
    // </if>

    this.syncBrowserProxy_.getSyncStatus().then(
        this.handleSyncStatus_.bind(this));
    this.addWebUiListener(
        'sync-status-changed', this.handleSyncStatus_.bind(this));

    // <if expr="not is_chromeos">
    this.syncBrowserProxy_.getStoredAccounts().then(
        this.handleStoredAccounts_.bind(this));
    this.addWebUiListener(
        'stored-accounts-updated', this.handleStoredAccounts_.bind(this));
    // </if>
  }

  // <if expr="is_chromeos">
  /**
   * Handler for when the profile's icon and name is updated.
   */
  private handleProfileInfo_(info: ProfileInfo) {
    this.profileName_ = info.name;
    /**
     * Extract first frame from image by creating a single frame PNG using
     * url as input if base64 encoded and potentially animated.
     */
    if (info.iconUrl.startsWith('data:image/png;base64')) {
      this.profileIconUrl_ = convertImageSequenceToPng([info.iconUrl]);
      return;
    }

    this.profileIconUrl_ = info.iconUrl;
  }

  private async updateAccounts_() {
    const accounts =
        await AccountManagerBrowserProxyImpl.getInstance().getAccounts();
    // The user might not have any GAIA accounts (e.g. guest mode or Active
    // Directory). In these cases the profile row is hidden, so there's nothing
    // to do.
    const account = accounts[0];
    if (!account) {
      return;
    }
    this.profileName_ = account.fullName;
    this.profileIconUrl_ = account.pic;
  }

  protected onProfileClick_() {
    if (loadTimeData.getBoolean('isAccountManagerEnabled')) {
      // Post-SplitSettings. The browser C++ code loads OS settings in a window.
      OpenWindowProxyImpl.getInstance().openUrl(
          loadTimeData.getString('osSettingsAccountsPageUrl'));
    }
  }
  // </if>

  /**
   * Handler for when the sync state is pushed from the browser.
   */
  private handleSyncStatus_(syncStatus: SyncStatus) {
    this.syncStatus = syncStatus;
  }

  // <if expr="not is_chromeos">
  protected onAccountClick_() {
    Router.getInstance().navigateTo(routes.ACCOUNT);
  }

  protected shouldLinkToAccountSettingsPage_(): boolean {
    return !!this.syncStatus &&
        this.syncStatus.signedInState === SignedInState.SIGNED_IN;
  }

  protected shouldShowSyncAccountControl_(): boolean {
    if (!this.syncStatus) {
      return false;
    }
    return !!this.syncStatus.syncSystemEnabled && this.signinAllowed_ &&
        !this.shouldLinkToAccountSettingsPage_();
  }

  private handleStoredAccounts_(accounts: StoredAccount[]) {
    this.storedAccounts = accounts;

    // The user might not have any GAIA accounts (e.g. signed out). In this case
    // the link row to the account settings page does not exist, so there's
    // nothing to do.
    const account = accounts[0];
    if (!account) {
      return;
    }
    this.primaryAccountName_ = account.fullName!;
    this.primaryAccountEmail_ = account.email;
    this.primaryAccountIconUrl_ = account.avatarImage!;
  }

  protected getAccountRowSubtitle_(): string {
    // TODO(b/470338958): Surface `StatusAction.UNLOCK_PASSKEYS` here
    // (mirroring `people_page.ts`) and check parity with other error actions.
    if (!!this.syncStatus && !!this.syncStatus.statusText &&
        this.syncStatus.statusAction === StatusAction.ENTER_PASSPHRASE) {
      return loadTimeData.substituteString(
          this.syncStatus.statusText, this.primaryAccountEmail_);
    }

    return this.primaryAccountEmail_;
  }
  // </if>

  /**
   * @return A CSS image-set for multiple scale factors.
   */
  protected getIconImageSet_(iconUrl?: string): string {
    if (!iconUrl) {
      return '';
    }
    return getImage(iconUrl);
  }

  // <if expr="is_chromeos">
  protected isSyncing_() {
    return !!this.syncStatus &&
        this.syncStatus.signedInState === SignedInState.SYNCING;
  }
  // </if>
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-account-card': SettingsAccountCardElement;
  }
}

customElements.define(
    SettingsAccountCardElement.is, SettingsAccountCardElement);
