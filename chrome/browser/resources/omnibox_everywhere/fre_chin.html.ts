// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {FreChinElement} from './fre_chin.js';
import {onSettingsLinkClick, renderShortcutSetupControls} from './fre_shortcut_shared.js';

export function getHtml(this: FreChinElement) {
  return html`
<div class="chin-container">
  <div class="left-section">
    <div class="keyboard-icon" aria-hidden="true"></div>

    ${this.isSetupMode_() ? html`
      ${renderShortcutSetupControls(this)}
    ` : html`
      <div class="text-container">
        <div class="hotkey-container">
          <div class="keys-container">
            ${this.hotkeyTokens.map(item => html`
              <span class="key-badge">${item}</span>
            `)}
          </div>
        </div>

        <span class="to-search-label" @click="${onSettingsLinkClick}">
          ${this.i18n('loomniboxFreReminderToSearch')}
          <span class="change-shortcut-label"
              .innerHTML="${this.getChangeShortcutLabelHtml_()}">
          </span>
        </span>
      </div>
    `}
  </div>

  <button class="close-button"
      aria-label="${this.i18n('loomniboxFreCloseButtonAria')}"
      @click="${this.onCloseClick_}">
    <cr-icon icon="cr:close" aria-hidden="true"></cr-icon>
  </button>
</div>`;
}
