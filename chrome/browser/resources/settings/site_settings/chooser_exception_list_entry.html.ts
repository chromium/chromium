// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ChooserExceptionListEntryElement} from './chooser_exception_list_entry.js';

export function getHtml(this: ChooserExceptionListEntryElement) {
  return html`<!--_html_template_start_-->
<div class="cr-row first">
  <h2 class="flex">${this.exception.displayName}</h2>
</div>

<div class="list-frame menu-content" id="listContainer" role="list"
    focusgroup="listbox block">
  ${this.exception.sites.map(item => html`
    <site-list-entry .model="${item}"
        .chooserType="${this.exception.chooserType}"
        .chooserObject="${this.exception.object}" read-only-list>
    </site-list-entry>
  `)}
</div>
<!--_html_template_end_-->`;
}
