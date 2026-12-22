// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskCardElement} from './task_card.js';

export function getHtml(this: ActorTaskCardElement) {
  return html`
<article class="task-card">
  <h3 class="task-title">
    <cr-icon class="card-icon" icon="tasks-viewer:task" aria-hidden="true">
    </cr-icon>
    <button id="openButton" type="button" @click="${this.onOpenButtonClick_}">
      ${this.view_.title}
    </button>
  </h3>
  <p class="card-meta-line">
    ${this.view_.callerId ? html`
      <span class="caller-id">${this.view_.callerId}</span>
      <span class="meta-sep" aria-hidden="true">&middot;</span>
    ` : ''}
    <span class="status-inline" data-tone="${this.view_.statusTone}">
      ${this.view_.statusTone === 'attention' ? html`
        <cr-icon class="status-icon" icon="tasks-viewer:hourglass"
            aria-hidden="true">
        </cr-icon>
      ` : html`
        <span class="status-dot" aria-hidden="true"></span>
      `}
      <span class="lifecycle-badge">${this.view_.lifecycleLabel}</span>
    </span>
    ${this.view_.summary ? html`
      <span class="meta-sep" aria-hidden="true">&middot;</span>
      <span class="card-summary">${this.view_.summary}</span>
    ` : ''}
  </p>
  <div class="card-debug-row">
    <span class="card-debug-meta">
      <span class="surface-badge">Surface: ${this.view_.surfaceLabel}</span>
      <span class="meta-sep" aria-hidden="true">&middot;</span>
      <span class="ui-id">#${this.view_.taskId}</span>
    </span>
    ${this.view_.showOpenTab ? html`
      <cr-button id="openTabButton" @click="${this.onOpenTabButtonClick_}">
        Open in tab
      </cr-button>
    ` : ''}
  </div>
</article>`;
}
