// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, repeat} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskViewerAppElement} from './app.js';

export function getHtml(this: ActorTaskViewerAppElement) {
  return html`
<main>
  <h1>Actor Task Viewer (debug)</h1>
  ${this.loading_ ? html`
    <div id="loadingState" class="status-state" role="status">
      Loading tasks...
    </div>
  ` : ''}
  ${!this.loading_ && this.tasks_.length === 0 ? html`
    <div id="emptyState" class="status-state" role="status">
      No actor tasks.
    </div>
  ` : ''}
  ${!this.loading_ && this.tasks_.length > 0 ? html`
    <div id="taskList">
      ${repeat(this.tasks_, item => item.id, item => html`
        <article class="task-card">
          <div class="task-header">
            <h2 class="task-title">${item.title || 'Untitled task'}</h2>
            <div class="badges">
              <span class="badge lifecycle-badge">
                ${this.formatLifecycle_(item.lifecycle)}
              </span>
              <span class="badge surface-badge">
                ${this.formatSurfaceType_(item.surfaceType)}
              </span>
            </div>
          </div>
          <div class="task-meta">
            <div class="meta-row">
              <span class="meta-label">UI ID:</span>
              <span class="ui-id">${item.id}</span>
            </div>
            ${item.callerId ? html`
              <div class="meta-row">
                <span class="meta-label">Caller:</span>
                <span class="caller-id">${item.callerId}</span>
              </div>
            ` : ''}
            <div class="meta-row">
              <span class="meta-label">Started:</span>
              <span class="start-time">
                ${this.formatTime_(item.startTime)}
              </span>
            </div>
            ${item.phase ? html`
              <div class="meta-row">
                <span class="meta-label">Phase:</span>
                <span class="phase">${item.phase}</span>
              </div>
            ` : ''}
            ${item.outcomeCode ? html`
              <div class="meta-row">
                <span class="meta-label">Outcome:</span>
                <span class="outcome-code">${item.outcomeCode}</span>
              </div>
            ` : ''}
          </div>
          ${item.userRequest ? html`
            <div class="user-request">
              <span class="meta-label">
                User request (${
                    this.formatUserRequestKind_(item.userRequest.kind)})${
                    item.userRequest.message ? ':' : ''}
              </span>
              ${item.userRequest.message ? html`
                <span>${item.userRequest.message}</span>
              ` : ''}
            </div>
          ` : ''}
          ${item.worklog.length > 0 ? html`
            <div class="worklog-section">
              <div class="meta-label">Worklog</div>
              <ol class="worklog-list">
                ${item.worklog.map(entry => html`
                  <li class="worklog-entry">
                    <span class="worklog-time">
                      ${this.formatTime_(entry.time)}
                    </span>
                    <span>${entry.text}</span>
                  </li>
                `)}
              </ol>
            </div>
          ` : ''}
        </article>
      `)}
    </div>
  ` : ''}
</main>`;
}
