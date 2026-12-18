// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import {ConversationStatus} from './agents_flyout.mojom-webui.js';
import type {AgentsFlyoutAppElement} from './app.js';

export function getHtml(this: AgentsFlyoutAppElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
${this.conversations_.length ? html`
  <ul id="conversations">
    <!-- TODO(erikchen): Support keyboard navigation. -->
    ${this.conversations_.map(({conversation: item}, index) => html`
      <li class="conversation" data-index="${index}"
          @click="${this.onConversationClick_}">
        ${item.status === ConversationStatus.kOngoing ? html`
          <div class="spinner status ongoing" aria-hidden="true"></div>
        ` : html`
          <cr-icon class="status ${this.getStatusClass_(item.status)}"
              icon="${this.getStatusIcon_(item.status)}" aria-hidden="true">
          </cr-icon>
        `}
        <div class="text">
          <div class="title">${item.title}</div>
          <div class="label">${this.getStatusLabel_(item.status)}</div>
        </div>
      </li>
    `)}
  </ul>
` : nothing}
${this.shouldShowEmptyState_() ? html`
  <div id="emptyState">
    <div class="empty-icon-container" aria-hidden="true">
      <cr-icon class="empty-icon" icon="cr:check-circle"></cr-icon>
    </div>
    <div class="empty-title">$i18n{emptyTitle}</div>
    <div class="empty-subtitle">$i18n{emptySubtitle}</div>
  </div>
` : nothing}
<!--_html_template_end_-->`;
  // clang-format on
}
