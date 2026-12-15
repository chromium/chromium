// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ProfileInfo, ProfileInfoBrowserProxy} from '/shared/settings/people_page/profile_info_browser_proxy.js';
import {ProfileInfoBrowserProxyImpl} from '/shared/settings/people_page/profile_info_browser_proxy.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {CrLitElement, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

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

    this.profileInfoBrowserProxy_.getProfileInfo().then(
        this.handleProfileInfo_.bind(this));
    this.addWebUiListener(
        'profile-info-changed', this.handleProfileInfo_.bind(this));
  }

  private handleProfileInfo_(info: ProfileInfo) {
    this.profileInfo_ = info;
  }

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
