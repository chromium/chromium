// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import {TaskStatus} from '../launchpad_types.mojom-webui.js';

import type {TodoItemElement} from './todo_item.js';

export function getHtml(this: TodoItemElement) {
  return html`
<div class="todo-content">
  <div class="todo-main">
    ${this.model.status !== TaskStatus.kDismissed ? html`
      <cr-icon-button id="check-circle"
          class="no-overlap${
              this.model.status === TaskStatus.kCompleted ? ' completed' : ''}"
          ?disabled="${this.disable_state_mgmt || this.isUpdatingStatus_}"
          iron-icon="${this.getCheckCircleIcon_()}"
          title="${this.model.status === TaskStatus.kCompleted ?
              'Mark active' :
              'Mark completed'}"
          aria-label="${this.model.status === TaskStatus.kCompleted ?
              'Mark active' :
              'Mark completed'}"
          @click="${this.onCheckCircleClick_}">
      </cr-icon-button>
    ` : ''}
    <div class="todo-info">
      <div class="todo-title-row">
        <h3>${this.model.title}</h3>
        ${this.model.deadlineLabel ? html`
          <span class="deadline-chip" title="${this.model.deadlineLabel}">
            ${this.model.deadlineLabel}
          </span>
        ` : nothing}
      </div>
      <p class="description">${this.model.description}</p>
      ${this.references_.length > 0 ||
              (this.feedbackMode && this.model.score != null) ?
          html`
        <div class="todo-metadata">
          <div class="todo-metadata-row">
            ${this.references_.length > 0 ? html`
              <button type="button" class="references-toggle"
                  aria-expanded="${this.isReferencesExpanded_}"
                  aria-controls="referencesCollapse"
                  @click="${this.onReferencesToggleClick_}">
                <span>Sources (${this.references_.length})</span>
                <cr-icon class="references-toggle-icon"
                    icon="cr:keyboard-arrow-down">
                </cr-icon>
              </button>
            ` : ''}
            ${this.feedbackMode && this.model.score != null ? html`
              <span class="score-badge">
                Score: ${this.model.score.toFixed(2)}
              </span>
            ` : ''}
          </div>
          ${this.references_.length > 0 ? html`
            <cr-collapse id="referencesCollapse"
                ?opened="${this.isReferencesExpanded_}">
              <div class="references-section">
                <span class="references-label">From:</span>
                <div class="references-list">
                  ${this.references_.map(item => html`
                    <a class="reference-link" href="${item.url}" target="_blank"
                        title="${item.label}">
                      ${item.label}
                    </a>
                  `)}
                </div>
              </div>
            </cr-collapse>
          ` : ''}
        </div>
      ` : ''}
    </div>
  </div>
  <div class="todo-actions">
    ${this.browserTaskAction_ ? html`
      <cr-button class="tonal-button run-task-button" id="runTaskButton"
          title="${this.browserTaskAction_.label}"
          aria-label="${this.browserTaskAction_.label}"
          ?disabled="${this.disableRunTask || this.isRunningTask_}"
          @click="${this.onRunTaskButtonClick_}">
        <cr-icon icon="context-hub:cursor-spark"></cr-icon>
      </cr-button>
    ` : ''}
    ${this.openTabAction_ ? html`
      <cr-button class="tonal-button action-pill-button" id="openTabButton"
          title="${this.openTabAction_.label}" @click="${this.onOpenTabClick_}">
        <span class="action-pill-label">${this.openTabAction_.label}</span>
      </cr-button>
    ` : ''}
    ${this.feedbackMode ? html`
      <div class="thumb-group">
        <cr-icon-button class="no-overlap" id="thumbsUp"
            iron-icon="${this.getThumbsUpIcon_()}" title="Like"
            aria-pressed="${this.liked === true}"
            ?disabled="${this.isFeedbackDisabled_()}"
            @click="${this.onThumbsUpClick_}">
        </cr-icon-button>
        <cr-icon-button class="no-overlap" id="thumbsDown"
            iron-icon="${this.getThumbsDownIcon_()}" title="Dislike"
            aria-pressed="${this.liked === false}"
            ?disabled="${this.isFeedbackDisabled_()}"
            @click="${this.onThumbsDownClick_}">
        </cr-icon-button>
      </div>
    ` : ''}
    <cr-icon-button class="no-overlap" id="moreButton" iron-icon="cr:more-vert"
        title="More actions" aria-label="More actions" aria-haspopup="menu"
        ?disabled="${this.disable_state_mgmt || this.isUpdatingStatus_}"
        @click="${this.onMoreButtonClick_}">
    </cr-icon-button>
  </div>
</div>
<cr-action-menu id="menu">
  ${this.model.status === TaskStatus.kDismissed ? html`
    <button class="dropdown-item" id="menuMarkActiveButton"
        ?disabled="${this.disable_state_mgmt || this.isUpdatingStatus_}"
        @click="${this.onMenuMarkActiveButtonClick_}">
      Mark active
    </button>
  ` : html`
    <button class="dropdown-item" id="dismissButton"
        ?disabled="${this.disable_state_mgmt || this.isUpdatingStatus_}"
        @click="${this.onDismissButtonClick_}">
      Dismiss Todo
    </button>
  `}
</cr-action-menu>`;
}
