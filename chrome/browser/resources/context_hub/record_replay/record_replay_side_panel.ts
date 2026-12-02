// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';
import '../icons.html.js';

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {TimeDelta} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {browserProxyFactory} from '../context_hub.mojom-webui.js';
import type {SkillRecordingAction, SkillRecordingSessionData} from '../context_hub.mojom-webui.js';

import {getCss} from './record_replay_side_panel.css.js';
import {getHtml} from './record_replay_side_panel.html.js';
import {applyActionUpdate, applyTranscriptUpdate, getSafeScreenshotDataUrl, isRecordReplayEnabled, rehydrateRecordingState} from './record_replay_utils.js';
import type {LiveActionEntry, TranscriptEntry} from './record_replay_utils.js';

const AUTO_SCROLL_THRESHOLD_PX = 48;

interface RenderedStep {
  index: number;
  description: string;
  screenshotDataUrl: string|null;
  isCurrent: boolean;
  isOpen: boolean;
  isLoadingScreenshot: boolean;
  hasScreenshotContent: boolean;
  transcriptText: string;
  hasTranscript: boolean;
}

export class RecordReplaySidePanelElement extends CrLitElement {
  static get is() {
    return 'record-replay-side-panel';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      collapsedStepIndices_: {type: Object, state: true},
      isRecording_: {type: Boolean, state: true},
      liveActions_: {type: Array, state: true},
      preStepTranscriptText_: {type: String, state: true},
      renderedSteps_: {type: Array, state: true},
      stepsCollapsed_: {type: Boolean, state: true},
      transcripts_: {type: Array, state: true},
    };
  }

  private accessor collapsedStepIndices_: Set<number> = new Set();
  protected accessor isRecording_: boolean = false;
  private accessor liveActions_: LiveActionEntry[] = [];
  protected accessor preStepTranscriptText_: string = '';
  protected accessor renderedSteps_: RenderedStep[] = [];
  protected accessor stepsCollapsed_: boolean = false;
  private accessor transcripts_: TranscriptEntry[] = [];

  // True while the initial `getSkillRecordingState()` fetch is in flight so
  // live action/transcript updates are buffered instead of dropped.
  private isRehydrating_: boolean = false;
  private listenerIds_: number[] = [];
  private pendingActions_: LiveActionEntry[] = [];
  private pendingTranscripts_: TranscriptEntry[] = [];
  protected readonly recordReplayEnabled_: boolean = isRecordReplayEnabled();
  // Generation counter incremented on session transitions and disconnect to
  // invalidate stale in-flight `getSkillRecordingState()` replies.
  private recordingSessionId_: number = 0;

  override connectedCallback() {
    super.connectedCallback();
    if (!this.recordReplayEnabled_) {
      return;
    }
    const callbackRouter = browserProxyFactory.getInstance().callbackRouter;
    this.listenerIds_.push(
        callbackRouter.onSkillRecordingStarted.addListener(() => {
          this.resetForNewSession_();
        }),
        callbackRouter.onSkillRecordingActionUpdated.addListener(
            (actionIndex: number, action: SkillRecordingAction) => {
              if (this.isRehydrating_) {
                this.pendingActions_ =
                    applyActionUpdate(this.pendingActions_, actionIndex, action);
                return;
              }
              if (!this.isRecording_) {
                return;
              }
              const wasNearBottom = this.isNearBottom_();
              const prevLength = this.liveActions_.length;
              const nextActions =
                  applyActionUpdate(this.liveActions_, actionIndex, action);
              if (nextActions === this.liveActions_) {
                return;
              }
              this.liveActions_ = nextActions;
              if (nextActions.length > prevLength && wasNearBottom) {
                void this.scrollToBottom_();
              }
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
              const wasNearBottom = this.isNearBottom_();
              const nextTranscripts = applyTranscriptUpdate(
                  this.transcripts_, this.liveActions_, text, timestamp,
                  isFinal);
              if (nextTranscripts === this.transcripts_) {
                return;
              }
              this.transcripts_ = nextTranscripts;
              if (wasNearBottom) {
                void this.scrollToBottom_();
              }
            }),
        callbackRouter.onSkillRecordingStopped.addListener(
            (data: SkillRecordingSessionData) => {
              ++this.recordingSessionId_;
              this.isRehydrating_ = false;
              this.pendingActions_ = [];
              this.pendingTranscripts_ = [];
              this.finalizeSession_(data);
            }));
    void this.rehydrateRecordingState_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    ++this.recordingSessionId_;
    this.isRecording_ = false;
    this.isRehydrating_ = false;
    this.pendingActions_ = [];
    this.pendingTranscripts_ = [];
    this.listenerIds_.forEach(id => {
      browserProxyFactory.getInstance().callbackRouter.removeListener(id);
    });
    this.listenerIds_ = [];
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('liveActions_') ||
        changedPrivateProperties.has('transcripts_')) {
      this.preStepTranscriptText_ = this.computePreStepTranscriptText_();
    }

    if (changedPrivateProperties.has('collapsedStepIndices_') ||
        changedPrivateProperties.has('isRecording_') ||
        changedPrivateProperties.has('liveActions_') ||
        changedPrivateProperties.has('transcripts_')) {
      this.renderedSteps_ = this.computeRenderedSteps_();
    }
  }

  private async rehydrateRecordingState_() {
    const sessionId = this.recordingSessionId_;
    this.isRehydrating_ = true;
    this.pendingActions_ = [];
    this.pendingTranscripts_ = [];
    try {
      const {state} = await browserProxyFactory.getInstance()
                          .handler.getSkillRecordingState();
      if (!this.isConnected || sessionId !== this.recordingSessionId_) {
        return;
      }
      if (state.isRecording) {
        const {liveActions, transcripts} = rehydrateRecordingState(
            state, this.pendingActions_, this.pendingTranscripts_);
        this.isRecording_ = true;
        this.liveActions_ = liveActions;
        this.transcripts_ = transcripts;
        this.collapsedStepIndices_ = new Set();
        if (liveActions.length > 0 || transcripts.length > 0) {
          void this.scrollToBottom_();
        }
      } else if (state.actions.length > 0 || state.transcripts.length > 0) {
        const {liveActions, transcripts} =
            rehydrateRecordingState(state, [], []);
        this.isRecording_ = false;
        this.liveActions_ = liveActions;
        this.transcripts_ = transcripts;
        this.collapsedStepIndices_ = new Set();
        void this.scrollToBottom_();
      } else {
        this.isRecording_ = false;
        this.liveActions_ = [];
        this.transcripts_ = [];
        this.collapsedStepIndices_ = new Set();
      }
    } catch (e) {
      if (this.isConnected) {
        console.error('Failed to get skill recording state:', e);
      }
    } finally {
      if (sessionId === this.recordingSessionId_) {
        this.isRehydrating_ = false;
        this.pendingActions_ = [];
        this.pendingTranscripts_ = [];
      }
    }
  }

  private resetForNewSession_() {
    ++this.recordingSessionId_;
    this.isRehydrating_ = false;
    this.pendingActions_ = [];
    this.pendingTranscripts_ = [];
    this.isRecording_ = true;
    this.liveActions_ = [];
    this.transcripts_ = [];
    this.stepsCollapsed_ = false;
    this.collapsedStepIndices_ = new Set();
  }

  private finalizeSession_(data: SkillRecordingSessionData) {
    const {liveActions, transcripts} = rehydrateRecordingState(
        {
          isRecording: false,
          actions: data.actions,
          transcripts: data.transcripts,
          compiledPromptPreview: data.compiledPromptPreview,
        },
        [], []);
    this.liveActions_ = liveActions;
    this.transcripts_ = transcripts;
    this.isRecording_ = false;
  }

  protected onStartRecordingClick_() {
    if (!this.recordReplayEnabled_ || this.isRecording_) {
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

  protected onRecordToggleClick_() {
    if (this.isRecording_) {
      this.onStopRecordingClick_();
    } else {
      this.onStartRecordingClick_();
    }
  }

  protected onCloseSidePanelClick_() {
    if (!this.recordReplayEnabled_) {
      return;
    }

    browserProxyFactory.getInstance().handler.closeRecordReplaySidePanel();
  }

  protected onToggleStepsClick_() {
    this.stepsCollapsed_ = !this.stepsCollapsed_;
  }

  protected onStepToggleClick_(e: Event) {
    const target = e.currentTarget as HTMLElement;
    const rawIndex = target.dataset['index'];
    if (!rawIndex) {
      return;
    }
    const idx = Number(rawIndex);
    if (!Number.isInteger(idx) || idx < 0) {
      return;
    }
    const next = new Set(this.collapsedStepIndices_);
    if (next.has(idx)) {
      next.delete(idx);
    } else {
      next.add(idx);
    }
    this.collapsedStepIndices_ = next;
  }

  protected hasRecordedContent_(): boolean {
    return this.renderedSteps_.length > 0 ||
        this.preStepTranscriptText_.length > 0;
  }

  protected getWorklogHeaderLabel_(): string {
    if (this.isRecording_) {
      return 'Observing your actions';
    }
    if (!this.hasRecordedContent_()) {
      return 'Ready to observe';
    }
    const count = this.renderedSteps_.length;
    if (count === 0) {
      return 'Observed voice instructions';
    }
    return `Observed ${count} ${count === 1 ? 'step' : 'steps'}`;
  }

  private computePreStepTranscriptText_(): string {
    if (this.transcripts_.length === 0) {
      return '';
    }
    const firstActionIndex = this.liveActions_.length > 0 ?
        this.liveActions_[0]!.actionIndex :
        Infinity;
    return this.transcripts_.filter(item => item.stepIndex < firstActionIndex)
        .map(item => item.text.trim())
        .filter(Boolean)
        .join(' ');
  }

  private computeRenderedSteps_(): RenderedStep[] {
    if (this.liveActions_.length === 0) {
      return [];
    }
    const transcriptsByStep = new Map<number, string[]>();
    for (const item of this.transcripts_) {
      const trimmed = item.text.trim();
      if (!trimmed) {
        continue;
      }
      const list = transcriptsByStep.get(item.stepIndex);
      if (list) {
        list.push(trimmed);
      } else {
        transcriptsByStep.set(item.stepIndex, [trimmed]);
      }
    }
    return this.liveActions_.map(({actionIndex, action}, pos) => {
      const transcriptText =
          (transcriptsByStep.get(actionIndex) ?? []).join(' ');
      const screenshotDataUrl =
          getSafeScreenshotDataUrl(action.screenshotDataUrl);
      const isLoadingScreenshot =
          !screenshotDataUrl && this.isRecording_ && action.isLoadingScreenshot;
      return {
        index: actionIndex,
        description: action.description,
        screenshotDataUrl,
        isCurrent: this.isRecording_ && pos === this.liveActions_.length - 1,
        isOpen: !this.collapsedStepIndices_.has(actionIndex),
        isLoadingScreenshot,
        hasScreenshotContent: Boolean(screenshotDataUrl) || isLoadingScreenshot,
        transcriptText,
        hasTranscript: transcriptText.length > 0,
      };
    });
  }

  private isNearBottom_(): boolean {
    const feed = this.shadowRoot.querySelector<HTMLElement>('#live-feed');
    if (!feed) {
      return true;
    }
    return feed.scrollHeight - feed.scrollTop - feed.clientHeight <=
        AUTO_SCROLL_THRESHOLD_PX;
  }

  private async scrollToBottom_() {
    await this.updateComplete;
    if (!this.isConnected) {
      return;
    }
    const feed = this.shadowRoot.querySelector<HTMLElement>('#live-feed');
    if (feed) {
      feed.scrollTop = feed.scrollHeight;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'record-replay-side-panel': RecordReplaySidePanelElement;
  }
}

customElements.define(
    RecordReplaySidePanelElement.is, RecordReplaySidePanelElement);
