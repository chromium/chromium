// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PowerBookmarksLabelsElement} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_labels.js';
import {html} from 'third_party/lit/v3_0/lit.rollup.js';

export function getHtml(this: PowerBookmarksLabelsElement) {
  return html`<!--_html_template_start_-->
${this.labels.map((item, index) => html`
  <cr-chip data-index="${index}" ?selected="${item.active}"
      ?disabled="${this.disabled}" @click="${this.onLabelClick}">
    <cr-icon icon="${this.getLabelIcon(item)}"></cr-icon>
    ${item.label}
  </cr-chip>
`)}
<!--_html_template_end_-->`;
}
