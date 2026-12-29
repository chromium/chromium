// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import 'ui/webui/resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'ui/webui/resources/cr_elements/cr_shared_vars.css.js';

import {getCss} from 'chrome/browser/resources/history/history_cross_device_signin_promo.css.js';
import {getHtml} from 'chrome/browser/resources/history/history_cross_device_signin_promo.html.js';
import {HistoryCrossDeviceSigninPromoBrowserProxy} from 'chrome/browser/resources/history/history_cross_device_signin_promo_browser_proxy.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {HistoryCrossDeviceSigninPromoPageInterface} from 'ui/webui/resources/cr_components/history/history_cross_device_signin_promo.mojom-webui.js';
import {HistoryCrossDeviceSigninPromoPageReceiver} from 'ui/webui/resources/cr_components/history/history_cross_device_signin_promo.mojom-webui.js';
import type {CrButtonElement} from 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import type {CrIconButtonElement} from 'ui/webui/resources/cr_elements/cr_icon_button/cr_icon_button.js';

export interface HistoryCrossDeviceSigninPromoElement {
  $: {
    actionButton: CrButtonElement,
    close: CrIconButtonElement,
  };
}

export class HistoryCrossDeviceSigninPromoElement extends CrLitElement
    implements HistoryCrossDeviceSigninPromoPageInterface {
  static get is() {
    return 'history-cross-device-signin-promo';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      isBubbleOpen_: {type: Boolean},
    };
  }

  protected accessor isBubbleOpen_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();
    this.receiver_ = new HistoryCrossDeviceSigninPromoPageReceiver(this);
    this.handler_.setPage(this.receiver_.$.bindNewPipeAndPassRemote());

    this.handler_.shouldShowPromoCard().then(
        ({shouldShow}: {shouldShow: boolean}) => {
          this.propagateShouldShowPromo_(shouldShow);
          if (shouldShow) {
            this.handler_.onPromoCardShown();
          }
        });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.isBubbleOpen_ = false;
    this.receiver_?.$.close();
    this.receiver_ = null;
  }

  onPromoBubbleStateChanged(isOpen: boolean): void {
    this.isBubbleOpen_ = isOpen;
  }

  hidePromoCard(): void {
    this.propagateShouldShowPromo_(false);
  }

  private handler_ =
      HistoryCrossDeviceSigninPromoBrowserProxy.getInstance().handler;
  private receiver_: HistoryCrossDeviceSigninPromoPageReceiver|null = null;

  protected onActionButtonClick_() {
    this.handler_.onPromoCardActionClicked();
  }

  protected onCloseClick_() {
    this.handler_.onPromoCardDismissed();
    this.propagateShouldShowPromo_(false);
  }

  private propagateShouldShowPromo_(shouldShow: boolean) {
    this.fire('should-show-history-cross-device-signin-promo', {shouldShow});
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'history-cross-device-signin-promo': HistoryCrossDeviceSigninPromoElement;
  }
}

customElements.define(
    HistoryCrossDeviceSigninPromoElement.is,
    HistoryCrossDeviceSigninPromoElement);
