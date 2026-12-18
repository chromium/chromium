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
    <cr-icon-button id="check-circle"
        class="no-overlap${
      this.model.status === TaskStatus.kCompleted ? ' completed' : ''}"
        ?disabled="${this.isStateMgmtDisabled_()}"
        iron-icon="${this.getCheckCircleIcon_()}"
        title="${
      this.model.status === TaskStatus.kCompleted ? 'Mark active' :
                                                    'Mark completed'}"
        aria-label="${
      this.model.status === TaskStatus.kCompleted ? 'Mark active' :
                                                    'Mark completed'}"
        @mouseenter="${this.onCheckCircleMouseenter_}"
        @mouseleave="${this.onCheckCircleMouseleave_}"
        @click="${this.onCheckCircleClick_}">
    </cr-icon-button>
    <div class="todo-info">
      <div class="todo-title-row">
        <h3
            class="${
      this.model.status === TaskStatus.kCompleted ? 'completed-title' : ''}">
          ${this.model.title}
        </h3>
        ${
      this.showDeadlineChip_() ? html`
          <span class="deadline-chip" title="${this.model.deadlineLabel}">
            ${this.model.deadlineLabel}
          </span>
        ` :
                                 nothing}
      </div>
      <p class="description">${this.model.description}</p>
      ${
      this.feedbackMode && this.model.score != null ? html`
        <div class="todo-metadata">
          <div class="todo-metadata-row">
            <span class="score-badge">
              Score: ${this.model.score.toFixed(2)}
            </span>
          </div>
        </div>
      ` :
                                                      ''}
    </div>
  </div>
  <div class="todo-actions">
    ${
      this.isHistoryItem_() ? html`
      <cr-icon-button class="no-overlap" id="undoButton"
          iron-icon="context-hub:undo" title="Mark active"
          aria-label="Mark active" ?disabled="${this.isStateMgmtDisabled_()}"
          @click="${this.onUndoButtonClick_}">
      </cr-icon-button>
    ` :
                              html`
      ${
                                  this.browserTaskAction_ ? html`
        <cr-button class="tonal-button run-task-button" id="runTaskButton"
            title="${this.browserTaskAction_.label}"
            aria-label="${this.browserTaskAction_.label}"
            ?disabled="${this.disableRunTask || this.isRunningTask_}"
            @click="${this.onRunTaskButtonClick_}">
          <cr-icon icon="context-hub:cursor-spark"></cr-icon>
        </cr-button>
      ` :
                                                            ''}
      ${
                                  this.openTabAction_ ? html`
        <cr-button class="tonal-button action-pill-button" id="openTabButton"
            title="${this.openTabAction_.label}"
            @click="${this.onOpenTabClick_}">
          <span class="action-pill-label">${this.openTabAction_.label}</span>
        </cr-button>
      ` :
                                                        ''}
    `}
    ${
      this.feedbackMode ? html`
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
    ` :
                          ''}
    <cr-icon-button class="no-overlap" id="moreButton" iron-icon="cr:more-vert"
        title="More actions" aria-label="More actions" aria-haspopup="menu"
        @click="${this.onMoreButtonClick_}">
    </cr-icon-button>
  </div>
</div>
<cr-action-menu id="menu">
  ${
      this.isHistoryItem_() ? html`
    <button class="dropdown-item" id="menuMarkActiveButton"
        ?disabled="${this.isStateMgmtDisabled_()}"
        @click="${this.onMenuMarkActiveButtonClick_}">
      <cr-icon class="menu-item-icon" icon="context-hub:undo"></cr-icon>
      <span>Mark active</span>
    </button>
  ` :
                              html`
    <button class="dropdown-item" id="menuMarkCompleteButton"
        ?disabled="${this.isStateMgmtDisabled_()}"
        @click="${this.onMenuCompleteClick_}">
      <cr-icon class="menu-item-icon primary" icon="cr:check-circle"></cr-icon>
      <span>Mark complete</span>
    </button>
  `}
  ${
      this.hasViewSource_() ? html`
    <button class="dropdown-item" id="menuViewSourceButton"
        @click="${this.onMenuViewSourceClick_}">
      <cr-icon class="menu-item-icon" icon="cr:open-in-new"></cr-icon>
      <span>View source(s)</span>
    </button>
  ` :
                              nothing}
  ${
      this.feedbackMode && this.hasBugReportUrl_() ? html`
    <button class="dropdown-item" id="menuFeedbackButton"
        ?disabled="${this.isFeedbackDisabled_()}"
        @click="${this.onMenuFeedbackClick_}">
      <cr-icon class="menu-item-icon" icon="context-hub:feedback"></cr-icon>
      <span>Provide feedback</span>
    </button>
  ` :
                                                     nothing}
  ${
      this.model.status !== TaskStatus.kDismissed ? html`
    <hr class="menu-divider">
    <button class="dropdown-item destructive" id="dismissButton"
        ?disabled="${this.isStateMgmtDisabled_()}"
        @click="${this.onDismissButtonClick_}">
      <cr-icon class="menu-item-icon destructive" icon="cr:close"></cr-icon>
      <span>Dismiss</span>
    </button>
  ` :
                                                    nothing}
</cr-action-menu>`;
}
