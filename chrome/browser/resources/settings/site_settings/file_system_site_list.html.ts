// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {FileSystemSiteListElement} from './file_system_site_list.js';

export function getHtml(this: FileSystemSiteListElement) {
  return html`<!--_html_template_start_-->
<div class="cr-row first">
  <h2 class="cr-secondary-text">
    $i18n{siteSettingsFileSystemSiteListHeader}
  </h2>
</div>
<div class="list-frame" ?hidden="${this.hasAllowedGrants_()}">
  <div class="list-item cr-secondary-text">$i18n{noSitesAdded}</div>
</div>
${this.allowedGrants_.map(item => html`
  <file-system-site-entry .grantsPerOrigin="${item}"
      @revoke-grants="${this.onRevokeGrants_}">
  </file-system-site-entry>
`)}
<!--_html_template_end_-->`;
}
