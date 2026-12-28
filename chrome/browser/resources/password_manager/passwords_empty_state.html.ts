// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {PasswordsEmptyStateElement} from './passwords_empty_state.js';

export function getHtml(this: PasswordsEmptyStateElement) {
  return html`<!--_html_template_start_-->
<svg id="illustration" viewBox="0 0 204 112" fill="none" aria-hidden="true">
  <use href="${this.getIllustrationHref_()}"></use>
</svg>
<h2 id="title">$i18n{emptyStateTitle}</h2>
<div id="subtitle" class="cr-secondary-text">$i18n{emptyStateSubtitle}</div>
<ul id="valueProps">
  <li class="value-prop">
    <cr-icon icon="passwords-icon:encrypted" aria-hidden="true"></cr-icon>
    <span>$i18n{emptyStateManageValueProp}</span>
  </li>
  <li class="value-prop">
    <cr-icon icon="cr:devices" aria-hidden="true"></cr-icon>
    <span>$i18n{emptyStateSyncValueProp}</span>
  </li>
</ul>
<div id="actions">
  <cr-button id="addPasswordButton" class="tonal-button"
      @click="${this.onAddPasswordClick_}">
    $i18n{emptyStateAddPasswordButton}
  </cr-button>
  <cr-button id="importPasswordsButton" class="tonal-button"
      @click="${this.onImportPasswordsClick_}">
    $i18n{emptyStateImportPasswordsButton}
  </cr-button>
</div>
<!--_html_template_end_-->`;
}
