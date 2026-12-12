// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing, repeat} from '//resources/lit/v3_0/lit.rollup.js';

import type {ProjectResumeElement} from './project_resume.js';

export function getHtml(this: ProjectResumeElement) {
  return html`
<main id="project-resume-view" aria-busy="${this.loadState_ === 'loading'}">
  <header class="page-header">
    <div class="header-titles">
      <h1>Project Resume</h1>
      <p class="subtitle">
        Ongoing projects and areas synthesized from your recent Gmail,
        Calendar, and Drive activity.
      </p>
    </div>
    <div class="header-controls">
      ${this.statusText_ ? html`
        <span class="status-timestamp">${this.statusText_}</span>
      ` : nothing}
      <cr-button id="refreshButton" class="refresh-button"
          ?disabled="${
              !this.projectResumeEnabled_ || this.loadState_ === 'loading'}"
          @click="${this.onRefreshClick_}">
        <cr-icon icon="cr:sync" slot="prefix-icon"></cr-icon>
        ${this.loadState_ === 'loading' ? 'Refreshing...' : 'Refresh'}
      </cr-button>
    </div>
  </header>

  ${this.loadState_ === 'loading' && this.cards_.length > 0 ? html`
    <div class="inline-banner info-banner" id="refreshingBanner" role="status">
      <div class="spinner small-spinner"></div>
      <span>
        Refreshing your Project Resume &#x2014; synthesis across Gmail,
        Calendar, and Drive may take a few minutes. Showing your cached
        snapshot below.
      </span>
    </div>
  ` : nothing}

  ${this.loadState_ === 'error' && this.cards_.length > 0 ? html`
    <div class="inline-banner error-banner" id="errorBanner" role="alert">
      <span>
        Couldn't refresh Project Resume. Showing your previous snapshot.
      </span>
      <cr-button @click="${this.onRefreshClick_}">Try again</cr-button>
    </div>
  ` : nothing}

  ${this.loadState_ === 'loading' && this.cards_.length === 0 ? html`
    <div class="state-container" id="loadingState" role="status">
      <div class="spinner"></div>
      <h2>Synthesizing your Project Resume...</h2>
      <p>
        Analyzing your recent Gmail, Calendar, and Drive activity to surface
        active projects, asks waiting on you, and recent changes. Generation
        typically takes a few minutes.
      </p>
    </div>
  ` : nothing}

  ${this.loadState_ === 'error' && this.cards_.length === 0 ? html`
    <div class="state-container" id="errorState" role="alert">
      <cr-icon class="state-icon error-icon" icon="cr:error"></cr-icon>
      <h2>Couldn't generate Project Resume</h2>
      <p>
        The Context Memory Service request failed or timed out. Please try
        refreshing in a moment.
      </p>
      <cr-button class="action-button" id="retryButton"
          @click="${this.onRefreshClick_}">
        Try again
      </cr-button>
    </div>
  ` : nothing}

  ${this.loadState_ === 'loaded' && this.cards_.length === 0 ? html`
    <div class="state-container" id="emptyState">
      <cr-icon class="state-icon" icon="context-hub:work"></cr-icon>
      <h2>No ongoing projects or areas found</h2>
      <p>
        Recent Gmail, Calendar, and Drive activity didn't surface any active
        projects yet.
      </p>
      <cr-button id="emptyRefreshButton" @click="${this.onRefreshClick_}">
        Refresh
      </cr-button>
    </div>
  ` : nothing}

  ${this.projects_.length > 0 ? html`
    <section class="group-section" id="projectsSection"
        aria-labelledby="projectsHeading">
      <div class="group-header">
        <h2 id="projectsHeading">Projects</h2>
        <span class="group-count">${this.projects_.length}</span>
      </div>
      <div class="cards-grid">
        ${repeat(this.projects_, item => item.cardId, item => html`
          <project-resume-card .card="${item}"></project-resume-card>
        `)}
      </div>
    </section>
  ` : nothing}

  ${this.areas_.length > 0 ? html`
    <section class="group-section" id="areasSection"
        aria-labelledby="areasHeading">
      <div class="group-header">
        <h2 id="areasHeading">Areas</h2>
        <span class="group-count">${this.areas_.length}</span>
      </div>
      <div class="cards-grid">
        ${repeat(this.areas_, item => item.cardId, item => html`
          <project-resume-card .card="${item}"></project-resume-card>
        `)}
      </div>
    </section>
  ` : nothing}
</main>`;
}
