// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ChromeShortcutsWidgetElement} from './chrome_shortcuts_widget.js';

export function getHtml(this: ChromeShortcutsWidgetElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<ntp-module-header id="moduleHeader"
    header-text="${this.i18n('modulesChromeShortcutsTitle')}"
    .menuItems="${this.getMenuItems_()}"
    more-actions-text="${this.i18nRecursive(
        '', 'modulesMoreActions', 'modulesChromeShortcutsTitle')}"
    @disable-button-click="${this.onDisableButtonClick_}">
</ntp-module-header>
<div id="shortcutsGrid">
  ${this.shortcuts.map((item, index) => html`
    <button class="shortcut-tile" type="button"
        data-index="${index}"
        aria-label="${this.getTileAriaLabel_(item)}"
        @click="${this.onShortcutClick_}">
      <div class="tile-header">
        <span class="icon-badge" aria-hidden="true">
          <cr-icon class="badge-shape" icon="chrome_shortcuts:badge-shape">
          </cr-icon>
          <cr-icon class="tile-icon"
              icon="${this.getShortcutIcon_(item.type)}">
          </cr-icon>
        </span>
        ${this.hasItemCount_(item) ? html`
          <span class="tile-count" aria-hidden="true">${item.itemCount}</span>
        ` : ''}
      </div>
      <span class="tile-label" aria-hidden="true">${item.title}</span>
    </button>
  `)}
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
