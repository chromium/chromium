// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PowerBookmarksContextMenuElement} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_context_menu.js';
import {html} from 'third_party/lit/v3_0/lit.rollup.js';

export function getHtml(this: PowerBookmarksContextMenuElement) {
  return html`<!--_html_template_start_-->
<cr-action-menu id="menu" auto-close-on-focusout
    @mousedown="${this.onMousedown_}">
  ${this.getMenuItemsForBookmarks_().map(item => html`
    ${!this.showDivider_(item) ? html`
      <button class="dropdown-item" data-id="${item.id}"
          @click="${this.onMenuItemClick_}" ?disabled="${!!item.disabled}">
        ${item.label}
      </button>
    ` : html`
      <hr>
    `}
  `)}
</cr-action-menu>
<!--_html_template_end_-->`;
}
