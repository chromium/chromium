// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, repeat} from '//resources/lit/v3_0/lit.rollup.js';

import type {AiTaskboxElement} from './ai_taskbox.js';

export function getHtml(this: AiTaskboxElement) {
  return html`
<main id="dashboard-view" @feedback-changed="${this.onFeedbackChanged_}">
  <div class="launchpad-container">
    <section class="page-greeting">
      <!-- TODO(crbug.com/519576944): Replace with the dynamic greeting
           title. -->
      <h1 class="greeting-title">
        You have
        <span class="todo-count">
          ${this.getTodosCount_()}
          ${this.getTodosCount_() === 1 ? 'to-do' : 'to-dos'}
        </span>
        to catch up on
      </h1>
      <div class="refresh-container">
        <span class="last-updated-text">
          ${
      this.isGeneratingGmailTodos_ ?
          'Generating...' :
          this.hasGmailGenerationError_ ?
          'Failed to generate' :
          this.getFormattedTimeAgo_(this.lastGmailGenerationTime_)}
        </span>
        <cr-icon-button id="refreshButton" iron-icon="cr:sync" title="Refresh"
            aria-label="Refresh Todos"
            ?disabled="${
      !this.launchpadEnabled_ || this.isGeneratingGmailTodos_}"
            @click="${this.onGenerateGmailTodosClick_}">
        </cr-icon-button>
      </div>
    </section>

    <section class="todo-column">
      ${
      this.getTodosCount_() > 0 ?
          html`
        <div class="todo-list">
          ${repeat(this.todos!, item => item.id, item => html`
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
        ${
              this.hasGmailGenerationError_ ?
                  html`
          <div class="placeholder-card">
            <p class="placeholder-text error-text">
              Failed to generate. Please try again.
            </p>
          </div>
        ` :
                  html`
          ${
                      this.lastGmailGenerationTime_ !== null ?
                          html`
            <div class="empty-card">
              <div class="empty-icon-circle caught-up">
                <cr-icon icon="cr:check"></cr-icon>
              </div>
              <div class="empty-copy">
                <p class="empty-title">You're all caught up!</p>
                <p class="empty-subtitle">
                  New to-dos from your apps and tabs will show up here.
                </p>
              </div>
            </div>
          ` :
                          html`
            <div class="empty-card">
              <div class="empty-icon-circle first-run">
                <cr-icon icon="context-hub:list"></cr-icon>
              </div>
              <div class="empty-copy">
                <p class="empty-title">No To-dos yet.</p>
                <p class="empty-subtitle">
                  To-dos from your Gmail and Chrome activity will show up here
                  once synced.
                </p>
              </div>
              <cr-button class="tonal-button empty-refresh-button"
                  ?disabled="${
                              !this.launchpadEnabled_ ||
                              this.isGeneratingGmailTodos_}"
                  @click="${this.onGenerateGmailTodosClick_}">
                Refresh
              </cr-button>
            </div>
          `}
        `}
      `}

      <div class="history-sections">
        ${
      this.getHistorySections_().map(
          section => html`
          <div class="history-section ${section.sectionClass}">
            <h2 class="section-heading">
              <button type="button" class="section-header-button"
                  data-section="${section.id}"
                  aria-expanded="${section.expanded}"
                  aria-controls="${section.collapseId}"
                  @click="${this.onHistorySectionClick_}">
                <cr-icon class="section-chevron" icon="cr:chevron-right">
                </cr-icon>
                <span class="section-label">
                  ${section.label} (${section.items?.length || 0})
                </span>
              </button>
            </h2>
            <cr-collapse id="${section.collapseId}"
                ?opened="${section.expanded}">
              ${
              section.items && section.items.length > 0 ? html`
                <div class="todo-list history-todo-list ${section.listClass}">
                  ${repeat(section.items, item => item.id, item => html`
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
</main>`;
}
