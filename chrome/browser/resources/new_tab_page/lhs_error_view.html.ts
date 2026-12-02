// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LhsErrorViewElement} from './lhs_error_view.js';

export function getHtml(this: LhsErrorViewElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<ntp-lhs-expanded-header id="header"></ntp-lhs-expanded-header>
<div class="notice" role="alert">
  <div class="icon-container" aria-hidden="true">
    <cr-icon icon="cr:error"></cr-icon>
  </div>
  <div class="text">
    <div id="title">${this.title_}</div>
    <div id="description">${this.description_}</div>
  </div>
  <cr-button id="retryButton" @click="${this.onRetryClick_}">
    ${this.retryLabel_}
  </cr-button>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
