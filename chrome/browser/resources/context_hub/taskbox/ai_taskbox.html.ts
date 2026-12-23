// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, repeat} from '//resources/lit/v3_0/lit.rollup.js';

import type {AiTaskboxElement} from './ai_taskbox.js';

export function getHtml(this: AiTaskboxElement) {
  // TODO(crbug.com/597373576): Localize UI strings and add i18n support.
  return html`
<main id="dashboard-view" @feedback-changed="${this.onFeedbackChanged_}"
    @task-status-updating="${this.onTaskStatusUpdating_}">
  <div class="launchpad-container">
    <section class="page-greeting">
      <h1 class="greeting-title">
        ${this.getGreetingParts_().prefix}
        ${
      this.getGreetingParts_().countText ?
          html`
          <span class="todo-count">${this.getGreetingParts_().countText}</span>
        ` :
          ''}${this.getGreetingParts_().suffix ?? ''}
      </h1>
      <div class="refresh-container">
        ${
      this.isGeneratingGmailTodos_ ? html`
          <span class="spinner" aria-hidden="true"></span>
        ` :
                                     ''}
        <span class="last-updated-text">
          ${this.getRefreshStatusText_()}
        </span>
        <cr-icon-button id="refreshButton" class="icon-refresh no-overlap"
            title="Refresh to-dos" aria-label="Refresh to-dos"
            ?hidden="${this.isGeneratingGmailTodos_}" ?disabled="${
  !this.launchpadEnabled_ || this.isGeneratingGmailTodos_}"
            @click="${this.onGenerateGmailTodosClick_}">
        </cr-icon-button>
      </div>
    </section>

    <section class="todo-column">
      ${
      this.isInitialGenerating_() ?
      html`
        <div class="skeleton-list" role="status" aria-label="Loading to-dos">
          ${
              [1, 2, 3]
                  .map(() => html`
            <div class="skeleton-card">
              <div class="skel-circle"></div>
              <div class="skel-lines">
                <div class="skel-title"></div>
                <div class="skel-desc"></div>
              </div>
              <div class="skel-cta"></div>
            </div>
          `)}
        </div>
      ` :
      html`
        ${
          this.getTodosCount_() >
          0 ? html`
          <div class="todo-list">
            ${
                  repeat(this.todos!, item => item.id, item => html`
              <todo-item .model="${item}"
                  .liked="${this.feedbacks_.get(item.id) ?? null}"
                  .feedbackMode="${this.feedbackModeEnabled}"
                  .disable_state_mgmt="${this.isGeneratingGmailTodos_}"
                  .disableRunTask="${this.isGeneratingGmailTodos_}"
                  .disable_feedback="${this.isFeedbackDisabled_()}">
              </todo-item>
            `)}
          </div>
        ` :
              html`
          <div class="empty-card">
            <div
                class="empty-icon-circle
                ${
                  this.getEmptyCardConfig_()
                      .circleClass}">
              ${
                  this.getEmptyCardConfig_()
                      .showCloverBg ?
                  html`
                <cr-icon class="empty-clover-bg" icon="context-hub:cookie"
                    aria-hidden="true">
                </cr-icon>
              ` :
                                ''}
              <cr-icon icon="${
                  this.getEmptyCardConfig_()
                      .icon}"></cr-icon>
            </div>
            <div class="empty-copy">
              <p class="empty-title">${
                  this.getEmptyCardConfig_()
                      .title}</p>
              <p class="empty-subtitle">
                ${
                  this.getEmptyCardConfig_()
                      .subtitle}
              </p>
            </div>
            ${
                  this.getEmptyCardConfig_()
                      .showRefresh ?
                  html`
              <cr-button class="tonal-button empty-refresh-button"
                  ?disabled="${!this.launchpadEnabled_}"
                  @click="${this.onGenerateGmailTodosClick_}">
                <span slot="prefix-icon"
                    class="cr-icon icon-refresh empty-refresh-icon"
                    aria-hidden="true">
                </span>
                Refresh
              </cr-button>
            ` :
                  ''}
          </div>
        `}
      `}

      <div class="history-sections">
        ${
      this.getHistorySections_()
          .map(section => html`
          <div class="history-section ${section.sectionClass}">
            <h2 class="section-heading">
              <button type="button" class="section-header-button"
                  data-section="${section.id}"
                  aria-expanded="${section.expanded}"
                  aria-controls="${section.collapseId}"
                  @click="${this.onHistorySectionClick_}">
                <cr-icon class="section-chevron" icon="cr:chevron-right">
                </cr-icon>
                <span class="section-label">${section.label}</span>
                <span class="section-count">
                  ${
              section.items?.length ||
              0}
                </span>
              </button>
            </h2>
            <cr-collapse id="${section.collapseId}"
                ?opened="${section.expanded}">
              ${
              section.items &&
              section.items.length >
              0 ? html`
                <div class="todo-list history-todo-list ${section.listClass}">
                  ${
                      repeat(section.items, item => item.id, item => html`
                    <todo-item .model="${item}"
                        .liked="${this.feedbacks_.get(item.id) ?? null}"
                        .feedbackMode="${this.feedbackModeEnabled}"
                        .disable_state_mgmt="${this.isGeneratingGmailTodos_}"
                        .disableRunTask="${this.isGeneratingGmailTodos_}"
                        .disable_feedback="${this.isFeedbackDisabled_()}">
                    </todo-item>
                  `)}
                </div>
              ` :
                  html`
                <p class="empty-section-copy">${section.emptyCopy}</p>
              `}
            </cr-collapse>
          </div>
        `)}
      </div>
    </section>
  </div>
  <cr-toast id="undoToast" .duration="${5000}">
    <span class="undo-toast-message">${this.undoToastMessage_}</span>
    <cr-button id="undoToastButton"
        ?disabled="${
      this.isUndoingStatus_ ||
      this.isGeneratingGmailTodos_}"
        @click="${this.onUndoToastClick_}">
      Undo
    </cr-button>
  </cr-toast>
</main>`;
}
