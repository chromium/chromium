// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskAppElement} from './app.js';

export function getHtml(this: ActorTaskAppElement) {
  return html`<!--_html_template_start_-->
<h1 id="title">
  ${this.currentTask_?.title ? html`
    ${this.currentTask_.title}
  ` : html`
    $i18n{title}
  `}
</h1>
<!--_html_template_end_-->`;
}
