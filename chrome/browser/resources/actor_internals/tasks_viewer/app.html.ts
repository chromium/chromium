// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing, repeat} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskViewerAppElement} from './app.js';

export function getHtml(this: ActorTaskViewerAppElement) {
  return html`
<header id="topBar">
  <div id="brand">
    <span id="brandIcon" aria-hidden="true">
      <cr-icon class="icon" icon="tasks-viewer:task"></cr-icon>
    </span>
    <h1>Tasks
      <span id="debugLabel">(debug)</span>
    </h1>
  </div>
  <cr-toolbar-search-field id="search" label="Search tasks"
      clear-label="Clear search" .searchDelay="${0}"
      @search-changed="${this.onSearchChanged_}">
  </cr-toolbar-search-field>
</header>
<div id="shell">
  <nav id="sidebar" aria-label="Task views">
    <button id="navNow" type="button" class="nav-item" data-tab="now"
        aria-current="${this.isTabActive_('now') ? 'page' : nothing}"
        @click="${this.onNavClick_}">
      <span class="nav-label">
        <cr-icon class="icon" aria-hidden="true"
            icon="${this.isTabActive_('now') ?
                'tasks-viewer:play-circle-filled' :
                'tasks-viewer:play-circle'}">
        </cr-icon>
        <span>Now</span>
      </span>
      <span class="nav-count">${this.nowCount_}</span>
    </button>
    <button id="navHistory" type="button" class="nav-item" data-tab="history"
        aria-current="${this.isTabActive_('history') ? 'page' : nothing}"
        @click="${this.onNavClick_}">
      <span class="nav-label">
        <cr-icon class="icon" icon="cr:history" aria-hidden="true"></cr-icon>
        <span>History</span>
      </span>
      <span class="nav-count">${this.historyCount_}</span>
    </button>
  </nav>
  <main id="mainContent">
    ${this.loading_ ? html`
      <div id="loadingState" class="status-state" role="status">
        Loading tasks...
      </div>
    ` : ''}
    ${!this.loading_ && this.selectedTask_ ? html`
      <actor-task-detail .task="${this.selectedTask_}"
          @back-click="${this.onDetailBackClick_}"
          @open-tab-click="${this.onOpenTabClick_}">
      </actor-task-detail>
    ` : ''}
    ${!this.loading_ && !this.selectedTask_ ? html`
      <h2 id="sectionHeading" tabindex="-1">${this.getSectionHeading_()}</h2>
      ${this.filteredTasks_.length === 0 ? html`
        <div id="emptyState" class="status-state" role="status">
          ${this.getEmptyMessage_()}
        </div>
      ` : html`
        <div id="taskList">
          ${repeat(this.filteredTasks_, item => item.id, item => html`
            <actor-task-card data-task-id="${item.id}" .task="${item}"
                @open-tab-click="${this.onOpenTabClick_}"
                @task-select="${this.onTaskSelect_}">
            </actor-task-card>
          `)}
        </div>
      `}
    ` : ''}
  </main>
</div>`;
}
