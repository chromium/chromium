// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {OmniboxEverywhereProfileIconElement} from './profile_icon.js';

export function getHtml(this: OmniboxEverywhereProfileIconElement) {
  return html`<!--_html_template_start_-->
<button id="profileContainer"
    class="${this.profilePickerEnabled_ ? 'clickable' : ''}"
    aria-disabled="${!this.profilePickerEnabled_}"
    tabindex="${this.removeFromTabOrder ? -1 : 0}"
    aria-label="${this.getA11yLabel()}" title="${this.getProfileTooltip_()}"
    @click="${this.onProfileIconClick_}">
  ${
      this.isEnterpriseProfile_ ? html`
    <div id="enterpriseBadge" aria-hidden="true"
        title="${this.i18n('managedByYourOrganization')}">
      <cr-icon icon="cr:domain"></cr-icon>
    </div>
  ` :
                                  ''}
  <img id="profileIcon" src="${this.profileAvatarUrl_}"
      alt="${this.i18n('profileButtonLabel')}">
</button>
<cr-action-menu id="profileMenu">
  <div class="profile-card">
    ${
      this.isEnterpriseProfile_ ? html`
      <div class="profile-managed-banner">
        <cr-icon icon="cr:domain" aria-hidden="true"></cr-icon>
        <span>${this.i18n('profileManagedLabel')}</span>
      </div>
    ` :
                                  ''}
    <div class="profile-card-header">
      <img class="profile-card-avatar" src="${this.profileAvatarUrl_}" alt="">
      <div class="profile-card-info">
        <div class="profile-card-name">${this.profileName_}</div>
        ${
      this.profileEmail_ ? html`
          <div class="profile-card-email">${this.profileEmail_}</div>
        ` :
                           ''}
      </div>
    </div>
    ${
      this.otherProfiles_.length > 0 ? html`
      <div id="otherProfilesHeader" class="other-profiles-header">
        ${this.i18n('otherChromeProfilesLabel')}
      </div>
      <div class="other-profiles-list" role="group"
          aria-labelledby="otherProfilesHeader"
          @focusin="${this.onOtherProfilesFocusin_}">
        ${this.otherProfiles_.map((item, index) => html`
          <button class="dropdown-item other-profile-item"
              role="menuitem"
              data-index="${index}"
              title="${item.name}"
              @click="${this.onOtherProfileClick_}">
            <img class="other-profile-avatar" src="${item.avatarUrl}" alt="">
            <span class="other-profile-name">${item.name}</span>
          </button>
        `)}
      </div>
    ` :
                                       ''}
  </div>
</cr-action-menu>
<!--_html_template_end_-->`;
}
