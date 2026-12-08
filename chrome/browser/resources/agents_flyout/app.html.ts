// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {AgentsFlyoutAppElement} from './app.js';

export function getHtml(this: AgentsFlyoutAppElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<div id="header">
  <cr-button id="newConversation">$i18n{newConversation}</cr-button>
  <cr-button id="chatAboutTab">$i18n{chatAboutTab}</cr-button>
</div>
${this.agent_?.conversations.length ? html`
  <ul id="conversations">
    ${this.agent_.conversations.map(item => html`
      <li class="conversation">
        <span class="status ${this.getStatusClass_(item.status)}" role="img"
            aria-label="${this.getStatusLabel_(item.status)}">
        </span>
        <div class="text">
          <div class="title">${item.title}</div>
          <div class="subtitle">${item.subtitle}</div>
        </div>
        ${this.hasDate_(item.lastActivityTime) ? html`
          <div class="date">${this.formatDate_(item.lastActivityTime)}</div>
        ` : nothing}
      </li>
    `)}
  </ul>
` : nothing}
${this.agent_?.shortcuts.length ? html`
  <ul id="shortcuts">
    ${this.agent_.shortcuts.map(item => html`
      <li class="shortcut">${item.title}</li>
    `)}
  </ul>
` : nothing}
<!--_html_template_end_-->`;
  // clang-format on
}
