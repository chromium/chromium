// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {FileSystemSiteDetailsElement} from './file_system_site_details.js';

export function getHtml(this: FileSystemSiteDetailsElement) {
  return html`<!--_html_template_start_-->
<settings-subpage .pageTitle="${this.pageTitle_}"
    route-path="${this.routePath}">
  <div class="grants-list-header"
      ?hidden="${!this.grantsPerOrigin_.editGrants.length}">
    $i18n{siteSettingsFileSystemSiteListEditHeader}
  </div>
  ${this.grantsPerOrigin_.editGrants.map(item => html`
    <file-system-site-entry-item .grant="${item}"
        @revoke-grant="${this.onRevokeGrant_}">
    </file-system-site-entry-item>
  `)}
  <div class="grants-list-header view-grants"
      ?hidden="${!this.grantsPerOrigin_.viewGrants.length}">
    $i18n{siteSettingsFileSystemSiteListViewHeader}
  </div>
  ${this.grantsPerOrigin_.viewGrants.map(item => html`
    <file-system-site-entry-item .grant="${item}"
        @revoke-grant="${this.onRevokeGrant_}">
    </file-system-site-entry-item>
  `)}
</settings-subpage>
<!--_html_template_end_-->`;
}
