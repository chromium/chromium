// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {OpenWindowsWidgetElement} from './open_windows_widget.js';

export function getHtml(this: OpenWindowsWidgetElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<ntp-module-header id="moduleHeader"
    header-text="${this.i18n('widgetsOpenWindowsTitle')}"
    .menuItems="${this.getMenuItems_()}"
    more-actions-text="${this.i18nRecursive(
        '', 'modulesMoreActions', 'widgetsOpenWindowsTitle')}"
    @disable-button-click="${this.onDisableButtonClick_}">
</ntp-module-header>
<div id="windowsGrid"
    style="--grid-cols: ${this.gridLayout_.cols};
        --grid-rows: ${this.gridLayout_.rows};">
  ${this.windows.slice(0, this.gridLayout_.windowTileCount).map(item => html`
    <button class="window-card" type="button"
        data-session-id="${item.sessionId}" ?current="${item.isCurrent}"
        @click="${this.onWindowCardClick_}">
      <span class="window-title">${item.title}</span>
      <span class="window-subtitle">${item.subtitle}</span>
    </button>
  `)}
  ${this.gridLayout_.newWindowTileColSpan > 0 ? html`
    <button id="newWindowTile" class="new-window-tile" type="button"
        style="grid-column: span ${this.gridLayout_.newWindowTileColSpan}"
        @click="${this.onOpenWindowClick_}">
      ${this.i18n('widgetsOpenWindowsOpenNewWindow')}
    </button>
  ` : nothing}
  ${this.gridLayout_.moreWindowCount > 0 ? html`
    <div id="moreWindowsTile" class="more-windows-tile">
      ${this.i18n(
          'widgetsOpenWindowsMoreWindows', this.gridLayout_.moreWindowCount)}
    </div>
  ` : nothing}
</div>
<div id="footer">
  <button id="openWindowButton" type="button"
      @click="${this.onOpenWindowClick_}">
    ${this.i18n('widgetsOpenWindowsOpenNewWindow')}
  </button>
  <span id="summary" ?hidden="${!this.summary_}">${this.summary_}</span>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
