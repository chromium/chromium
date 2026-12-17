// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ProfileInfo, ProfileInfoBrowserProxy} from '/shared/settings/people_page/profile_info_browser_proxy.js';
import {ProfileInfoBrowserProxyImpl} from '/shared/settings/people_page/profile_info_browser_proxy.js';
// <if expr="is_chromeos">
import {convertImageSequenceToPng} from 'chrome://resources/ash/common/cr_picture/png.js';
// </if>
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {CrLitElement, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

// <if expr="is_chromeos">
import {loadTimeData} from '../i18n_setup.js';
import type {Account} from '../people_page/account_manager_browser_proxy.js';
import {AccountManagerBrowserProxyImpl} from '../people_page/account_manager_browser_proxy.js';
// </if>

import {getCss} from './profile_header.css.js';
import {getHtml} from './profile_header.html.js';

export interface ProfileHeaderElement {
  $: {
    avatar: HTMLImageElement,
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
    };
  }

  protected accessor profileInfo_: ProfileInfo|null = null;

  private profileInfoBrowserProxy_: ProfileInfoBrowserProxy =
      ProfileInfoBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    // <if expr="is_chromeos">
    if (loadTimeData.getBoolean('isAccountManagerEnabled')) {
      // If this is SplitSettings and we have the Google Account manager,
      // prefer the GAIA name and icon.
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
}

declare global {
  interface HTMLElementTagNameMap {
    'profile-header': ProfileHeaderElement;
  }
}

customElements.define(ProfileHeaderElement.is, ProfileHeaderElement);
