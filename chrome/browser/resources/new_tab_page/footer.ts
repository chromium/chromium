// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';

import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './footer.css.js';
import {getHtml} from './footer.html.js';
import {recordEnumeration} from './metrics_utils.js';
import type {ManagementNotice, NewTabFooterDocumentCallbackRouter, NewTabFooterHandlerInterface} from './new_tab_footer.mojom-webui.js';
import {browserProxyFactory} from './new_tab_footer.mojom-webui.js';

/**
 * Elements on the New Tab Footer. This enum must match the numbering for
 * FooterElement in enums.xml. These values are persisted to logs. Entries
 * should not be renumbered, removed or reused.
 */
// LINT.IfChange(FooterClickElement)
export enum FooterClickElement {
  OTHER = 0,
  CUSTOMIZE_BUTTON = 1,
  EXTENSION_NAME = 2,
  MANAGEMENT_NOTICE = 3,
  BACKGROUND_ATTRIBUTION = 4,
  CONTEXT_MENU = 5,
  MAX_VALUE = CONTEXT_MENU,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:FooterElement,
// //chrome/browser/resources/new_tab_footer/app.ts:FooterElement)

function recordClick(element: FooterClickElement) {
  recordEnumeration(
      'NewTabPage.Footer.Click', element, FooterClickElement.MAX_VALUE + 1);
}

/** Visual styling variations for `<ntp-footer>`. */
export enum FooterVariant {
  OPAQUE = 'opaque',
  TRANSPARENT = 'transparent',
}

const FooterElementBase = I18nMixinLit(CrLitElement);

/**
 * Shows the management notice inline on the NTP. Placement is controlled by the
 * embedder; visual appearance is controlled by `variant`. Background
 * attribution is passed in from the embedder (`backgroundAttribution1`,
 * `backgroundAttribution2`, `backgroundAttributionUrl`) and only renders
 * alongside a notice: without a notice, this element renders nothing and the
 * embedder (<ntp-app>) shows its own #backgroundImageAttribution. The
 * `management-notice-changed` event tells the embedder which case applies.
 */
export class FooterElement extends FooterElementBase {
  static get is() {
    return 'ntp-footer';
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
  accessor variant: FooterVariant = FooterVariant.OPAQUE;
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
    e.preventDefault();
    recordClick(FooterClickElement.MANAGEMENT_NOTICE);
    this.handler_.openManagementPage();
  }

  protected onBackgroundAttributionClick_(e: Event) {
    e.preventDefault();
    recordClick(FooterClickElement.BACKGROUND_ATTRIBUTION);
    assert(this.backgroundAttributionUrl);
    this.handler_.openUrlInCurrentTab(this.backgroundAttributionUrl);
  }

  protected onContextmenu_(e: MouseEvent) {
    e.preventDefault();
    let x = Math.round(e.clientX);
    let y = Math.round(e.clientY);
    if (e.clientX === 0 && e.clientY === 0) {
      const rect = (e.currentTarget as HTMLElement).getBoundingClientRect();
      x = Math.round(rect.left);
      y = Math.round(rect.bottom);
    }
    this.handler_.showContextMenu({x, y});
    recordClick(FooterClickElement.CONTEXT_MENU);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-footer': FooterElement;
  }
}

customElements.define(FooterElement.is, FooterElement);
