// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ProfileHeaderElement} from './profile_header.js';

export function getHtml(this: ProfileHeaderElement) {
  return html`<!--_html_template_start_-->
<div id="header">
  <picture id="background" aria-hidden="true">
    <source srcset="./images/profile_header_background_dark.svg"
        media="(prefers-color-scheme: dark)">
    <img alt="" src="./images/profile_header_background.svg">
  </picture>
  <img id="avatar" alt="" ?hidden="${!this.profileInfo_}"
      src="${this.getAvatarUrl_()}">
<if expr="not is_chromeos">
  <div id="editButtonContainer">
    <cr-icon-button id="editButton" class="icon-edit no-overlap"
        aria-label="$i18n{editPerson}" title="$i18n{editPerson}"
        @click="${this.onEditClick_}">
    </cr-icon-button>
  </div>
</if>
</div>

<div id="accountInfo">
  <h2 id="name" ?hidden="${!this.getName_()}">${this.getName_()}</h2>
  ${this.getEmail_() ? html`
    <div id="email">${this.getEmail_()}</div>
  ` : ''}
</div>
<!--_html_template_end_-->`;
}
