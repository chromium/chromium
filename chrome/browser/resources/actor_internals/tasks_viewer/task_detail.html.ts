// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskDetailElement} from './task_detail.js';

export function getHtml(this: ActorTaskDetailElement) {
  return html`
<section id="detailView">
  <div id="detailHeader">
    <cr-icon-button id="backButton" iron-icon="cr:arrow-back" aria-label="Back"
        title="Back" @click="${this.onBackButtonClick_}">
    </cr-icon-button>
    <h2 id="detailTitle">${this.view_.title}</h2>
  </div>
  <div class="detail-section">
    <h3 class="detail-section-title">Overview</h3>
    <section id="detailOverview" class="detail-card">
      <dl id="overviewList">
        <div class="overview-row">
          <dt>Status</dt>
          <dd>
            <span class="status-pill" data-tone="${this.view_.statusTone}">
              <span class="status-dot" aria-hidden="true"></span>
              <span class="lifecycle-badge">${this.view_.lifecycleLabel}</span>
            </span>
          </dd>
        </div>
        ${this.view_.callerId ? html`
          <div class="overview-row">
            <dt>Run by</dt>
            <dd>
              <span class="caller-id">${this.view_.callerId}</span>
            </dd>
          </div>
        ` : ''}
        <div class="overview-row">
          <dt>Started</dt>
          <dd>
            <time class="start-time"
                datetime="${this.view_.startTimeIso || nothing}"
                title="${this.view_.startTimeIso || nothing}">
              ${this.view_.startTimeText}
            </time>
          </dd>
        </div>
        <div class="overview-row">
          <dt>Surface</dt>
          <dd>
            <span class="surface-badge">${this.view_.surfaceLabel}</span>
          </dd>
        </div>
        <div class="overview-row">
          <dt>UI ID</dt>
          <dd>
            <span class="ui-id">${this.view_.taskId}</span>
          </dd>
        </div>
        ${this.view_.phase ? html`
          <div class="overview-row">
            <dt>Phase</dt>
            <dd>
              <span class="phase">${this.view_.phase}</span>
            </dd>
          </div>
        ` : ''}
        ${this.view_.outcomeCode ? html`
          <div class="overview-row">
            <dt>Outcome</dt>
            <dd>
              <span class="outcome-code">${this.view_.outcomeCode}</span>
            </dd>
          </div>
        ` : ''}
      </dl>
      ${this.view_.hasUserRequest ? html`
        <div class="user-request">
          <span class="meta-label">
            User request (${this.view_.userRequestKindLabel})${
                this.view_.userRequestMessage ? ':' : ''}
          </span>
          ${this.view_.userRequestMessage ? html`
            <span>${this.view_.userRequestMessage}</span>
          ` : ''}
        </div>
      ` : ''}
    </section>
  </div>
  <div class="detail-section">
    <h3 class="detail-section-title">Activity</h3>
    <section id="detailActivity" class="detail-card">
      ${this.view_.worklogItems.length === 0 ? html`
        <p id="emptyActivity">No activity recorded yet.</p>
      ` : html`
        <div id="activityStatus" data-tone="${this.view_.statusTone}">
          ${this.view_.activityIcon ? html`
            <cr-icon class="activity-icon" aria-hidden="true"
                icon="${this.view_.activityIcon}">
            </cr-icon>
          ` : html`
            <span class="activity-dot-wrap" aria-hidden="true">
              <span class="status-dot"></span>
            </span>
          `}
          <span id="activityStatusLabel">${this.view_.activityHeading}</span>
        </div>
        <ol id="worklogList">
          ${this.view_.worklogItems.map(item => html`
            <li class="worklog-entry">
              <cr-icon class="step-icon" icon="tasks-viewer:task"
                  aria-hidden="true">
              </cr-icon>
              <span class="worklog-text">${item.text}</span>
              <time class="worklog-time" datetime="${item.isoTime || nothing}"
                  title="${item.isoTime || nothing}">
                ${item.formattedTime}
              </time>
            </li>
          `)}
        </ol>
      `}
    </section>
  </div>
</section>`;
}
