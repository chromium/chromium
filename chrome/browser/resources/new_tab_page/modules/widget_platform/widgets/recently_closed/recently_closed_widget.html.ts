// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {RecentlyClosedWidgetElement} from './recently_closed_widget.js';

export function getHtml(this: RecentlyClosedWidgetElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<ntp-module-header id="moduleHeader"
    header-text="${this.i18n('widgetsRecentlyClosedTitle')}"
    .menuItems="${this.getMenuItems_()}"
    more-actions-text="${this.i18nRecursive(
        '', 'modulesMoreActions', 'widgetsRecentlyClosedTitle')}"
    @disable-button-click="${this.onDisableButtonClick_}">
</ntp-module-header>
${this.entries.length === 0 ? html`
  <div id="zeroState">
    <div id="zeroStateIconContainer" aria-hidden="true">
      <cr-icon id="zeroStateIconBackground" icon="modules:cookie"></cr-icon>
      <cr-icon id="zeroStateIcon" icon="cr:history"></cr-icon>
    </div>
    <p id="zeroStateHeading">
      ${this.i18n('widgetsRecentlyClosedZeroStateHeading')}
    </p>
    <p id="zeroStateDescription">
      ${this.i18n('widgetsRecentlyClosedZeroStateDescription')}
    </p>
  </div>
` : html`
  <div id="entries">
    ${this.entries.map(item => html`
      <div class="entry" title="${item.title}">
        <div class="entry-mark" aria-hidden="true">
          <cr-icon class="entry-mark-background" icon="modules:cookie">
          </cr-icon>
          ${this.isTabEntry_(item) ? html`
            <div class="entry-favicon-wrapper">
              <div class="entry-favicon"
                  .style="${this.getFaviconStyle_(item)}">
              </div>
            </div>
          ` : html`
            <cr-icon class="entry-icon" icon="modules:select-window"></cr-icon>
          `}
        </div>
        <span class="entry-title">${item.title}</span>
        <span class="entry-time">${item.timeSinceClosedText}</span>
      </div>
    `)}
  </div>
`}
<div id="footer">
  <a id="openHistoryLink" href="chrome://history"
      @click="${this.onOpenHistoryLinkClick_}">
    ${this.i18n('widgetsRecentlyClosedOpenHistory')}
  </a>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
