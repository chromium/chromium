// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';

import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import type {CrTooltipElement} from 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
import {TooltipPosition} from 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
import {isRTL} from 'chrome://resources/js/util.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from './i18n_setup.js';
import {getCss} from './lhs_expanded_header.css.js';
import {getHtml} from './lhs_expanded_header.html.js';

/**
 * @fileoverview Shared header for native expanded LHS views. Aligns the close
 * button and its tooltip with the expanded LHS iframe so the button stays
 * stationary when views swap.
 */
export interface LhsExpandedHeaderElement {
  $: {
    closeButton: CrIconButtonElement,
    closeTooltip: CrTooltipElement,
  };
}

export class LhsExpandedHeaderElement extends CrLitElement {
  static get is() {
    return 'ntp-lhs-expanded-header';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  protected readonly closeLabel_: string =
      loadTimeData.getString('aimThreadsCloseSidebarLabel');
  // cr-tooltip uses physical left/right positions.
  protected readonly closeTooltipPosition_: TooltipPosition =
      isRTL() ? TooltipPosition.LEFT : TooltipPosition.RIGHT;

  override focus(options?: FocusOptions) {
    this.$.closeButton.focus(options);
  }

  protected onCloseClick_(e: MouseEvent) {
    this.fire('close-rail', e);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-lhs-expanded-header': LhsExpandedHeaderElement;
  }
}

customElements.define(LhsExpandedHeaderElement.is, LhsExpandedHeaderElement);
