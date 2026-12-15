// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DownloadsToolbarElement} from 'chrome/browser/resources/downloads/toolbar.js';
import {html} from 'third_party/lit/v3_0/lit.rollup.js';

export function getHtml(this: DownloadsToolbarElement) {
  return html`<!--_html_template_start_-->
<cr-toolbar id="toolbar" page-name="$i18n{title}" autofocus always-show-logo
    search-prompt="$i18n{search}" clear-label="$i18n{clearSearch}"
    .spinnerActive="${this.spinnerActive}"
    @search-changed="${this.onSearchChanged_}">
  <cr-button id="clearAll" @click="${this.onClearAllClick_}">
    $i18n{clearAll}
  </cr-button>
</cr-toolbar>
<!--_html_template_end_-->`;
}
