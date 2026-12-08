// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {RecordReplayElement} from './record_replay.js';

export function getHtml(this: RecordReplayElement) {
  return html`<!--_html_template_start_-->
${this.recordReplayEnabled_ ? html`
  <div id="container">
    <h2>Record and Replay</h2>
    <p>Skeleton code for Record and Replay feature.</p>

    <div class="controls">
      <cr-button class="action-button"
          ?disabled="${this.isRecording_ || this.isCompiling_}"
          @click="${this.onStartRecordingClick_}">
        Start Recording
      </cr-button>
      <cr-button class="action-button" ?disabled="${!this.isRecording_}"
          @click="${this.onStopRecordingClick_}">
        Stop Recording
      </cr-button>
    </div>

    <div class="status">
      ${this.isRecording_ ? html`
        <p class="recording-status">
          Recording in progress...
        </p>
      ` : ''}
    </div>

    ${this.transcripts_.length > 0 ? html`
      <div class="transcripts">
        <h3>Live Transcript</h3>
        <div class="transcript-box">
          <ul class="transcript-list">
            ${this.transcripts_.map(item => html`
              <li class="transcript-item ${!item.isFinal ? 'interim' : ''}">
                <strong>${item.timestampStr}</strong> ${item.text}
              </li>
            `)}
          </ul>
        </div>
      </div>
    ` : ''}

    ${this.hasRecordedArtifacts_() ? html`
      <div class="compiled-data">
        <!-- TODO(crbug.com/581992107): Use internationalized strings once GRD
             strings are added. -->
        <h3>Compiled Data</h3>
        <div class="compiled-controls">
          <cr-button id="create-skill-button" class="action-button"
              ?disabled="${this.isCompiling_}"
              @click="${this.onCreateSkillClick_}">
            ${this.isCompiling_ ? 'Compiling Skill...' :
                                'Create Skill with Gemini'}
          </cr-button>
          <cr-button id="export-zip-button" class="action-button"
              @click="${this.onExportToZipClick_}">
            Export to Zip
          </cr-button>
        </div>
        ${this.mesResponse_ ? html`
          <h4>MES Response</h4>
          <pre class="mes-response">${this.mesResponse_}</pre>
        ` : ''}
      </div>
    ` : ''}

    ${this.sessionData_ && this.sessionData_.actions.length > 0 ? html`
      <div class="results">
        <h3>Recorded Actions</h3>
        <ul>
          ${this.sessionData_.actions.map(item => html`
            <li class="action-item">
              <div>
                <strong>Action:</strong> ${item.description}
              </div>
              <small class="action-timestamp">
                Timestamp: ${this.formatTimestamp_(item.timestamp)}
              </small>
              ${this.getSafeScreenshotDataUrl_(item.screenshotDataUrl) ?
                  html`
                <img class="action-screenshot"
                    src="${this.getSafeScreenshotDataUrl_(
                        item.screenshotDataUrl)}"
                    alt="${item.description}" loading="lazy">
              ` : ''}
            </li>
          `)}
        </ul>
      </div>
    ` : ''}
  </div>
` : ''}
<!--_html_template_end_-->`;
}
