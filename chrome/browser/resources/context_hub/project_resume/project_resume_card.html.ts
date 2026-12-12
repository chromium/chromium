// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {ProjectResumeCardElement} from './project_resume_card.js';

export function getHtml(this: ProjectResumeCardElement) {
  return html`
${this.card ? html`
  <article class="card-root">
    <header class="card-header">
      <div class="title-group">
        <h3 class="card-title">${this.card.title}</h3>
        ${this.statusLabel_ ? html`
          <span class="status-badge ${this.statusClass_}">
            ${this.statusLabel_}
          </span>
        ` : nothing}
      </div>
      ${this.formattedActivityDate_ ? html`
        <span class="activity-date">
          Last active ${this.formattedActivityDate_}
        </span>
      ` : nothing}
    </header>

    ${this.card.summary ? html`
      <p class="card-summary">${this.card.summary}</p>
    ` : nothing}

    ${this.card.userFocus ? html`
      <div class="user-focus">
        <span class="focus-label">Your focus</span>
        <span class="focus-text">${this.card.userFocus}</span>
      </div>
    ` : nothing}

    ${this.resolvedPendingActions_.length > 0 ? html`
      <section class="card-section needs-you-section">
        <h4 class="section-heading">
          Needs you
          <span class="section-count">
            ${this.resolvedPendingActions_.length}
          </span>
        </h4>
        <ul class="action-list">
          ${this.resolvedPendingActions_.map(action => html`
            <li class="action-item">
              <span class="action-type-badge">${action.typeLabel}</span>
              <span class="action-body">
                <span class="action-text">${action.text}</span>
                ${action.citations.length > 0 ? html`
                  <span class="citation-chips">
                    ${action.citations.map(citation => html`
                      <a class="citation-chip" href="${citation.url}"
                          target="_blank" rel="noopener noreferrer"
                          title="${citation.badgeLabel}: ${citation.title}">
                        <cr-icon icon="${citation.icon}"></cr-icon>
                        <span class="citation-title">${citation.title}</span>
                      </a>
                    `)}
                  </span>
                ` : nothing}
              </span>
            </li>
          `)}
        </ul>
      </section>
    ` : nothing}

    ${this.resolvedHighlights_.length > 0 ? html`
      <section class="card-section">
        <h4 class="section-heading">What changed</h4>
        <ul class="highlight-list">
          ${this.resolvedHighlights_.map(highlight => html`
            <li class="highlight-item">
              <span class="highlight-text">${highlight.text}</span>
              ${highlight.citations.length > 0 ? html`
                <span class="citation-chips">
                  ${highlight.citations.map(citation => html`
                    <a class="citation-chip" href="${citation.url}"
                        target="_blank" rel="noopener noreferrer"
                        title="${citation.badgeLabel}: ${citation.title}">
                      <cr-icon icon="${citation.icon}"></cr-icon>
                      <span class="citation-title">${citation.title}</span>
                    </a>
                  `)}
                </span>
              ` : nothing}
            </li>
          `)}
        </ul>
      </section>
    ` : nothing}

    ${this.validResources_.length > 0 ? html`
      <section class="card-section resume-section">
        <h4 class="section-heading">Resume</h4>
        <div class="resource-list">
          ${this.validResources_.map(item => html`
            <a class="resource-link" href="${item.source.url}" target="_blank"
                rel="noopener noreferrer">
              <cr-icon icon="${item.source.icon}"></cr-icon>
              <span class="resource-source-badge">
                ${item.source.badgeLabel}
              </span>
              <span class="resource-title">${item.source.title}</span>
              ${item.reason ? html`
                <span class="resource-reason">&#xb7; ${item.reason}</span>
              ` : nothing}
            </a>
          `)}
        </div>
      </section>
    ` : nothing}

    ${this.fallbackSources_.length > 0 ? html`
      <section class="card-section sources-section">
        <h4 class="section-heading">Sources</h4>
        <span class="citation-chips">
          ${this.fallbackSources_.map(item => html`
            <a class="citation-chip" href="${item.url}" target="_blank"
                rel="noopener noreferrer"
                title="${item.badgeLabel}: ${item.title}">
              <cr-icon icon="${item.icon}"></cr-icon>
              <span class="citation-title">${item.title}</span>
            </a>
          `)}
        </span>
      </section>
    ` : nothing}
  </article>
` : nothing}`;
}
