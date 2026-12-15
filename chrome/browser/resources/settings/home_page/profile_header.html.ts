// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ProfileHeaderElement} from './profile_header.js';

export function getHtml(this: ProfileHeaderElement) {
  return html`<!--_html_template_start_-->
<div id="header">
  <img id="avatar" alt="" ?hidden="${!this.profileInfo_}"
      src="${this.getAvatarUrl_()}">
</div>

<div id="accountInfo">
  <h2 id="name" ?hidden="${!this.getName_()}">${this.getName_()}</h2>
</div>
<!--_html_template_end_-->`;
}
