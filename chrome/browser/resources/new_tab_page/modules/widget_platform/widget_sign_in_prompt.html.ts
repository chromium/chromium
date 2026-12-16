// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {WidgetSignInPromptElement} from './widget_sign_in_prompt.js';

export function getHtml(this: WidgetSignInPromptElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<div id="container">
  <div id="iconContainer" aria-hidden="true">
    <cr-icon id="iconBackground" icon="modules:cookie"></cr-icon>
    <cr-icon id="icon" icon="${this.icon}"></cr-icon>
  </div>
  <p id="heading">${this.heading}</p>
  <p id="description">${this.description}</p>
  <cr-button id="signInButton" class="action-button" role="link"
      @click="${this.onSignInClick_}">
    ${this.i18n('widgetSignInButton')}
  </cr-button>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
