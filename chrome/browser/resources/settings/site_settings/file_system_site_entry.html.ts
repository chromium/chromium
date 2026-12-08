// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {FileSystemSiteEntryElement} from './file_system_site_entry.js';

export function getHtml(this: FileSystemSiteEntryElement) {
  return html`<!--_html_template_start_-->
<div class="list-frame">
  <div class="origin-row">
    <site-favicon .url="${this.grantsPerOrigin.origin}"></site-favicon>
    <div class="origin">${this.grantsPerOrigin.origin}</div>
    <cr-icon-button id="fileSystemSiteDetails" class="subpage-arrow"
        aria-label="${this.grantsPerOrigin.origin}"
        aria-roledescription="$i18n{subpageArrowRoleDescription}"
        @click="${this.onNavigateToDetailsPageClick_}">
    </cr-icon-button>
    <div class="separator"></div>
    <cr-icon-button class="icon-delete-gray" id="removeGrants"
        aria-label="$i18n{siteSettingsFileSystemSiteListRemoveGrants}"
        @click="${this.onRemoveGrantsClick_}">
    </cr-icon-button>
  </div>
</div>
<!--_html_template_end_-->`;
}
