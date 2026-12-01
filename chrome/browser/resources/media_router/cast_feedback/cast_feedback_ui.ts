// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_checkbox/cr_checkbox.js';
import '//resources/cr_elements/cr_dialog/cr_dialog.js';
import '//resources/cr_elements/cr_input/cr_input.js';
import '//resources/cr_elements/cr_radio_button/cr_radio_button.js';
import '//resources/cr_elements/cr_radio_group/cr_radio_group.js';

import type {CrDialogElement} from '//resources/cr_elements/cr_dialog/cr_dialog.js';
import {assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './cast_feedback_ui.css.js';
import {getHtml} from './cast_feedback_ui.html.js';

export enum FeedbackType {
  BUG = 'Bug',
  FEATURE_REQUEST = 'FeatureRequest',
  MIRRORING_QUALITY = 'MirroringQuality',
  DISCOVERY = 'Discovery',
  OTHER = 'Other',
}

/**
 * See
 * https://docs.google.com/document/d/1c20VYdwpUPyBRQeAS0CMr6ahwWnb0s26gByomOwqDjk
 */
export interface FeedbackUiBrowserProxy {
  /**
   * Proxy for chrome.feedbackPrivate.sendFeedback().
   */
  sendFeedback(info: chrome.feedbackPrivate.FeedbackInfo):
      Promise<chrome.feedbackPrivate.SendFeedbackResult>;
}

export class FeedbackUiBrowserProxyImpl implements FeedbackUiBrowserProxy {
  sendFeedback(info: chrome.feedbackPrivate.FeedbackInfo) {
    return chrome.feedbackPrivate.sendFeedback(
        info, /*loadSystemInfo=*/ undefined, /*formOpenTime=*/ undefined);
  }

  static getInstance(): FeedbackUiBrowserProxy {
    return instance || (instance = new FeedbackUiBrowserProxyImpl());
  }

  static setInstance(obj: FeedbackUiBrowserProxy) {
    instance = obj;
  }
}

let instance: FeedbackUiBrowserProxy|null = null;

// Define static map of local DOM elements that have IDs.
// https://polymer-library.polymer-project.org/3.0/docs/devguide/dom-template#node-finding
export interface CastFeedbackUiElement {
  $: {
    logsDialog: CrDialogElement,
    sendDialog: CrDialogElement,
  };
}

export class CastFeedbackUiElement extends CrLitElement {
  static get is() {
    return 'feedback-ui';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      allowContactByEmail_: {type: Boolean},
      attachLogs_: {type: Boolean},
      audioQuality_: {type: String},
      comments_: {type: String},

      /**
       * Controls which set of UI elements is displayed to the user.
       */
      feedbackType_: {type: String},

      hasNetworkSoftware_: {type: String},
      networkDescription_: {type: String},
      logData_: {type: String},
      projectedContentUrl_: {type: String},
      sendDialogText_: {type: String},
      sendDialogIsInteractive_: {type: Boolean},
      sufficientFeedback_: {type: Boolean},
      userEmail_: {type: String},
      videoQuality_: {type: String},
      videoSmoothness_: {type: String},
      visibleInSetup_: {type: String},
    };
  }

  protected accessor allowContactByEmail_: boolean = false;
  protected accessor attachLogs_: boolean = false;
  protected accessor audioQuality_: string = '';
  protected accessor comments_: string = '';
  protected accessor feedbackType_: FeedbackType = FeedbackType.BUG;
  protected accessor hasNetworkSoftware_: string = '';
  private accessor networkDescription_: string = '';
  protected accessor logData_: string = loadTimeData.getString('logData');
  private categoryTag_: string = loadTimeData.getString('categoryTag');
  protected accessor projectedContentUrl_: string = '';
  protected accessor sendDialogText_: string = '';
  protected accessor sendDialogIsInteractive_: boolean = false;
  protected accessor sufficientFeedback_: boolean = false;
  protected accessor userEmail_: string = '';
  protected accessor videoQuality_: string = '';
  protected accessor videoSmoothness_: string = '';
  protected accessor visibleInSetup_: string = '';

  private browserProxy_: FeedbackUiBrowserProxy =
      FeedbackUiBrowserProxyImpl.getInstance();

  // Public/mutable for testing.
  resendDelayMs: number = 10000;
  maxResendAttempts: number = 4;
  feedbackSent: boolean = false;

  constructor() {
    super();

    chrome.feedbackPrivate.getUserEmail(email => {
      this.userEmail_ = email;
    });
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    this.sufficientFeedback_ = this.computeSufficientFeedback_();
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.shadowRoot.querySelector('#send-logs a')!.addEventListener(
        'click', event => {
          event.preventDefault();
          this.$.logsDialog.showModal();
        });
  }

  private computeSufficientFeedback_() {
    switch (this.feedbackType_) {
      case FeedbackType.MIRRORING_QUALITY:
        return Boolean(
            this.videoSmoothness_ || this.videoQuality_ || this.audioQuality_ ||
            this.comments_);
      case FeedbackType.DISCOVERY:
        return Boolean(this.visibleInSetup_ || this.comments_);
      case FeedbackType.BUG:
      case FeedbackType.FEATURE_REQUEST:
      case FeedbackType.OTHER:
        return Boolean(this.comments_);
      default:
        assertNotReachedCase(this.feedbackType_);
    }
  }

  protected showDefaultSection_(): boolean {
    switch (this.feedbackType_) {
      case FeedbackType.MIRRORING_QUALITY:
      case FeedbackType.DISCOVERY:
        return false;
      case FeedbackType.BUG:
      case FeedbackType.FEATURE_REQUEST:
      case FeedbackType.OTHER:
        return true;
      default:
        assertNotReachedCase(this.feedbackType_);
    }
  }

  protected showMirroringQualitySection_(): boolean {
    return this.feedbackType_ === FeedbackType.MIRRORING_QUALITY;
  }

  protected showDiscoverySection_(): boolean {
    return this.feedbackType_ === FeedbackType.DISCOVERY;
  }

  protected onSubmitClick_() {
    const parts = [`Type: ${this.feedbackType_}`, ''];

    function append(label: string, value: string) {
      if (value) {
        parts.push(`${label}: ${value}`);
      }
    }

    switch (this.feedbackType_) {
      case FeedbackType.MIRRORING_QUALITY:
        append('Video Smoothness', this.videoSmoothness_);
        append('Video Quality', this.videoQuality_);
        append('Audio', this.audioQuality_);
        append('Projected Content/URL', this.projectedContentUrl_);
        append('Comments', this.comments_);
        break;
      case FeedbackType.DISCOVERY:
        append('Chromecast Visible in Setup', this.visibleInSetup_);
        append(
            'Using VPN/proxy/firewall/NAS Software', this.hasNetworkSoftware_);
        append('Network Description', this.networkDescription_);
        append('Comments', this.comments_);
        break;
      case FeedbackType.BUG:
      case FeedbackType.FEATURE_REQUEST:
      case FeedbackType.OTHER:
        parts.push(this.comments_);
        break;
      default:
        assertNotReachedCase(this.feedbackType_);
    }

    const feedback: chrome.feedbackPrivate.FeedbackInfo = {
      productId: 85561,
      description: parts.join('\n'),
      email: this.allowContactByEmail_ ? this.userEmail_ : '',
      flow: chrome.feedbackPrivate.FeedbackFlow.REGULAR,
      categoryTag: this.categoryTag_,
      systemInformation: this.getProductSpecificData_(),
    };
    if (this.attachLogs_) {
      feedback.attachedFile = {
        name: 'log.json',
        data: new Blob([this.logData_]),
      };
    }

    this.updateSendDialog_('sending', false);
    this.$.sendDialog.showModal();
    this.trySendFeedback_(feedback, 0, 0);
  }

  /**
   * Schedules an attempt to send feedback after |delayMs| milliseconds.
   */
  private trySendFeedback_(
      feedback: chrome.feedbackPrivate.FeedbackInfo, failureCount: number,
      delayMs: number) {
    setTimeout(() => {
      const sendStartTime = Date.now();
      this.browserProxy_.sendFeedback(feedback).then(result => {
        if (result.status === chrome.feedbackPrivate.Status.SUCCESS) {
          this.feedbackSent = true;
          this.updateSendDialog_('sendSuccess', true);
        } else if (failureCount < this.maxResendAttempts) {
          this.updateSendDialog_('resending', false);
          const sendDuration = Date.now() - sendStartTime;
          this.trySendFeedback_(
              feedback, failureCount + 1,
              Math.max(0, this.resendDelayMs - sendDuration));
        } else {
          this.updateSendDialog_('sendFail', true);
        }
      });
    }, delayMs);
  }

  /**
   * Updates the status of the "send" dialog and records the event.
   */
  private updateSendDialog_(stringKey: string, isInteractive: boolean) {
    this.sendDialogText_ = loadTimeData.getString(stringKey);
    this.sendDialogIsInteractive_ = isInteractive;
  }

  protected onSendDialogOkClick_() {
    if (this.feedbackSent) {
      chrome.send('close');
    } else {
      this.$.sendDialog.close();
    }
  }

  protected onCancelClick_() {
    if (!this.comments_ ||
        confirm(loadTimeData.getString('discardConfirmation'))) {
      chrome.send('close');
    }
  }

  protected onLogsDialogOkClick_() {
    this.$.logsDialog.close();
  }

  private getProductSpecificData_(): Array<{key: string, value: string}> {
    const data = [
      {
        key: 'feedbackUserCtlConsent',
        value: String(this.allowContactByEmail_),
      },
    ];
    return data;
  }

  protected onFeedbackTypeSelectedChanged_(
      e: CustomEvent<{value: FeedbackType}>) {
    this.feedbackType_ = e.detail.value;
  }

  protected onVideoSmoothnessSelectedChanged_(e: CustomEvent<{value: string}>) {
    this.videoSmoothness_ = e.detail.value;
  }

  protected onVideoQualitySelectedChanged_(e: CustomEvent<{value: string}>) {
    this.videoQuality_ = e.detail.value;
  }

  protected onAudioQualitySelectedChanged_(e: CustomEvent<{value: string}>) {
    this.audioQuality_ = e.detail.value;
  }

  protected onProjectedContentUrlValueChanged_(
      e: CustomEvent<{value: string}>) {
    this.projectedContentUrl_ = e.detail.value;
  }

  protected onVisibleInSetupSelectedChanged_(e: CustomEvent<{value: string}>) {
    this.visibleInSetup_ = e.detail.value;
  }

  protected onHasNetworkSoftwareSelectedChanged_(
      e: CustomEvent<{value: string}>) {
    this.hasNetworkSoftware_ = e.detail.value;
  }

  protected onAllowContactByEmailCheckedChanged_(
      e: CustomEvent<{value: boolean}>) {
    this.allowContactByEmail_ = e.detail.value;
  }

  protected onAttachLogsCheckedChanged_(e: CustomEvent<{value: boolean}>) {
    this.attachLogs_ = e.detail.value;
  }

  protected onCommentsInput_(e: Event) {
    this.comments_ = (e.target as HTMLTextAreaElement).value;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'feedback-ui': CastFeedbackUiElement;
  }
}

customElements.define(CastFeedbackUiElement.is, CastFeedbackUiElement);
