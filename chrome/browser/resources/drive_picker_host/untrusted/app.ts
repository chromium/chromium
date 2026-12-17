// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';

import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert} from '//resources/js/assert.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {ProtoWrapper} from '//resources/mojo/mojo/public/mojom/base/proto_wrapper.mojom-webui.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {DrivePickerApiProxyImpl} from './drive_picker_api_proxy.js';
import {browserProxyFactory} from './drive_picker_host_untrusted.mojom-webui.js';
import type {BrowserProxy, DrivePickerKeys} from './drive_picker_host_untrusted.mojom-webui.js';
import {DrivePickerError} from './drive_picker_result_handler.mojom-webui.js';
import type {DriveFile, DrivePickerResultHandlerRemote} from './drive_picker_result_handler.mojom-webui.js';

const CONSENT_KIT_ORIGIN = 'https://consent.google.com';
const HANDSHAKE_MESSAGE = 'cpw';
const IFRAME_MESSAGE_KEY = 'base64webEncodedIframeMessage';
const PRIVACY_FLOW_RESULT_KEY = 'base64webEncodedPrivacyFlowResult';
export const HANDSHAKE_TIMEOUT_MS = 10000;

const DrivePickerHostUntrustedAppElementBase = I18nMixinLit(CrLitElement);

export class DrivePickerHostUntrustedAppElement extends
    DrivePickerHostUntrustedAppElementBase {
  static get is() {
    return 'drive-picker-host-untrusted-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      showErrorScreen_: {type: Boolean},
    };
  }

  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private drivePickerApiProxy_ = DrivePickerApiProxyImpl.getInstance();
  private resultHandler_: DrivePickerResultHandlerRemote|null = null;
  private listenerIds_: number[] = [];
  private handshakeTimeoutId_: number|null = null;
  private port_: MessagePort|null = null;
  private consentIframe_: HTMLIFrameElement|null = null;
  // The browser sizes the dialog for the error screen while this is true.
  // Clearing it to show ConsentKit again must call onHideErrorDialog().
  protected accessor showErrorScreen_: boolean = false;
  private lastConsentKitUrl_: string = '';



  override connectedCallback() {
    super.connectedCallback();
    this.listenerIds_ = [
      this.browserProxy_.callbackRouter.showDrivePicker.addListener(
          (handler: DrivePickerResultHandlerRemote, keys: DrivePickerKeys) =>
              this.showDrivePicker_(handler, keys)),
      this.browserProxy_.callbackRouter.loadConsentKitUrl.addListener(
          (url: string) => this.loadConsentKitUrl_(url)),
    ];
    window.addEventListener('message', this.handleConsentKitMessage_);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.listenerIds_.forEach(
        id => assert(this.browserProxy_.callbackRouter.removeListener(id)));
    this.listenerIds_ = [];
    window.removeEventListener('message', this.handleConsentKitMessage_);
    if (this.port_) {
      this.port_.close();
      this.port_ = null;
    }
    this.consentIframe_ = null;
    this.clearHandshakeTimeout_();
  }

  private async showDrivePicker_(
      resultHandler: DrivePickerResultHandlerRemote, keys: DrivePickerKeys) {
    if (this.resultHandler_) {
      resultHandler.onError(DrivePickerError.kAlreadyActive);
      return;
    }
    this.resultHandler_ = resultHandler;
    document.body.classList.toggle('glic-picker', keys.isGlic);

    const container = this.shadowRoot.querySelector('#picker-container');
    if (container) {
      container.replaceChildren();
    }
    this.consentIframe_ = null;

    try {
      const result = await this.drivePickerApiProxy_.showPicker(
          keys.oauthToken, keys.apiKey, keys.appId, keys.isGlic, () => {
            if (this.resultHandler_ === resultHandler) {
              resultHandler.onPickerLoaded();
            }
          });

      if (!this.resultHandler_) {
        return;
      }

      if (result === 'CANCEL') {
        this.resultHandler_.onCancel();
      } else {
        this.resultHandler_.onSelection(result as DriveFile[]);
      }
      this.resultHandler_ = null;
    } catch (e) {
      if (typeof e === 'number') {
        this.reportError_(e as DrivePickerError);
      } else {
        this.reportError_(DrivePickerError.kUnknown);
      }
    }
  }

  private loadConsentKitUrl_(consentKitUrl: string) {
    this.lastConsentKitUrl_ = consentKitUrl;
    const iframe = document.createElement('iframe');
    // Keep the ConsentKit iframe hidden until it completes its ready handshake
    // (matching PrivacyPrimitiveClient), avoiding an opaque white flash while
    // the cross-origin document loads before ConsentKit's styles hydrate.
    iframe.classList.add('consent-loading');
    iframe.src = consentKitUrl;
    iframe.setAttribute('scrolling', 'no');
    this.consentIframe_ = iframe;

    const container = this.shadowRoot.querySelector('#picker-container');
    if (container) {
      container.replaceChildren(iframe);
    }

    this.clearHandshakeTimeout_();
    this.handshakeTimeoutId_ = setTimeout(() => {
      console.error(`ConsentKit: Handshake timeout fired after ${
          HANDSHAKE_TIMEOUT_MS}ms`);
      this.showErrorScreen_ = true;
      this.browserProxy_.handler.onShowErrorDialog();
      this.clearHandshakeTimeout_();
    }, HANDSHAKE_TIMEOUT_MS);
  }

  protected onCancelClick_() {
    this.showErrorScreen_ = false;
    this.browserProxy_.handler.onConsentKitError('Handshake timeout');
  }

  protected onTryAgainClick_() {
    this.showErrorScreen_ = false;
    this.browserProxy_.handler.onHideErrorDialog();
    this.loadConsentKitUrl_(this.lastConsentKitUrl_);
  }

  private clearHandshakeTimeout_() {
    if (this.handshakeTimeoutId_ !== null) {
      clearTimeout(this.handshakeTimeoutId_);
      this.handshakeTimeoutId_ = null;
    }
  }

  private revealConsentIframe_() {
    if (this.showErrorScreen_ ||
        !this.consentIframe_?.classList.contains('consent-loading')) {
      return;
    }
    this.consentIframe_.classList.remove('consent-loading');
    this.consentIframe_.focus();
  }

  private handleConsentKitMessage_ = (event: MessageEvent) => {
    if (event.origin !== CONSENT_KIT_ORIGIN) {
      return;
    }

    const data = event.data;
    if (!data) {
      return;
    }

    if (data === HANDSHAKE_MESSAGE) {
      this.clearHandshakeTimeout_();
      this.revealConsentIframe_();
      if (event.ports && event.ports.length > 0) {
        if (this.port_) {
          this.port_.close();
        }
        const port = event.ports[0];
        if (port) {
          this.port_ = port;
          this.port_.onmessage = (portEvent: MessageEvent) => {
            this.handleConsentKitPortMessage_(portEvent);
          };
        }
      }
      return;
    }

    // When enable_post_message_communication = true, ConsentKit sends the
    // IframeMessage protobuf directly as a base64url string in event.data!
    if (typeof data === 'string') {
      this.clearHandshakeTimeout_();
      this.revealConsentIframe_();
      this.decodeAndSendBase64Proto_(data, /*isPrivacyFlowResult=*/ false);
      return;
    }

    if (typeof data !== 'object') {
      return;
    }

    this.clearHandshakeTimeout_();
    this.revealConsentIframe_();

    if (IFRAME_MESSAGE_KEY in data) {
      const base64Message = data[IFRAME_MESSAGE_KEY];
      if (typeof base64Message === 'string') {
        this.decodeAndSendBase64Proto_(
            base64Message, /*isPrivacyFlowResult=*/ false);
      }
    } else if (PRIVACY_FLOW_RESULT_KEY in data) {
      const base64Result = data[PRIVACY_FLOW_RESULT_KEY];
      if (typeof base64Result === 'string') {
        this.decodeAndSendBase64Proto_(
            base64Result, /*isPrivacyFlowResult=*/ true);
      }
    }
  };

  private decodeAndSendBase64Proto_(
      base64String: string, isPrivacyFlowResult: boolean) {
    try {
      let standardBase64 = base64String.replace(/-/g, '+').replace(/_/g, '/');
      while (standardBase64.length % 4) {
        standardBase64 += '=';
      }
      const binaryString = atob(standardBase64);
      const bytes = new Uint8Array(binaryString.length);
      for (let i = 0; i < binaryString.length; i++) {
        bytes[i] = binaryString.charCodeAt(i);
      }
      const wrapper: ProtoWrapper = {
        protoName: isPrivacyFlowResult ? 'identity_consent.PrivacyFlowResult' :
                                         'identity_consent.IframeMessage',
        smuggled: {
          bytes: Array.from(bytes),
        },
      };
      if (isPrivacyFlowResult) {
        this.browserProxy_.handler.onConsentKitPrivacyFlowResult(wrapper);
      } else {
        this.browserProxy_.handler.onConsentKitIframeMessage(wrapper);
      }
    } catch (e) {
      console.error(
          'ConsentKit failed to decode base64 proto:', base64String, e);
      this.browserProxy_.handler.onConsentKitError('Proto decoding failed');
    }
  }

  private handleConsentKitPortMessage_(event: MessageEvent) {
    const data = event.data;
    if (data instanceof Uint8Array) {
      const wrapper: ProtoWrapper = {
        protoName: 'identity_consent.IframeMessage',
        smuggled: {
          bytes: Array.from(data),
        },
      };
      this.browserProxy_.handler.onConsentKitIframeMessage(wrapper);
    }
  }

  /**
   * Reports a flow error and resets the result handler.
   */
  private reportError_(error: DrivePickerError) {
    this.resultHandler_?.onError(error);
    this.resultHandler_ = null;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'drive-picker-host-untrusted-app': DrivePickerHostUntrustedAppElement;
  }
}

customElements.define(
    DrivePickerHostUntrustedAppElement.is, DrivePickerHostUntrustedAppElement);
