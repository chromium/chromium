// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {RecordReplaySidePanelElement} from './record_replay_side_panel.js';

export function getHtml(this: RecordReplaySidePanelElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
${this.recordReplayEnabled_ ? html`
  <!-- TODO(crbug.com/581992107): Use internationalized strings once GRD
       strings are added. -->
  <aside id="side-panel-container" aria-label="Gemini side panel">
    <div class="sp-protection" aria-hidden="true"></div>

    <header class="sp-header">
      <div class="sp-title">Gemini</div>
      <div class="sp-header-rhs">
        <button class="icon-btn" type="button" aria-label="More options"
            disabled>
          <cr-icon class="g-icon" icon="cr:more-vert" aria-hidden="true">
          </cr-icon>
        </button>
        <button id="start-recording" class="icon-btn" type="button"
            aria-label="Start new recording" title="Start new recording"
            ?disabled="${this.isRecording_ || this.isCompiling_}"
            @click="${this.onStartRecordingClick_}">
          <cr-icon class="g-icon" icon="context-hub:edit-square"
              aria-hidden="true">
          </cr-icon>
        </button>
        <button id="close-side-panel" class="icon-btn" type="button"
            aria-label="Close" title="Close panel"
            @click="${this.onCloseSidePanelClick_}">
          <cr-icon class="g-icon" icon="cr:close" aria-hidden="true"></cr-icon>
        </button>
      </div>
    </header>

    <div id="live-feed" class="sp-body">
      <div class="prompt turn">
        <div class="prompt-inner">
          <div class="bubble">Let’s go</div>
        </div>
      </div>

      <div class="response turn run">
        <div class="task-module">
          <div class="wl">
            <div class="wl-header">
              <div class="wl-avatar ${this.isRecording_ ? 'is-thinking' : ''}">
                <svg class="gem-spark" viewBox="0 0 29.6693 29.6694" fill="none"
                    aria-hidden="true">
                  <path
                      d="M26.4551 13.263C24.1693 12.279 22.1693 10.9291
                      20.4543 9.21496C18.7402 7.50081 17.3903 5.49998 16.4063
                      3.21416C16.0286 2.33811 15.725 1.43761 15.4923
                      0.514346C15.4164 0.212493 15.1458 1.5099e-05 14.8346
                      1.5099e-05C14.5235 1.5099e-05 14.2529 0.212493 14.177
                      0.514346C13.9443 1.43761 13.6407 2.33727 13.263
                      3.21416C12.279 5.49998 10.9291 7.50081 9.21495
                      9.21496C7.5008 10.9291 5.49996 12.279 3.21414
                      13.263C2.3381 13.6407 1.4376 13.9443 0.514331
                      14.177C0.212478 14.2529 0 14.5235 0 14.8347C0 15.1458
                      0.212478 15.4164 0.514331 15.4923C1.4376 15.725 2.33725
                      16.0286 3.21414 16.4063C5.49996 17.3903 7.49995 18.7402
                      9.21495 20.4544C10.9299 22.1685 12.279 24.1693 13.263
                      26.4552C13.6407 27.3312 13.9443 28.2317 14.177
                      29.155C14.2529 29.4568 14.5235 29.6693 14.8346
                      29.6693C15.1458 29.6693 15.4164 29.4568 15.4923
                      29.155C15.725 28.2317 16.0286 27.332 16.4063
                      26.4552C17.3903 24.1693 18.7402 22.1694 20.4543
                      20.4544C22.1685 18.7402 24.1693 17.3903 26.4551
                      16.4063C27.3312 16.0286 28.2317 15.725 29.155
                      15.4923C29.4568 15.4164 29.6693 15.1458 29.6693
                      14.8347C29.6693 14.5235 29.4568 14.2529 29.155
                      14.177C28.2317 13.9443 27.332 13.6407 26.4551 13.263Z"
                      fill="url(#gem-spark-grad)">
                  </path>
                  <defs>
                    <linearGradient id="gem-spark-grad" x1="0" y1="0"
                        x2="29.6693" y2="29.6694"
                        gradientUnits="userSpaceOnUse">
                      <stop offset="0%" stop-color="rgb(252, 65, 61)"></stop>
                      <stop offset="30%" stop-color="rgb(254, 199, 0)"></stop>
                      <stop offset="60%" stop-color="rgb(14, 188, 95)"></stop>
                      <stop offset="100%" stop-color="rgb(49, 134, 255)"></stop>
                    </linearGradient>
                  </defs>
                </svg>
              </div>
              <button class="wl-toggle ${this.isRecording_ ? 'is-working' : ''}"
                  type="button" aria-expanded="${!this.stepsCollapsed_}"
                  @click="${this.onToggleStepsClick_}">
                <span>${this.getWorklogHeaderLabel_()}</span>
                <cr-icon
                    class="g-icon wl-chev ${
                        this.stepsCollapsed_ ? 'is-collapsed' : ''}"
                    icon="cr:keyboard-arrow-up" aria-hidden="true">
                </cr-icon>
              </button>
            </div>

            <div
                class="wl-steps-wrap ${
                    !this.stepsCollapsed_ ? 'is-expanded' : ''}"
                ?inert="${this.stepsCollapsed_}">
              <div class="wl-steps-inner">
                <div class="wl-steps">
                  ${!this.hasRecordedContent_() ? html`
                    <p class="rl-empty">
                      Do the task the way you normally would. I’ll list
                      each step here as you go.
                    </p>
                  ` : ''}

                  ${this.preStepTranscriptText_ ? html`
                    <div class="wl-step rl-step is-open">
                      <div class="wl-dot"></div>
                      <div class="rl-step-main">
                        <span class="rl-transcript">
                          “${this.preStepTranscriptText_}”
                        </span>
                      </div>
                    </div>
                  ` : ''}

                  ${this.renderedSteps_.map(item => html`
                    <div class="wl-step rl-step ${
                        item.isCurrent ? 'is-current' : ''} ${
                        item.isOpen ? 'is-open' : ''}">
                      <div class="wl-dot"></div>
                      <div class="rl-step-main">
                        ${item.hasScreenshotContent ? html`
                          <button class="rl-step-btn" type="button"
                              data-index="${item.index}"
                              aria-expanded="${item.isOpen}"
                              @click="${this.onStepToggleClick_}">
                            <span class="wl-step-title">
                              ${item.description}
                            </span>
                            <cr-icon class="g-icon rl-step-chev"
                                icon="cr:keyboard-arrow-down"
                                aria-hidden="true">
                            </cr-icon>
                          </button>
                        ` : html`
                          <span class="wl-step-title">
                            ${item.description}
                          </span>
                        `}
                        ${item.hasTranscript ? html`
                          <span class="rl-transcript">
                            “${item.transcriptText}”
                          </span>
                        ` : ''}
                        ${item.hasScreenshotContent ? html`
                          <div class="rl-shot" ?inert="${!item.isOpen}">
                            <div class="rl-shot-inner">
                              ${item.screenshotDataUrl ? html`
                                <div class="rl-snap">
                                  <img src="${item.screenshotDataUrl}"
                                      alt="${item.description}"
                                      loading="lazy">
                                </div>
                              ` : ''}
                              ${item.isLoadingScreenshot ? html`
                                <div class="rl-snap is-loading"></div>
                              ` : ''}
                            </div>
                          </div>
                        ` : ''}
                      </div>
                    </div>
                  `)}
                </div>
              </div>
            </div>
          </div>

          ${this.isRecording_ ? html`
            <div class="wl-actions">
              <button id="stop-recording" class="btn tonal stop-btn"
                  type="button" @click="${this.onStopRecordingClick_}">
                Stop recording
              </button>
            </div>
          ` : ''}
        </div>
      </div>

      ${this.hasRecordedArtifacts_() ? html`
        <div class="saved-module">
          <div class="skill-card">
            <div class="dialog-header">
              <h2>Ready to create your skill</h2>
            </div>
            <div class="dialog-content">
              <p class="skill-card-desc">
                Turn your recorded actions and voice instructions into a
                reusable Gemini skill.
              </p>
              <div class="sp-compiled-data">
                <button id="toggle-compiled-prompt"
                    type="button" aria-expanded="${this.showCompiledPrompt_}"
                    @click="${this.onToggleCompiledPromptClick_}">
                  <span>Compiled Context Prompt</span>
                  <span class="toggle-label">
                    ${this.showCompiledPrompt_ ? 'Hide' : 'Show'}
                  </span>
                </button>
                ${this.showCompiledPrompt_ ? html`
                  <textarea class="sp-compiled-prompt" readonly
                      aria-label="Compiled Context Prompt"
                      .value="${this.sessionData_?.compiledPromptPreview ?? ''}"
                      ></textarea>
                ` : ''}
              </div>
              <div class="dialog-footer">
                <button id="create-skill" class="btn tonal full" type="button"
                    ?disabled="${this.isCompiling_}"
                    @click="${this.onCreateSkillClick_}">
                  ${this.isCompiling_ ?
                      'Compiling Skill...' :
                      'Create Skill with Gemini'}
                </button>
              </div>
              ${this.mesResponse_ ? html`
                <pre class="mes-response">${this.mesResponse_}</pre>
              ` : ''}
            </div>
          </div>
        </div>
      ` : ''}
    </div>

    <div class="input-wrapper">
      <div class="input-plate">
        <div class="plate-input">
          <div class="prompt-editor"
              data-placeholder="${this.isRecording_ ?
                  'Narrate by voice while performing your task' :
                  'Press record to capture a new skill'}">
          </div>
        </div>
        <div class="plate-toolbar">
          <div class="plate-lhs">
            <button class="icon-btn" type="button" aria-label="Add context"
                disabled>
              <cr-icon class="g-icon" icon="cr:add" aria-hidden="true">
              </cr-icon>
            </button>
          </div>
          <div class="plate-rhs">
            <button class="model-picker" type="button" disabled>
              <span>Pro</span>
              <cr-icon class="g-icon" icon="cr:keyboard-arrow-down"
                  aria-hidden="true">
              </cr-icon>
            </button>
            <button id="record-toggle"
                class="send-btn ${this.isRecording_ ? 'is-live' : ''}"
                type="button"
                ?disabled="${this.isCompiling_}"
                aria-label="${this.isRecording_ ?
                    'Stop recording' :
                    'Start recording'}"
                title="${this.isRecording_ ?
                    'Stop recording' :
                    'Start recording'}"
                @click="${this.onRecordToggleClick_}">
              <cr-icon class="g-icon"
                  icon="${this.isRecording_ ?
                      'context-hub:stop' :
                      'context-hub:graphic-eq'}"
                  aria-hidden="true">
              </cr-icon>
            </button>
          </div>
        </div>
      </div>
    </div>
  </aside>
` : ''}
<!--_html_template_end_-->`;
  // clang-format on
}
