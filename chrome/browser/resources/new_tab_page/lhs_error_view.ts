// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import './lhs_expanded_header.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from './i18n_setup.js';
import {getCss} from './lhs_error_view.css.js';
import {getHtml} from './lhs_error_view.html.js';

/**
 * @fileoverview Error state of the expanded LHS that <cr-left-hand-side>
 * shows in place of the ghost loader when the expanded LHS iframe cannot load,
 * because the browser is offline or the embedded page did not become ready in
 * time. Uses <ntp-lhs-expanded-header> so the close button stays aligned with
 * the ghost loader and the expanded rail when views swap.
 * TODO(crbug.com/587256215): Update once <cr-left-hand-side> owns the shared
 * brandmark overlay above the header. Design: go/ntp-lhs-error-view.
 */
export class LhsErrorViewElement extends CrLitElement {
  static get is() {
    return 'ntp-lhs-error-view';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  protected readonly title_: string =
      loadTimeData.getString('aimThreadsOfflineTitle');
  protected readonly description_: string =
      loadTimeData.getString('aimThreadsOfflineDescription');
  protected readonly retryLabel_: string =
      loadTimeData.getString('aimThreadsRetryLabel');

  protected onRetryClick_() {
    this.fire('retry-load');
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-lhs-error-view': LhsErrorViewElement;
  }
}

customElements.define(LhsErrorViewElement.is, LhsErrorViewElement);
