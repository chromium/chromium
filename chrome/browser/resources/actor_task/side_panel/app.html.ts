// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskAppElement} from './app.js';

export function getHtml(this: ActorTaskAppElement) {
  return html`<!--_html_template_start_-->
<header id="header">
  <h1 id="title">
    ${this.currentTask_?.title ? html`
      ${this.currentTask_.title}
    ` : html`
      $i18n{title}
    `}
  </h1>
  <cr-icon-button id="closeButton" iron-icon="cr:close"
      aria-label="$i18n{close}" title="$i18n{close}"
      @click="${this.onCloseClick_}">
  </cr-icon-button>
</header>
<div id="body">
  <main id="content">
    ${this.currentTask_ ? html`
      <p id="status" role="status">${this.getStatusText_()}</p>
    ` : ''}
    ${this.promptRequest_ ? html`
      <actor-task-prompt-card .request="${this.promptRequest_}"
          .replyDraft="${this.getReplyDraft_()}"
          ?disabled="${this.isPromptSubmitted_()}"
          @reply-draft-changed="${this.onReplyDraftChanged_}"
          @answer-request="${this.onAnswerRequest_}">
      </actor-task-prompt-card>
    ` : ''}
    ${!this.currentTask_ && this.hasSnapshot_ ? html`
      <p id="emptyState">$i18n{emptyState}</p>
    ` : ''}
  </main>
  ${this.hasControls_() ? html`
    <footer id="footer">
      <div id="controls">
        ${this.currentTask_!.allowedControls.pause ? html`
          <cr-button id="pauseButton" @click="${this.onPauseClick_}">
            $i18n{controlPause}
          </cr-button>
        ` : ''}
        ${this.currentTask_!.allowedControls.takeOver ? html`
          <cr-button id="takeOverButton" @click="${this.onTakeOverClick_}">
            $i18n{controlTakeOver}
          </cr-button>
        ` : ''}
        ${this.currentTask_!.allowedControls.resume ? html`
          <cr-button id="resumeButton" @click="${this.onResumeClick_}">
            $i18n{controlResume}
          </cr-button>
        ` : ''}
        ${this.currentTask_!.allowedControls.stop ? html`
          <cr-button id="stopButton" class="tonal-button"
              @click="${this.onStopClick_}">
            $i18n{controlStop}
          </cr-button>
        ` : ''}
      </div>
      ${this.isRunning_() ? html`
        <p id="footerHint">$i18n{footerHint}</p>
      ` : ''}
    </footer>
  ` : ''}
</div>
<!--_html_template_end_-->`;
}
