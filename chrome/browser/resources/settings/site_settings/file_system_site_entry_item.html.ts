// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {FileSystemSiteEntryItemElement} from './file_system_site_entry_item.js';

export function getHtml(this: FileSystemSiteEntryItemElement) {
  return html`<!--_html_template_start_-->
<div class="list-item file-system">
  <div id="fileTypeIcon" class="cr-icon ${this.getClassForListItem_()}"></div>
  <div class="site-representation middle text-elide">
    <span class="display-name url-directionality text-elide">
      ${this.grant.displayName}
    </span>
  </div>
  <cr-icon-button id="removeGrant" class="icon-delete-gray"
      @click="${this.onRemoveGrantClick_}"
      aria-label="$i18n{siteSettingsFileSystemSiteListRemoveGrantLabel}">
  </cr-icon-button>
</div>
<!--_html_template_end_-->`;
}
