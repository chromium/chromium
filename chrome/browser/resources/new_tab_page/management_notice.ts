// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';

import {handleBackgroundAttributionClick, handleContextMenu, handleManagementNoticeClick} from '/shared/footer_utils.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './management_notice.css.js';
import {getHtml} from './management_notice.html.js';
import type {ManagementNotice, NewTabFooterDocumentCallbackRouter, NewTabFooterHandlerInterface} from './new_tab_footer.mojom-webui.js';
import {browserProxyFactory} from './new_tab_footer.mojom-webui.js';

/** Visual styling variations for `<ntp-management-notice>`. */
export enum ManagementNoticeVariant {
  OPAQUE = 'opaque',
  TRANSPARENT = 'transparent',
}

const ManagementNoticeElementBase = I18nMixinLit(CrLitElement);

/**
 * Shows the management notice inline on the NTP. Placement is controlled by the
 * embedder; visual appearance is controlled by `variant`. Background
 * attribution is passed in from the embedder (`backgroundAttribution1`,
 * `backgroundAttribution2`, `backgroundAttributionUrl`) and only renders
 * alongside a notice: without a notice, this element renders nothing and the
 * embedder (<ntp-app>) shows its own #backgroundImageAttribution. The
 * `management-notice-changed` event tells the embedder which case applies.
 */
export class ManagementNoticeElement extends ManagementNoticeElementBase {
  static get is() {
    return 'ntp-management-notice';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      backgroundAttribution1: {type: String},
      backgroundAttribution2: {type: String},
      backgroundAttributionUrl: {type: String},
      variant: {
        type: String,
        reflect: true,
      },
      managementNotice_: {type: Object},
      backgroundAttributionName_: {type: String},
    };
  }

  accessor backgroundAttribution1: string = '';
  accessor backgroundAttribution2: string = '';
  accessor backgroundAttributionUrl: string = '';
  accessor variant: ManagementNoticeVariant = ManagementNoticeVariant.OPAQUE;
  protected accessor managementNotice_: ManagementNotice|null = null;
  protected accessor backgroundAttributionName_: string = '';

  private callbackRouter_: NewTabFooterDocumentCallbackRouter;
  private handler_: NewTabFooterHandlerInterface;
  private setManagementNoticeListenerId_: number|null = null;

  constructor() {
    super();
    const {callbackRouter, handler} = browserProxyFactory.getInstance();
    this.callbackRouter_ = callbackRouter;
    this.handler_ = handler;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.setManagementNoticeListenerId_ =
        this.callbackRouter_.setManagementNotice.addListener(notice => {
          this.managementNotice_ = notice;
        });
    this.handler_.updateManagementNotice();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    assert(this.setManagementNoticeListenerId_ !== null);
    this.callbackRouter_.removeListener(this.setManagementNoticeListenerId_);
    this.setManagementNoticeListenerId_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('backgroundAttribution1') ||
        changedProperties.has('backgroundAttribution2')) {
      this.backgroundAttributionName_ =
          this.computeBackgroundAttributionName_();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('managementNotice_')) {
      this.fire('management-notice-changed', {
        hasNotice: !!this.managementNotice_,
      });
    }
  }

  private computeBackgroundAttributionName_(): string {
    if (!this.backgroundAttribution1) {
      return '';
    }
    return this.backgroundAttribution2 ?
        this.i18n(
            'backgroundAttributionText', this.backgroundAttribution1,
            this.backgroundAttribution2) :
        this.backgroundAttribution1;
  }

  protected onLinkKeydown_(e: KeyboardEvent) {
    if (e.key === 'Enter') {
      e.preventDefault();
      (e.currentTarget as HTMLElement).click();
    }
  }

  protected onManagementNoticeClick_(e: Event) {
    handleManagementNoticeClick(this.handler_, e);
  }

  protected onBackgroundAttributionClick_(e: Event) {
    handleBackgroundAttributionClick(
        this.handler_, this.backgroundAttributionUrl, e);
  }

  protected onContextmenu_(e: MouseEvent) {
    handleContextMenu(this.handler_, e);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-management-notice': ManagementNoticeElement;
  }
}

customElements.define(ManagementNoticeElement.is, ManagementNoticeElement);
