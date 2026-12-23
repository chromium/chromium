// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskAppElement} from './app.js';

export function getHtml(this: ActorTaskAppElement) {
  return html`<!--_html_template_start_-->
<header id="header">
  <h1 id="title">
    ${this.currentTask_?.title ? html`
      ${this.currentTask_.title}
    ` : html`
      $i18n{title}
    `}
  </h1>
  <cr-icon-button id="closeButton" iron-icon="cr:close"
      aria-label="$i18n{close}" title="$i18n{close}"
      @click="${this.onCloseClick_}">
  </cr-icon-button>
</header>
<div id="body"></div>
<!--_html_template_end_-->`;
}
