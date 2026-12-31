// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import './composebox_submit.js';

import {AudioProcessor} from '//resources/cr_components/search/audio_processor.service.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {PageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {Size} from '//resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';

import {getLoadTimeBoolean, recordEnumerationValue, SubmitButtonIconType} from './common.js';
import type {PageHandlerRemote} from './composebox.mojom-webui.js';
import {ComposeboxProxyImpl} from './composebox_proxy.js';
import {getCss} from './composebox_voice_search.css.js';
import {getHtml} from './composebox_voice_search.html.js';
import {WindowProxy} from './window_proxy.js';

export interface VoicePermissionPromptState {
  isOpened: boolean;
  height: number;
  width: number;
}

/**
 * Threshold for considering an interim speech transcript result as "confident
 * enough". The more confident the API is about a transcript, the higher the
 * confidence (number between 0 and 1).
 */
const RECOGNITION_CONFIDENCE_THRESHOLD: number = 0.7;

/**
 * Time in milliseconds to wait before automatically closing the UI after a
 * NO_MATCH error occurs (when the error timer is enabled).
 */
const ERROR_TIMEOUT_LONG_MS: number = 24000;

/**
 * Time in milliseconds to wait before automatically closing the UI after a non
 * NO_MATCH error occurs (when the error timer is enabled).
 */
const ERROR_TIMEOUT_SHORT_MS: number = 9000;

/**
 * Minimum and maximum number of visible transcript lines before scrolling in
 * audio-wave mode (see `:host([audio-wave-enabled]) #input` in
 * `composebox_voice_search.css`).
 */
const MIN_TRANSCRIPT_LINES: number = 1;
const MAX_TRANSCRIPT_LINES: number = 7;

/**
 * Top padding and line height in pixels of `#input` in audio-wave mode, used to
 * compute the number of rendered transcript lines from `scrollHeight` (see
 * `:host([audio-wave-enabled]) #input` in `composebox_voice_search.css`).
 */
const TRANSCRIPT_TOP_PADDING_PX: number = 20;
const TRANSCRIPT_LINE_HEIGHT_PX: number = 24;

// The set of controller states.
enum State {
  // Initial state before voice recognition has been set up.
  UNINITIALIZED = -1,
  // Indicates that speech recognition has started, but no audio has yet
  // been captured.
  STARTED = 0,
  // Indicates that audio is being captured by the Web Speech API, but no
  // speech has yet been recognized. UI indicates that audio is being captured.
  AUDIO_RECEIVED = 1,
  // Indicates that speech has been recognized by the Web Speech API, but no
  // resulting transcripts have yet been received back. UI indicates that audio
  // is being captured and is pulsating audio button.
  SPEECH_RECEIVED = 2,
  // Indicates speech has been successfully recognized and text transcripts have
  // been reported back. UI indicates that audio is being captured and is
  // displaying transcripts received so far.
  RESULT_RECEIVED = 3,
  // Indicates that speech recognition has failed due to an error (or a no match
  // error) being received from the Web Speech API. A timeout may have occurred
  // as well. UI displays the error message.
  ERROR_RECEIVED = 4,
  // Indicates speech recognition has received a final search query but the UI
  // has not yet redirected. The UI is displaying the final query.
  RESULT_FINAL = 5,
}

export enum VoiceSearchError {
  ABORTED = 0,
  AUDIO_CAPTURE = 1,
  BAD_GRAMMAR = 2,
  LANGUAGE_NOT_SUPPORTED = 3,
  NETWORK = 4,
  NO_MATCH = 5,
  NO_SPEECH = 6,
  NOT_ALLOWED = 7,
  OTHER = 8,
  SERVICE_NOT_ALLOWED = 9,
  MAX_VALUE = SERVICE_NOT_ALLOWED,
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
export enum VoiceSearchAction {
  ACTIVATED_BY_ICON = 0,
  ACTIVATED_BY_KEYBOARD = 1,
  // CLOSED_OVERLAY = 2, // Obsolete, replaced by CANCELED_BY_USER
  QUERY_SUBMITTED = 3,
  SUPPORT_LINK_CLICKED = 4,
  RETRY_BY_TRY_AGAIN_CLICKED = 5,
  // TRY_AGAIN_MIC_BUTTON = 6, // Obsolete. Deprecated as of 09/2022.
  STOP_BUTTON_CLICKED = 7,
  RESUME_BUTTON_CLICKED = 8,
  ERROR_NON_CANCELING = 9,
  ERROR_CANCELING = 10,
  CANCELED_BY_USER = 11,
  MAX_VALUE = CANCELED_BY_USER,
}

export enum VoiceSearchMetricType {
  ACTION = 'Action',
  ERROR = 'Errors',
}

export enum VoiceSearchQuerySource {
  NTP_REALBOX = 0,
  NTP_COMPOSEBOX = 1,
  OMNIBOX_COMPOSEBOX = 2,
  NEXTBOX_COMPOSEBOX = 3,
  MAX_VALUE = NEXTBOX_COMPOSEBOX,
}

function toError(webkitError: string): VoiceSearchError {
  switch (webkitError) {
    case 'aborted':
      return VoiceSearchError.ABORTED;
    case 'audio-capture':
      return VoiceSearchError.AUDIO_CAPTURE;
    case 'language-not-supported':
      return VoiceSearchError.LANGUAGE_NOT_SUPPORTED;
    case 'network':
      return VoiceSearchError.NETWORK;
    case 'no-speech':
      return VoiceSearchError.NO_SPEECH;
    case 'not-allowed':
      return VoiceSearchError.NOT_ALLOWED;
    case 'service-not-allowed':
      return VoiceSearchError.SERVICE_NOT_ALLOWED;
    case 'bad-grammar':
      return VoiceSearchError.BAD_GRAMMAR;
    default:
      return VoiceSearchError.OTHER;
  }
}

// Recognitions that this component aborted itself (to submit, cancel, time
// out, disconnect, or hand the microphone to another instance). This is used
// to ignore Chrome's duplicate echo of the component's abort calls, as Chrome
// answers abort() on a live session with an 'aborted' error event. Keyed by
// recognition because the echo goes to the recognition's owner, which is not
// always the caller (see start()).
const selfAbortedRecognitions = new WeakSet<SpeechRecognition>();

function abortRecognition(recognition: SpeechRecognition) {
  selfAbortedRecognitions.add(recognition);
  recognition.abort();
}

/**
 * Maximum number of times in a row that Android speech recognition is
 * restarted without receiving any result in between (see
 * `androidContinuousRecognitionEnabled`). Needed to avoid restarting
 * constantly (an infinite loop) if the recognizer keeps ending right away.
 */
const MAX_ANDROID_RESTARTS_WITHOUT_RESULT: number = 5;

// Scripts that are written without spaces between words.
const NO_SPACE_SCRIPTS =
    ['Han', 'Hiragana', 'Katakana', 'Thai', 'Lao', 'Khmer', 'Myanmar']
        .map(script => `\\p{Script=${script}}`)
        .join('');
const NO_SPACE_SCRIPT_END = new RegExp(`[${NO_SPACE_SCRIPTS}]$`, 'u');
const NO_SPACE_SCRIPT_START = new RegExp(`^[${NO_SPACE_SCRIPTS}]`, 'u');

/**
 * Joins the transcripts of two consecutive speech recognition sessions. Adds a
 * space in between, unless there already is whitespace at the boundary or the
 * boundary is in a script that is written without spaces (e.g. Chinese).
 */
function joinTranscripts(previous: string, next: string): string {
  if (!previous || !next || /\s$/.test(previous) || /^\s/.test(next) ||
      NO_SPACE_SCRIPT_END.test(previous) || NO_SPACE_SCRIPT_START.test(next)) {
    return previous + next;
  }
  return `${previous} ${next}`;
}

const ComposeboxVoiceSearchElementBase = I18nMixinLit(CrLitElement);

export class ComposeboxVoiceSearchElement extends
    ComposeboxVoiceSearchElementBase {
  static get is() {
    return 'cr-composebox-voice-search';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      audioWaveEnabled: {
        type: Boolean,
        reflect: true,
      },
      helperTextEnabled: {type: Boolean},
      submitStopButtonsEnabled: {type: Boolean},
      liveTranscriptEnabled: {
        type: Boolean,
        reflect: true,
      },
      pageCallbackRouter: {type: Object},
      metricSource: {type: String},
      transcript_: {type: String},
      listeningPlaceholder_: {type: String},
      state_: {type: Number},
      finalResult_: {type: String},
      interimResult_: {type: String},
      errorMessage_: {type: String},
      error_: {type: Number},
      detailsUrl_: {type: String},
      detailedError: {type: Number},
      hasErrorTimer: {type: Boolean},
      hasMultilineTranscript: {
        type: Boolean,
        reflect: true,
      },
      transcriptLines: {
        type: Number,
        notify: true,
        reflect: true,
      },
      isPermissionPromptOpen: {
        type: Boolean,
        reflect: true,
      },
      submitButtonIconType: {type: String},
      /**
       * Determines whether to automatically submit the query upon receiving a
       * final speech recognition result. When disabled, it will instead close
       * the voice search and populate the searchbox with the transcribed text.
       */
      autosubmitEnabled: {type: Boolean},
      /**
       * Controls the `continuous` parameter of the Webkit Speech API. When
       * enabled, the API dynamically determines when to stop listening based on
       * speech patterns. If this is enabled, `idleTimeout` is ignored.
       */
      dynamicTimeoutEnabled: {type: Boolean},
      /**
       * Maximum number of characters recognized before force-submitting a
       * query. Includes characters of non-confident recognition transcripts.
       */
      queryLengthLimit: {type: Number},
      /**
       * Time in milliseconds to wait before closing the UI if no interaction
       * has occurred since start, OR last word spoken. The default
       * value matches the Google3 AIM implementation. If
       * `dynamicTimeoutEnabled` is set, then this number is ignored.
       */
      idleTimeout: {type: Number},
      /**
       * Time in milliseconds to wait before closing the UI if no speech
       * has been detected at all since start, or trailing silence for
       * manual submit mode. If undefined, falls back to `idleTimeout`.
       */
      manualSubmitIdleTimeout: {type: Number},
      /**
       * When enabled, recognition is restarted, so that like on desktop the
       * idle timeout or the user decides when voice search ends. Ignored if
       * `dynamicTimeoutEnabled` is set.
       */
      androidContinuousRecognitionEnabled: {type: Boolean},
      /**
       * Whether voice search was activated by a keyboard shortcut.
       */
      activatedByKeyboard: {type: Boolean},
    };
  }

  // Shared statically to coordinate the singleton SpeechRecognition service
  // across element instances (which are destroyed/recreated on toggle) and
  // prevent InvalidStateError crashes on rapid restarts.
  private static activeRecognition_: SpeechRecognition|null = null;
  private static pendingStartInstance_: ComposeboxVoiceSearchElement|null =
      null;

  accessor activatedByKeyboard: boolean = false;
  accessor androidContinuousRecognitionEnabled: boolean = false;
  accessor audioWaveEnabled: boolean = false;
  accessor autosubmitEnabled: boolean = false;
  accessor detailedError: VoiceSearchError|null = null;
  accessor dynamicTimeoutEnabled: boolean = false;
  accessor hasErrorTimer: boolean = false;
  accessor hasMultilineTranscript: boolean = false;
  accessor helperTextEnabled: boolean = false;
  accessor idleTimeout: number = 3000;
  accessor isPermissionPromptOpen: boolean = false;
  accessor liveTranscriptEnabled: boolean = true;
  accessor manualSubmitIdleTimeout: number|undefined = undefined;
  accessor metricSource: string = '';
  accessor transcriptLines: number = MIN_TRANSCRIPT_LINES;
  // Accept page callback router attribute asynchronously, so that the parent
  // and voice search component can share the same mojo connection and source of
  // truth (to avoid race conditions).
  accessor pageCallbackRouter: PageCallbackRouter|null = null;
  accessor queryLengthLimit: number|undefined = undefined;
  accessor submitButtonIconType: SubmitButtonIconType =
      SubmitButtonIconType.FORWARD;
  accessor submitStopButtonsEnabled: boolean = false;

  protected accessor detailsUrl_: string =
      `https://support.google.com/chrome/?p=ui_voice_search&hl=${
          window.navigator.language}`;
  protected accessor errorMessage_: string = '';
  protected accessor listeningPlaceholder_: string =
      loadTimeData.getString('voiceListening');
  protected accessor transcript_: string = '';
  private accessor error_: VoiceSearchError|null = null;
  private accessor finalResult_: string = '';
  private accessor interimResult_: string = '';
  private accessor state_: State = State.UNINITIALIZED;

  // True when `webkitSpeechRecognition` is backed by Android's
  // `SpeechRecognitionImpl`, which owns the microphone itself and reports
  // cumulative result snapshots.
  private readonly androidSpeechRecognition_: boolean =
      getLoadTimeBoolean('androidSpeechRecognition', false);
  // The transcript recognized before the latest Android recognition restart
  // (see `androidContinuousRecognitionEnabled`).
  private androidPreviousTranscript_: string = '';
  // How many times in a row Android recognition was restarted without any
  // result. Needed to avoid restarting constantly (an infinite loop) if the
  // recognizer keeps ending right away.
  private androidRestartsWithoutResult_: number = 0;
  private blurTimeoutId_: number|null = null;
  private listenerIds_: number[] = [];
  private readonly pageHandler_: PageHandlerRemote =
      ComposeboxProxyImpl.getInstance().handler;
  private readonly searchboxHandler_: SearchboxPageHandlerRemote =
      ComposeboxProxyImpl.getInstance().searchboxHandler;
  private timerId_: number|null = null;
  private readonly voiceRecognition_: SpeechRecognition;
  private readonly onOutsideInteraction_ = (e: Event) => {
    if (e.type === 'pointerdown') {
      const host = this.getRootNode() instanceof ShadowRoot ?
          (this.getRootNode() as ShadowRoot).host :
          null;
      if (e.composedPath().includes(this) ||
          (host && e.composedPath().includes(host))) {
        return;
      }
      this.onStopClick_();
      return;
    }

    if (e.type === 'blur') {
      // Ignore blur when a permission prompt is open (focus moved to the
      // prompt) or when an error is already displayed (`State.ERROR_RECEIVED`,
      // so losing focus does not call `onStopClick_()` / record
      // `STOP_BUTTON_CLICKED`).
      if (this.isPermissionPromptOpen || this.state_ === State.ERROR_RECEIVED) {
        return;
      }

      // Add a timeout before calling `stop()`. This gives a small delay for
      // `onVoicePermissionPromptChanged_` to run after any setup lag
      // (~15ms). This way, it is certain that this blur event is not due to
      // a permission prompt popping up.
      this.blurTimeoutId_ = WindowProxy.getInstance().setTimeout(() => {
        if (!this.isPermissionPromptOpen &&
            this.state_ !== State.ERROR_RECEIVED) {
          this.onStopClick_();
        }
        this.blurTimeoutId_ = null;
      }, 100);
    }
  };
  private readonly onKeyDown_ = (e: KeyboardEvent) => {
    if (e.key === 'Escape') {
      if (this.isPermissionPromptOpen) {
        return;
      }
      e.preventDefault();
      e.stopPropagation();
      if (this.isInError_()) {
        this.onCloseClick_();
      } else {
        this.onStopClick_();
      }
    }
  };

  constructor() {
    super();
    this.voiceRecognition_ =
        WindowProxy.getInstance().createSpeechRecognition();
    this.voiceRecognition_.interimResults = true;
    this.voiceRecognition_.lang = window.navigator.language;
    this.voiceRecognition_.onresult = this.onResult_.bind(this);
    this.voiceRecognition_.onend = this.onEnd_.bind(this);
    this.voiceRecognition_.onaudiostart = this.onAudioStart_.bind(this);
    this.voiceRecognition_.onspeechstart = this.onSpeechStart_.bind(this);
    this.voiceRecognition_.onerror = (e) => {
      const error = toError(e.error);
      if (error === VoiceSearchError.NO_SPEECH &&
          this.isAndroidContinuousRecognition_()) {
        // Android ends its session with this error when it hears no speech for
        // a while. Like for any other session end, `onEnd_()` then decides
        // whether voice search keeps listening.
        return;
      }
      this.onError_(error);
    };
    this.voiceRecognition_.onnomatch = () => {
      if (this.isAndroidContinuousRecognition_()) {
        // Same as for no-speech, when Android hears no recognizable speech.
        return;
      }
      this.onError_(VoiceSearchError.NO_MATCH);
    };
  }

  override connectedCallback() {
    super.connectedCallback();
    AudioProcessor.setSimulate(this.androidSpeechRecognition_);
    this.attachPageCallbackListeners_();
    if (!this.metricSource) {
      this.searchboxHandler_.getPageClassification().then(({metricSource}) => {
        this.metricSource = metricSource || '';
      });
    }
  }

  override disconnectedCallback() {
    this.detachPageCallbackListeners_();
    this.removeOutsideListeners_();
    if (ComposeboxVoiceSearchElement.pendingStartInstance_ === this) {
      ComposeboxVoiceSearchElement.pendingStartInstance_ = null;
    }
    if (this.androidSpeechRecognition_) {
      AudioProcessor.resetExternalLevel();
    }
    abortRecognition(this.voiceRecognition_);
    super.disconnectedCallback();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if ((changedPrivateProperties.has('transcript_') ||
         changedProperties.has('audioWaveEnabled') ||
         changedProperties.has('liveTranscriptEnabled')) &&
        (!this.audioWaveEnabled || !this.liveTranscriptEnabled ||
         !this.transcript_)) {
      this.transcriptLines = MIN_TRANSCRIPT_LINES;
      this.hasMultilineTranscript = false;
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    // When `pageCallbackRouter` is set or replaced by the parent, (re-)attach
    // listeners for the callback router.
    if (changedProperties.has('pageCallbackRouter')) {
      const prevRouter = changedProperties.get('pageCallbackRouter');
      if (prevRouter && this.listenerIds_.length > 0) {
        for (const id of this.listenerIds_) {
          assert(prevRouter.removeListener(id));
        }
        this.listenerIds_ = [];
      }
      this.attachPageCallbackListeners_();
    }
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if ((changedPrivateProperties.has('transcript_') ||
         changedProperties.has('audioWaveEnabled') ||
         changedProperties.has('liveTranscriptEnabled')) &&
        this.audioWaveEnabled && this.liveTranscriptEnabled &&
        this.transcript_) {
      const input = this.shadowRoot.querySelector<HTMLElement>('#input');
      if (input) {
        input.scrollTop = input.scrollHeight;
        const lines = Math.min(
            MAX_TRANSCRIPT_LINES,
            Math.max(
                MIN_TRANSCRIPT_LINES,
                Math.round(
                    (input.scrollHeight - TRANSCRIPT_TOP_PADDING_PX) /
                    TRANSCRIPT_LINE_HEIGHT_PX)));
        this.transcriptLines = lines;
        this.hasMultilineTranscript = lines > MIN_TRANSCRIPT_LINES;
      }
    }
  }

  protected isInError_(): boolean {
    return !!this.errorMessage_;
  }

  start() {
    if (this.state_ !== State.UNINITIALIZED &&
        this.state_ !== State.ERROR_RECEIVED) {
      return;
    }
    if (ComposeboxVoiceSearchElement.activeRecognition_ !== null) {
      ComposeboxVoiceSearchElement.pendingStartInstance_ = this;
      abortRecognition(ComposeboxVoiceSearchElement.activeRecognition_);
      return;
    }
    this.resetState_();
    // If continuous is false, then speech webkit determines when to end, and
    // there is no manual set timeout.
    this.voiceRecognition_.continuous = !this.dynamicTimeoutEnabled;
    // Any earlier session of this recognition has ended by now (onEnd_ clears
    // activeRecognition_, and Chrome sends 'end' after the 'aborted' echo), so
    // aborts from here on are not ours.
    selfAbortedRecognitions.delete(this.voiceRecognition_);
    this.voiceRecognition_.start();
    ComposeboxVoiceSearchElement.activeRecognition_ = this.voiceRecognition_;
    this.state_ = State.STARTED;
    this.resetIdleTimer_();
    this.recordMetric_(
        VoiceSearchMetricType.ACTION,
        this.activatedByKeyboard ? VoiceSearchAction.ACTIVATED_BY_KEYBOARD :
                                   VoiceSearchAction.ACTIVATED_BY_ICON,
        VoiceSearchAction.MAX_VALUE + 1);
    this.addOutsideListeners_();
  }

  /**
   * Adds global listeners to close voice search on outside interactions.
   * `pointerdown` captures clicks on flat DOMs (e.g., NTP).
   * `blur` captures clicks inside isolated webviews (e.g., Contextual Tasks
   * `#threadFrame`) which steal focus but do not bubble click events.
   * `keydown` captures Escape key to stop voice search.
   */
  private addOutsideListeners_() {
    document.addEventListener('keydown', this.onKeyDown_, true);
    WindowProxy.getInstance().setTimeout(() => {
      document.addEventListener('pointerdown', this.onOutsideInteraction_);
      window.addEventListener('blur', this.onOutsideInteraction_);
    }, 0);
  }

  private removeOutsideListeners_() {
    document.removeEventListener('pointerdown', this.onOutsideInteraction_);
    document.removeEventListener('keydown', this.onKeyDown_, true);
    window.removeEventListener('blur', this.onOutsideInteraction_);
  }


  protected onStopClick_(e?: Event) {
    if (e) {
      e.preventDefault();
      e.stopPropagation();
    }
    this.state_ = State.RESULT_FINAL;
    this.fire('recording-stopped', this.transcript_);
    this.recordMetric_(
        VoiceSearchMetricType.ACTION, VoiceSearchAction.STOP_BUTTON_CLICKED,
        VoiceSearchAction.MAX_VALUE + 1);
    this.voiceRecognition_.stop();
    this.voiceModeEndCleanup_();
  }

  private onVoicePermissionPromptChanged_(isOpened: boolean, promptSize: Size) {
    // Track the state for the blur event handler to ignore if
    // permission prompt open.
    this.isPermissionPromptOpen = isOpened;

    // If the prompt just opened, cancel any pending closure triggered by a
    // premature blur event.
    if (isOpened && this.blurTimeoutId_) {
      WindowProxy.getInstance().clearTimeout(this.blurTimeoutId_);
      this.blurTimeoutId_ = null;
    }
    // Fire event so `composebox_mixin.ts` knows to hide voice animation when
    // `isOpened`=`true`. `composebox_mixin.ts` will fire another event if
    // conditions are met so `omnibox_composebox.ts` (omnibox popup) can resize
    // to be at least as big as the permission prompt if needed. This voice
    // component does not control any resizing or hiding:
    const event = new CustomEvent<VoicePermissionPromptState>(
        'voice-permission-changed', {
          bubbles: true,
          cancelable: true,
          composed: true,
          detail: {
            isOpened,
            height: promptSize.height,
            width: promptSize.width,
          },
        });
    this.dispatchEvent(event);
    assert(
        event.defaultPrevented,
        'Host surface must handle voice-permission-changed to resize for PEPC');
    if (isOpened) {
      this.clearTimer_();
    } else if (
        this.state_ >= State.STARTED && this.state_ <= State.RESULT_RECEIVED) {
      // Only restart the idle timer while actively listening so errors (e.g.,
      // permission denied) persist until the user interacts with the UI.
      this.resetIdleTimer_();
    }
  }

  private attachPageCallbackListeners_() {
    if (this.isConnected && this.pageCallbackRouter &&
        this.listenerIds_.length === 0) {
      this.listenerIds_.push(
          this.pageCallbackRouter.onPermissionPromptChanged.addListener(
              this.onVoicePermissionPromptChanged_.bind(this)),
          this.pageCallbackRouter.onSpeechAudioLevelChanged.addListener(
              this.onSpeechAudioLevelChanged_.bind(this)),
      );
    }
  }

  private detachPageCallbackListeners_() {
    if (this.pageCallbackRouter && this.listenerIds_.length > 0) {
      for (const id of this.listenerIds_) {
        assert(this.pageCallbackRouter.removeListener(id));
      }
    }
    this.listenerIds_ = [];
  }

  private isActivelyListening_(): boolean {
    return ComposeboxVoiceSearchElement.activeRecognition_ ===
        this.voiceRecognition_ &&
        this.state_ >= State.STARTED && this.state_ <= State.RESULT_RECEIVED;
  }

  private onSpeechAudioLevelChanged_(level: number) {
    if (this.androidSpeechRecognition_ && this.isActivelyListening_()) {
      AudioProcessor.updateExternalLevel(level);
    }
  }

  private clearTimer_() {
    if (this.timerId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.timerId_);
      this.timerId_ = null;
    }
  }

  private getIdleTimeout_(): number {
    // State enum values < SPEECH_RECEIVED (UNINITIALIZED, STARTED,
    // AUDIO_RECEIVED) indicate that speech has not yet been detected. In this
    // case, wait for manualSubmitIdleTimeout (initial silence timeout) before
    // timing out.
    if (!this.transcript_ && this.state_ < State.SPEECH_RECEIVED) {
      return this.manualSubmitIdleTimeout ?? this.idleTimeout;
    }
    return this.autosubmitEnabled ?
        this.idleTimeout :
        (this.manualSubmitIdleTimeout ?? this.idleTimeout);
  }

  private resetIdleTimer_() {
    WindowProxy.getInstance().clearTimeout(this.timerId_);
    this.timerId_ = WindowProxy.getInstance().setTimeout(
        this.onIdleTimeout_.bind(this), this.getIdleTimeout_());
  }

  protected onSubmitClick_(e: Event) {
    e.preventDefault();
    e.stopPropagation();

    if (!this.transcript_) {
      // Nothing has been recognized yet, so there is nothing to submit. Exit
      // voice search and return to the searchbox, the same as closing it.
      this.onCloseClick_();
      return;
    }
    this.onFinalResult_(this.transcript_, /*forceSubmit=*/ true);
  }

  private onIdleTimeout_() {
    if (this.state_ === State.RESULT_FINAL) {
      // Waiting for query redirect.
      return;
    }
    // If there is text transcribed, process it as final.
    if (this.transcript_) {
      const forceSubmit =
          this.manualSubmitIdleTimeout === undefined || this.autosubmitEnabled;
      this.onFinalResult_(this.transcript_, forceSubmit);
      return;
    }
    this.onError_(VoiceSearchError.NO_SPEECH);
    abortRecognition(this.voiceRecognition_);
  }

  private onAudioStart_() {
    if (this.state_ >= State.AUDIO_RECEIVED) {
      // Audio capture already started, e.g. before Android recognition got
      // restarted, so this is not user activity.
      return;
    }
    this.resetIdleTimer_();
    this.state_ = State.AUDIO_RECEIVED;
  }

  private onSpeechStart_() {
    if (this.state_ >= State.SPEECH_RECEIVED) {
      // Speech was already received, e.g. before Android recognition got
      // restarted. Only results reset the idle timer from here on.
      return;
    }
    this.resetIdleTimer_();
    this.state_ = State.SPEECH_RECEIVED;
    this.fire('speech-received');
  }


  private onResult_(e: SpeechRecognitionEvent) {
    // First reset, in case of early return before second reset
    // (done again to not include time taken to process results in timeout).
    this.resetIdleTimer_();
    switch (this.state_) {
      case State.STARTED:
        // Network bugginess (the onspeechstart packet was lost).
        this.onAudioStart_();
        this.onSpeechStart_();
        break;
      case State.AUDIO_RECEIVED:
        // Network bugginess (the onaudiostart packet was lost).
        this.onSpeechStart_();
        break;
      case State.SPEECH_RECEIVED:
      case State.RESULT_RECEIVED:
        // Normal, expected states for processing results.
        break;
      case State.UNINITIALIZED:
      case State.ERROR_RECEIVED:
      case State.RESULT_FINAL:
        // Not expecting results in any other states.
        return;
      default:
        assertNotReachedCase(this.state_);
    }
    const results = e.results;
    if (results.length === 0) {
      return;
    }

    this.state_ = State.RESULT_RECEIVED;
    this.interimResult_ = '';
    this.finalResult_ = '';
    this.transcript_ = '';

    const speechResult = results[e.resultIndex];
    assert(speechResult);

    if (this.androidSpeechRecognition_) {
      // On Android, `SpeechRecognitionImpl` sends cumulative snapshots of the
      // entire utterance. The last item in `results` represents the current
      // full transcript.
      const latestResultList = results[results.length - 1];
      assert(latestResultList);
      const latestResult = latestResultList[0];
      assert(latestResult);
      // After a restart, the session only reports what was said since then.
      this.transcript_ = joinTranscripts(
          this.androidPreviousTranscript_, latestResult.transcript);
      this.androidRestartsWithoutResult_ = 0;
      this.processSpeechTranscript_(
          latestResult.transcript, latestResult.confidence, /*append=*/ false);
      // `processSpeechTranscript_()` only puts the current session's transcript
      // in `finalResult_` if it's confident (partial results go in
      // `interimResult_`). Like earlier phrases on desktop, what previous
      // sessions recognized counts as final either way.
      this.finalResult_ =
          joinTranscripts(this.androidPreviousTranscript_, this.finalResult_);
    } else {
      // Process interim results based on confidence.
      for (let j = 0; j < results.length; j++) {
        const resultList = results[j];
        assert(resultList);
        const result = resultList[0];  // best guess
        assert(result);

        this.transcript_ += result.transcript;
        this.processSpeechTranscript_(
            result.transcript, result.confidence, /*append=*/ true);
      }
    }
    this.fire('transcript-update', this.transcript_);

    // Once all the work is done (may have delays depending on load), to avoid
    // including that time in the timeout, reset the timer again. This schedules
    // a potential submission of the transcript. Once `this.idleTimeout`
    // timespan has passed, the timeout callback will submit the query.
    this.resetIdleTimer_();

    // Force-stop long queries if queryLengthLimit is not undefined. When
    // Android recognition gets restarted, everything recognized since voice
    // search started counts, including what earlier sessions recognized.
    const queryLength = this.isAndroidContinuousRecognition_() ?
        this.transcript_.length :
        this.interimResult_.length;
    if (this.queryLengthLimit !== undefined &&
        queryLength > this.queryLengthLimit) {
      this.onFinalResult_(this.transcript_);
    }
  }

  private onEnd_() {
    if (ComposeboxVoiceSearchElement.activeRecognition_ ===
        this.voiceRecognition_) {
      ComposeboxVoiceSearchElement.activeRecognition_ = null;
    }

    if (ComposeboxVoiceSearchElement.pendingStartInstance_ !== null) {
      const pending = ComposeboxVoiceSearchElement.pendingStartInstance_;
      ComposeboxVoiceSearchElement.pendingStartInstance_ = null;
      pending.start();
      return;
    }

    // The Android recognizer session ended on its own while voice search is
    // still listening (see `androidContinuousRecognitionEnabled`), so start a
    // new one. Not once voice search is removed or while the page is hidden,
    // as Blink aborts recognition on Android then.
    if (this.isAndroidContinuousRecognition_() && this.isConnected &&
        !document.hidden && this.state_ >= State.AUDIO_RECEIVED &&
        this.state_ <= State.RESULT_RECEIVED) {
      this.restartAndroidRecognition_();
      return;
    }

    switch (this.state_) {
        // If voiceRecognition calls `onEnd_` with the state being anything
        // other than `RESULT_FINAL` or `ERROR_RECEIVED` or `SPEECH_RECEIVED` or
        // `RESULT_RECEIVED`, close out voice search since there was a silent
        // failure with setting up audio or transcription. `RESULT_RECEIVED` is
        // not okay if `continuous` is false since that means that speech webkit
        // is the source of truth for timing out, and it has decided to time out
        // and quit by itself by sending `onend` even though this frontend
        // component is still expecting results.
      case State.STARTED:
        this.onError_(VoiceSearchError.AUDIO_CAPTURE);
        return;
      case State.AUDIO_RECEIVED:
        this.onError_(VoiceSearchError.NO_SPEECH);
        return;
      case State.SPEECH_RECEIVED:
      case State.RESULT_RECEIVED:
        // On Android, 'SpeechRecognitionImpl' always fires 'onEnd' when the
        // utterance finishes. Submit immediately if a transcript is present,
        // unless recognition is meant to continue like on desktop (see
        // `androidContinuousRecognitionEnabled`).
        if (this.androidSpeechRecognition_ &&
            !this.isAndroidContinuousRecognition_() && this.transcript_) {
          this.onFinalResult_(this.transcript_, /*forceSubmit=*/ true);
          return;
        }
        if (this.transcript_) {
          this.onFinalResult_(this.transcript_);
        } else {
          this.onError_(VoiceSearchError.NO_MATCH);
        }
        return;
      case State.UNINITIALIZED:
      case State.ERROR_RECEIVED:
      case State.RESULT_FINAL:
        return;
      default:
        assertNotReachedCase(this.state_);
    }
  }

  // Whether Android speech recognition is restarted when its session ends on
  // its own (see `androidContinuousRecognitionEnabled`).
  private isAndroidContinuousRecognition_(): boolean {
    return this.androidSpeechRecognition_ &&
        this.androidContinuousRecognitionEnabled && !this.dynamicTimeoutEnabled;
  }

  // Starts a new Android recognizer session that continues the current voice
  // search. Keeps the state and the idle timer as is, so that like on desktop,
  // the idle timeout or the user decides when voice search ends.
  private restartAndroidRecognition_() {
    if (this.androidRestartsWithoutResult_ >=
        MAX_ANDROID_RESTARTS_WITHOUT_RESULT) {
      // The recognizer keeps ending without recognizing anything. Stop
      // restarting it and end voice search with an error, without submitting.
      this.onError_(VoiceSearchError.NO_SPEECH);
      return;
    }
    this.androidRestartsWithoutResult_++;
    this.androidPreviousTranscript_ = this.transcript_;
    try {
      this.voiceRecognition_.start();
    } catch {
      // Voice search can't keep listening without a recognizer session.
      this.onError_(VoiceSearchError.OTHER);
      return;
    }
    ComposeboxVoiceSearchElement.activeRecognition_ = this.voiceRecognition_;
  }

  private recordMetric_(
      type: VoiceSearchMetricType, metricEnumValue: number, max: number) {
    if (!this.metricSource) {
      return;
    }

    const metricName = `VoiceSearch.${type}.${this.metricSource}`;
    recordEnumerationValue(metricName, metricEnumValue, max);

    const aggregateMetricName = `VoiceSearch.${type}`;
    recordEnumerationValue(aggregateMetricName, metricEnumValue, max);

    // Record query submission source.
    if (type === VoiceSearchMetricType.ACTION &&
        metricEnumValue === VoiceSearchAction.QUERY_SUBMITTED) {
      let sourceEnum: VoiceSearchQuerySource|null = null;
      if (this.metricSource === 'NTP_REALBOX') {
        sourceEnum = VoiceSearchQuerySource.NTP_REALBOX;
      } else if (this.metricSource === 'NTP_COMPOSEBOX') {
        sourceEnum = VoiceSearchQuerySource.NTP_COMPOSEBOX;
      } else if (
          this.metricSource === 'NTP_OMNIBOX_COMPOSEBOX' ||
          this.metricSource === 'OTHER_OMNIBOX_COMPOSEBOX' ||
          this.metricSource === 'SRP_OMNIBOX_COMPOSEBOX') {
        sourceEnum = VoiceSearchQuerySource.OMNIBOX_COMPOSEBOX;
      } else if (this.metricSource === 'CO_BROWSING_COMPOSEBOX') {
        sourceEnum = VoiceSearchQuerySource.NEXTBOX_COMPOSEBOX;
      }
      if (sourceEnum !== null) {
        recordEnumerationValue(
            'VoiceSearch.QuerySubmission.Source', sourceEnum,
            VoiceSearchQuerySource.MAX_VALUE + 1);
      }
    }

    // TODO(b/501544449): This dual-logging block is temporary to ensure data
    // continuity. Remove this once the unified VoiceSearch metrics are
    // validated.
    if (this.metricSource === 'NTP_REALBOX') {
      if (type === VoiceSearchMetricType.ACTION) {
        // Handle the case that NewTabPage metric `CLOSE_OVERLAY` is replaced by
        // `CANCELED_BY_USER`.
        let legacyMetricEnumValue = metricEnumValue;
        if (metricEnumValue === VoiceSearchAction.CANCELED_BY_USER) {
          legacyMetricEnumValue = 2;
        }
        // The legacy NewTabPageVoiceAction enum in enums.xml only defines
        // values 0 to 6. Prevent newly added VoiceSearchAction values (>6, e.g.
        // Stop = 7, Resume = 8) from leaking into and polluting the legacy
        // NewTabPage.VoiceActions histogram.
        if (legacyMetricEnumValue > 6) {
          return;
        }
        recordEnumerationValue(
            'NewTabPage.VoiceActions', legacyMetricEnumValue, max);
      } else if (type === VoiceSearchMetricType.ERROR) {
        recordEnumerationValue('NewTabPage.VoiceErrors', metricEnumValue, max);
      }
    }
  }

  private onError_(error: VoiceSearchError) {
    // Not a real abort: this component aborted the recognition itself while
    // ending the session normally, e.g. after a query submission or a user
    // cancellation (see `selfAbortedRecognitions`). An idle timeout with no
    // transcript has already been recorded as NO_SPEECH by onIdleTimeout_().
    if (error === VoiceSearchError.ABORTED &&
        selfAbortedRecognitions.has(this.voiceRecognition_)) {
      return;
    }
    if (this.state_ === State.ERROR_RECEIVED && this.error_ === error) {
      return;
    }
    // Record the specific error type.
    this.recordMetric_(
        VoiceSearchMetricType.ERROR, error, VoiceSearchError.MAX_VALUE + 1);

    if (error === VoiceSearchError.ABORTED) {
      return;
    }
    WindowProxy.getInstance().clearTimeout(this.timerId_);
    this.timerId_ = null;
    if (this.blurTimeoutId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.blurTimeoutId_);
      this.blurTimeoutId_ = null;
    }
    if (this.androidSpeechRecognition_) {
      AudioProcessor.resetExternalLevel();
    }
    this.state_ = State.ERROR_RECEIVED;
    this.error_ = error;
    this.detailedError = error;

    // Handle error display and dismissal behavior based on the embedder.
    if (!this.hasErrorTimer || error === VoiceSearchError.NO_SPEECH) {
      if (error === VoiceSearchError.NO_MATCH ||
          error === VoiceSearchError.NO_SPEECH) {
        // Without a timer (or for NO_SPEECH), errors close immediately with no
        // message.
        this.errorMessage_ = '';
        this.resetState_();
        this.recordMetric_(
            VoiceSearchMetricType.ACTION, VoiceSearchAction.ERROR_CANCELING,
            VoiceSearchAction.MAX_VALUE + 1);
        // This fire event does not record metric.
        this.fire('voice-search-cancel', /*canceled-by-user=*/ false);
        // This fire event records metric for contextual tasks and cancels voice
        // search.
        this.fire('voice-search-error', /*canceled-by-error=*/ true);
      } else {
        // Without a timer, other errors show a message and stay open
        // permanently.
        this.errorMessage_ = this.getErrorText_(error);
        this.recordMetric_(
            VoiceSearchMetricType.ACTION, VoiceSearchAction.ERROR_NON_CANCELING,
            VoiceSearchAction.MAX_VALUE + 1);
        // this fire event records metric for contextual tasks but does not
        // cancel voice search.
        this.fire('voice-search-error', /*canceled-by-error=*/ false);
      }
    } else {
      // If there is a timer, an error message would show up.
      this.errorMessage_ = this.getErrorText_(error);
      this.fire('voice-search-error', /*canceled-by-error=*/ false);

      if (error === VoiceSearchError.NO_MATCH) {
        // NO_MATCH errors auto-close after a longer delay.
        this.timerId_ = WindowProxy.getInstance().setTimeout(() => {
          this.recordMetric_(
              VoiceSearchMetricType.ACTION, VoiceSearchAction.ERROR_CANCELING,
              VoiceSearchAction.MAX_VALUE + 1);
          this.resetState_();
          // This fire event does not record metric.
          this.fire('voice-search-cancel', /*canceled-by-user=*/ false);
        }, ERROR_TIMEOUT_LONG_MS);
      } else {
        // Other errors auto-close after a shorter delay.
        this.timerId_ = WindowProxy.getInstance().setTimeout(() => {
          this.recordMetric_(
              VoiceSearchMetricType.ACTION, VoiceSearchAction.ERROR_CANCELING,
              VoiceSearchAction.MAX_VALUE + 1);
          this.resetState_();
          this.fire('voice-search-cancel', /*canceled-by-user=*/ false);
        }, ERROR_TIMEOUT_SHORT_MS);
      }
    }
  }

  private getErrorText_(error: VoiceSearchError): string {
    switch (error) {
      case VoiceSearchError.NO_SPEECH:
        return loadTimeData.getString('noVoice');
      case VoiceSearchError.AUDIO_CAPTURE:
        return loadTimeData.getString('audioError');
      case VoiceSearchError.NETWORK:
        return loadTimeData.getString('networkError');
      case VoiceSearchError.NOT_ALLOWED:
      case VoiceSearchError.SERVICE_NOT_ALLOWED:
        return loadTimeData.getString('voicePermissionError');
      case VoiceSearchError.LANGUAGE_NOT_SUPPORTED:
        return loadTimeData.getString('languageError');
      case VoiceSearchError.NO_MATCH:
        return loadTimeData.getString('noTranslation');
      case VoiceSearchError.BAD_GRAMMAR:
      case VoiceSearchError.ABORTED:
      case VoiceSearchError.OTHER:
        return loadTimeData.getString('otherError');
      default:
        assertNotReachedCase(error);
    }
  }

  private voiceModeEndCleanup_() {
    this.removeOutsideListeners_();
    abortRecognition(this.voiceRecognition_);
    this.resetState_();
  }

  private onFinalResult_(result: string, forceSubmit: boolean = false) {
    if (!result) {
      return;
    }
    // Set state to RESULT_FINAL before voiceModeEndCleanup_() so that when
    // voiceRecognition_.abort() fires onRecognitionEnd_, it is treated as a
    // no-op and does not re-enter onFinalResult_().
    this.state_ = State.RESULT_FINAL;
    if (!this.autosubmitEnabled && !forceSubmit) {
      this.fire('recording-stopped', result);
      this.voiceModeEndCleanup_();
      return;
    }
    // Metric recorded through this event firing:
    this.fire('voice-search-final-result', result);
    this.recordMetric_(
        VoiceSearchMetricType.ACTION, VoiceSearchAction.QUERY_SUBMITTED,
        VoiceSearchAction.MAX_VALUE + 1);
    this.voiceModeEndCleanup_();
  }

  protected onCloseClick_() {
    // If closing while an error is showing, the close action is to dismiss
    // the error state, so it should not log as a user-canceled voice session.
    if (this.isInError_()) {
      this.fire('voice-search-cancel', /*canceled-by-user=*/ false);
      this.voiceModeEndCleanup_();
      return;
    }
    this.voiceModeEndCleanup_();
    // Record metric by setting canceled-by-user param to true in this event:
    this.fire(
        'voice-search-cancel',
        /*canceled-by-user=*/ true);
    this.recordMetric_(
        VoiceSearchMetricType.ACTION, VoiceSearchAction.CANCELED_BY_USER,
        VoiceSearchAction.MAX_VALUE + 1);
  }

  private resetState_() {
    this.state_ = State.UNINITIALIZED;
    this.finalResult_ = '';
    this.transcript_ = '';
    this.interimResult_ = '';
    this.error_ = null;
    this.errorMessage_ = '';
    this.detailedError = null;
    this.hasMultilineTranscript = false;
    this.transcriptLines = MIN_TRANSCRIPT_LINES;
    this.isPermissionPromptOpen = false;
    this.androidPreviousTranscript_ = '';
    this.androidRestartsWithoutResult_ = 0;
    if (this.androidSpeechRecognition_) {
      AudioProcessor.resetExternalLevel();
    }
    WindowProxy.getInstance().clearTimeout(this.timerId_);
    this.timerId_ = null;
    if (this.blurTimeoutId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.blurTimeoutId_);
      this.blurTimeoutId_ = null;
    }
  }

  protected onLinkClick_(e: Event) {
    // Manually handle navigation to support WebView environments where
    // default link clicks may be ignored.
    e.preventDefault();
    const href = (e.currentTarget as HTMLAnchorElement).href;
    if (href) {
      this.pageHandler_.navigateUrl(href);
    }
    /* Do not record metric by setting canceled-by-user
     * param to false in this event:
     */
    this.fire('voice-search-cancel', /*canceled-by-user=*/ false);
    this.recordMetric_(
        VoiceSearchMetricType.ACTION, VoiceSearchAction.SUPPORT_LINK_CLICKED,
        VoiceSearchAction.MAX_VALUE + 1);
  }

  protected onTryAgainClick_(e: Event) {
    e.preventDefault();
    e.stopPropagation();
    this.recordMetric_(
        VoiceSearchMetricType.ACTION,
        VoiceSearchAction.RETRY_BY_TRY_AGAIN_CLICKED,
        VoiceSearchAction.MAX_VALUE + 1);
    this.errorMessage_ = '';
    this.error_ = null;
    this.detailedError = null;
    this.start();
    this.fire('voice-search-restart');
  }

  getErrorForTesting(): VoiceSearchError|null {
    return this.error_;
  }

  getErrorMessageForTesting(): string {
    return this.errorMessage_;
  }

  setErrorMessageForTesting(errorMessage: string) {
    this.errorMessage_ = errorMessage;
  }

  voiceModeEndCleanupForTesting() {
    this.voiceModeEndCleanup_();
  }

  private processSpeechTranscript_(
      transcript: string, confidence: number, append: boolean = false) {
    if (confidence > RECOGNITION_CONFIDENCE_THRESHOLD) {
      if (append) {
        this.finalResult_ += transcript;
      } else {
        this.finalResult_ = transcript;
      }
    } else {
      if (append) {
        this.interimResult_ += transcript;
      } else {
        this.interimResult_ = transcript;
      }
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-composebox-voice-search': ComposeboxVoiceSearchElement;
  }
}

customElements.define(
    ComposeboxVoiceSearchElement.is, ComposeboxVoiceSearchElement);
