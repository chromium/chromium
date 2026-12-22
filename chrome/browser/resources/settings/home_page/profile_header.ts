// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
// <if expr="not is_chromeos">
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';

// </if>

import type {ProfileInfo, ProfileInfoBrowserProxy} from '/shared/settings/people_page/profile_info_browser_proxy.js';
import {ProfileInfoBrowserProxyImpl} from '/shared/settings/people_page/profile_info_browser_proxy.js';
import type {SyncBrowserProxy, SyncStatus} from '/shared/settings/people_page/sync_browser_proxy.js';
import {SignedInState, SyncBrowserProxyImpl} from '/shared/settings/people_page/sync_browser_proxy.js';
// <if expr="is_chromeos">
import {convertImageSequenceToPng} from 'chrome://resources/ash/common/cr_picture/png.js';
// </if>
// <if expr="not is_chromeos">
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
// </if>
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {CrLitElement, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
// <if expr="is_chromeos">
import type {Account} from '../people_page/account_manager_browser_proxy.js';
import {AccountManagerBrowserProxyImpl} from '../people_page/account_manager_browser_proxy.js';
// </if>
// <if expr="not is_chromeos">
import {routes} from '../route.js';
import {Router} from '../router.js';

// </if>

import {getCss} from './profile_header.css.js';
import {getHtml} from './profile_header.html.js';
// clang-format on

export interface ProfileHeaderElement {
  $: {
    avatar: HTMLImageElement,
    // <if expr="not is_chromeos">
    editButton: CrIconButtonElement,
    editButtonContainer: HTMLElement,
    // </if>
    name: HTMLElement,
  };
}

const ProfileHeaderElementBase = WebUiListenerMixinLit(CrLitElement);

export class ProfileHeaderElement extends ProfileHeaderElementBase {
  static get is() {
    return 'profile-header';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      profileInfo_: {type: Object},
      syncStatus_: {type: Object},
      // <if expr="is_chromeos">
      chromeOsAccountEmail_: {type: String},
      // </if>
    };
  }

  protected accessor profileInfo_: ProfileInfo|null = null;
  private accessor syncStatus_: SyncStatus|null = null;
  // <if expr="is_chromeos">
  private accessor chromeOsAccountEmail_: string = '';
  // </if>

  private profileInfoBrowserProxy_: ProfileInfoBrowserProxy =
      ProfileInfoBrowserProxyImpl.getInstance();
  private syncBrowserProxy_: SyncBrowserProxy =
      SyncBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    this.syncBrowserProxy_.getSyncStatus().then(
        this.handleSyncStatus_.bind(this));
    this.addWebUiListener(
        'sync-status-changed', this.handleSyncStatus_.bind(this));

    // <if expr="is_chromeos">
    if (loadTimeData.getBoolean('isAccountManagerEnabled')) {
      // If this is SplitSettings and we have the Google Account manager,
      // prefer the GAIA name, email, and icon.
      this.addWebUiListener(
          'accounts-changed', this.updateAccounts_.bind(this));
      this.updateAccounts_();
      return;
    }
    // </if>

    this.profileInfoBrowserProxy_.getProfileInfo().then(
        this.handleProfileInfo_.bind(this));
    this.addWebUiListener(
        'profile-info-changed', this.handleProfileInfo_.bind(this));
  }

  private handleProfileInfo_(info: ProfileInfo) {
    // <if expr="is_chromeos">
    // Extract first frame from image by creating a single frame PNG using
    // url as input if base64 encoded and potentially animated.
    if (info.iconUrl.startsWith('data:image/png;base64')) {
      this.profileInfo_ = {
        name: info.name,
        iconUrl: convertImageSequenceToPng([info.iconUrl]),
      };
      return;
    }
    // </if>

    this.profileInfo_ = info;
  }

  // <if expr="is_chromeos">
  private async updateAccounts_() {
    const accounts: Account[] =
        await AccountManagerBrowserProxyImpl.getInstance().getAccounts();
    const account = accounts[0];
    if (!account) {
      return;
    }
    this.profileInfo_ = {
      name: account.fullName,
      iconUrl: account.pic,
    };
    this.chromeOsAccountEmail_ = account.email;
  }
  // </if>

  private handleSyncStatus_(syncStatus: SyncStatus) {
    this.syncStatus_ = syncStatus;
  }

  // <if expr="not is_chromeos">
  protected onEditClick_() {
    if (loadTimeData.getBoolean('replaceManageProfileWithDialog')) {
      this.profileInfoBrowserProxy_.openEditProfile();
      return;
    }
    Router.getInstance().navigateTo(routes.MANAGE_PROFILE);
  }
  // </if>

  protected getAvatarUrl_(): string|typeof nothing {
    if (!this.profileInfo_) {
      return nothing;
    }
    return this.profileInfo_.iconUrl ||
        'chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE';
  }

  protected getName_(): string {
    return this.profileInfo_?.name || '';
  }

  private isSignedIn_(): boolean {
    if (this.syncStatus_?.signedInState === undefined) {
      return false;
    }

    switch (this.syncStatus_.signedInState) {
      case SignedInState.SIGNED_IN_PAUSED:
      case SignedInState.SIGNED_IN:
      case SignedInState.SYNCING:
        return true;
      case SignedInState.WEB_ONLY_SIGNED_IN:
      case SignedInState.SIGNED_OUT:
        return false;
      default:
        assertNotReachedCase(this.syncStatus_.signedInState);
    }
  }

  protected getEmail_(): string {
    if (!this.isSignedIn_()) {
      return '';
    }
    // <if expr="is_chromeos">
    if (this.chromeOsAccountEmail_) {
      return this.chromeOsAccountEmail_;
    }
    // </if>
    return this.syncStatus_?.signedInUsername || '';
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'profile-header': ProfileHeaderElement;
  }
}

customElements.define(ProfileHeaderElement.is, ProfileHeaderElement);
