// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {TimeDelta} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {browserProxyFactory} from '../context_hub.mojom-webui.js';
import type {SkillRecordingSessionData} from '../context_hub.mojom-webui.js';

import {getCss} from './record_replay.css.js';
import {getHtml} from './record_replay.html.js';
import {applyTranscriptUpdate, buildRecordingExportFilename, buildRecordingExportZip, formatTimestamp, getSafeScreenshotDataUrl, hasRecordedArtifacts, isRecordReplayEnabled, NO_MES_RESPONSE_TEXT, rehydrateRecordingState} from './record_replay_utils.js';
import type {TranscriptEntry} from './record_replay_utils.js';

export class RecordReplayElement extends CrLitElement {
  static get is() {
    return 'record-replay';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      isCompiling_: {type: Boolean, state: true},
      isRecording_: {type: Boolean, state: true},
      mesResponse_: {type: String, state: true},
      sessionData_: {type: Object, state: true},
      transcripts_: {type: Array, state: true},
    };
  }

  protected accessor isCompiling_: boolean = false;
  protected accessor isRecording_: boolean = false;
  protected accessor mesResponse_: string = '';
  protected accessor sessionData_: SkillRecordingSessionData|null = null;
  protected accessor transcripts_: TranscriptEntry[] = [];

  private compileRequestId_: number = 0;
  private isRehydrating_: boolean = false;
  private listenerIds_: number[] = [];
  private pendingTranscripts_: TranscriptEntry[] = [];
  protected readonly recordReplayEnabled_: boolean = isRecordReplayEnabled();
  private recordingSessionId_: number = 0;

  override connectedCallback() {
    super.connectedCallback();
    if (!this.recordReplayEnabled_) {
      return;
    }
    const callbackRouter = browserProxyFactory.getInstance().callbackRouter;
    this.listenerIds_.push(
        callbackRouter.onSkillRecordingStarted.addListener(() => {
          ++this.recordingSessionId_;
          ++this.compileRequestId_;
          this.isRehydrating_ = false;
          this.pendingTranscripts_ = [];
          this.isCompiling_ = false;
          this.isRecording_ = true;
          this.sessionData_ = null;
          this.transcripts_ = [];
          this.mesResponse_ = '';
        }),
        callbackRouter.onTranscriptUpdate.addListener(
            (text: string, timestamp: TimeDelta, isFinal: boolean) => {
              if (this.isRehydrating_) {
                this.pendingTranscripts_ = applyTranscriptUpdate(
                    this.pendingTranscripts_, [], text, timestamp, isFinal);
                return;
              }
              if (!this.isRecording_) {
                return;
              }
              this.transcripts_ = applyTranscriptUpdate(
                  this.transcripts_, [], text, timestamp, isFinal);
            }),
        callbackRouter.onSkillRecordingStopped.addListener(
            (data: SkillRecordingSessionData) => {
              ++this.recordingSessionId_;
              this.isRehydrating_ = false;
              this.pendingTranscripts_ = [];
              this.finalizeSession_(data);
            }));
    void this.rehydrateRecordingState_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    ++this.recordingSessionId_;
    ++this.compileRequestId_;
    this.isCompiling_ = false;
    this.isRecording_ = false;
    this.isRehydrating_ = false;
    this.pendingTranscripts_ = [];
    this.listenerIds_.forEach(id => {
      browserProxyFactory.getInstance().callbackRouter.removeListener(id);
    });
    this.listenerIds_ = [];
  }

  private async rehydrateRecordingState_() {
    const sessionId = this.recordingSessionId_;
    this.isRehydrating_ = true;
    this.pendingTranscripts_ = [];
    try {
      const {state} = await browserProxyFactory.getInstance()
                          .handler.getSkillRecordingState();
      if (!this.isConnected || sessionId !== this.recordingSessionId_) {
        return;
      }
      if (state.isRecording) {
        const {transcripts} =
            rehydrateRecordingState(state, [], this.pendingTranscripts_);
        this.isRecording_ = true;
        this.sessionData_ = null;
        this.transcripts_ = transcripts;
        this.mesResponse_ = '';
      } else if (state.actions.length > 0 || state.transcripts.length > 0) {
        const {transcripts} = rehydrateRecordingState(state, [], []);
        this.isRecording_ = false;
        this.sessionData_ = {
          actions: state.actions,
          transcripts: state.transcripts,
          compiledPromptPreview: state.compiledPromptPreview,
        };
        this.transcripts_ = transcripts;
        this.mesResponse_ = '';
      } else {
        this.isRecording_ = false;
        this.sessionData_ = null;
        this.transcripts_ = [];
        this.mesResponse_ = '';
      }
    } catch (e) {
      if (this.isConnected) {
        console.error('Failed to get skill recording state:', e);
      }
    } finally {
      if (sessionId === this.recordingSessionId_) {
        this.isRehydrating_ = false;
        this.pendingTranscripts_ = [];
      }
    }
  }

  private finalizeSession_(data: SkillRecordingSessionData) {
    ++this.compileRequestId_;
    this.isCompiling_ = false;
    this.mesResponse_ = '';
    this.sessionData_ = data;
    const {transcripts} = rehydrateRecordingState(
        {
          isRecording: false,
          actions: data.actions,
          transcripts: data.transcripts,
          compiledPromptPreview: data.compiledPromptPreview,
        },
        [], []);
    this.transcripts_ = transcripts;
    this.isRecording_ = false;
  }

  protected onStartRecordingClick_() {
    if (!this.recordReplayEnabled_ || this.isRecording_ || this.isCompiling_) {
      return;
    }

    browserProxyFactory.getInstance().handler.startSkillRecording();
  }

  protected onStopRecordingClick_() {
    if (!this.recordReplayEnabled_ || !this.isRecording_) {
      return;
    }

    browserProxyFactory.getInstance().handler.stopSkillRecording();
  }

  protected hasRecordedArtifacts_(): boolean {
    return hasRecordedArtifacts(
        this.isRecording_, this.sessionData_, this.transcripts_);
  }

  protected formatTimestamp_(timestamp: TimeDelta|null): string {
    return formatTimestamp(timestamp);
  }

  protected getSafeScreenshotDataUrl_(screenshotDataUrl: string|null):
      string|null {
    return getSafeScreenshotDataUrl(screenshotDataUrl);
  }

  protected async onCreateSkillClick_() {
    if (!this.hasRecordedArtifacts_() || this.isCompiling_) {
      return;
    }

    const requestId = ++this.compileRequestId_;
    this.isCompiling_ = true;
    this.mesResponse_ = '';
    try {
      const {skillInstructions} = await browserProxyFactory.getInstance()
                                      .handler.generateSkillFromRecording();
      if (requestId !== this.compileRequestId_) {
        return;
      }
      this.mesResponse_ = skillInstructions || NO_MES_RESPONSE_TEXT;
    } catch (e) {
      if (requestId !== this.compileRequestId_) {
        return;
      }
      console.error('Failed to generate skill from recording:', e);
      this.mesResponse_ = NO_MES_RESPONSE_TEXT;
    } finally {
      if (requestId === this.compileRequestId_) {
        this.isCompiling_ = false;
      }
    }
  }

  protected onExportToZipClick_() {
    if (!this.hasRecordedArtifacts_() || !this.sessionData_) {
      return;
    }

    const zipData = buildRecordingExportZip(
        this.sessionData_, this.transcripts_, this.mesResponse_);
    const blob = new Blob([zipData], {type: 'application/zip'});
    const url = URL.createObjectURL(blob);

    const a = document.createElement('a');
    a.href = url;
    a.download = buildRecordingExportFilename(
        this.sessionData_, this.transcripts_, this.mesResponse_);
    document.body.appendChild(a);
    a.click();
    document.body.removeChild(a);
    URL.revokeObjectURL(url);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'record-replay': RecordReplayElement;
  }
}

customElements.define(RecordReplayElement.is, RecordReplayElement);
