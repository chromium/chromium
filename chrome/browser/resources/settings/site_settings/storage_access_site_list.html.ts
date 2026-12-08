// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {StorageAccessSiteListElement} from './storage_access_site_list.js';

export function getHtml(this: StorageAccessSiteListElement) {
  return html`<!--_html_template_start_-->
<div class="cr-row first">
  <h2 class="cr-secondary-text">${this.categoryHeader}</h2>
</div>
<div class="list-frame" ?hidden="${this.hasExceptions_()}">
  <div class="list-item cr-secondary-text">$i18n{noSitesAdded}</div>
</div>
<div class="list-frame" ?hidden="${!this.shouldShowNoSearchResults_()}">
  <div class="list-item cr-secondary-text">$i18n{searchNoResults}</div>
</div>
<div class="list-frame vertical-list" id="listContainer"
    ?hidden="${!this.hasExceptions_()}">
  ${this.getFilteredExceptions_().map(item => html`
    <storage-access-site-list-entry .model="${item}">
    </storage-access-site-list-entry>
  `)}
</div>
<!--_html_template_end_-->`;
}
