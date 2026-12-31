// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ManagementNoticeElement} from './management_notice.js';

export function getHtml(this: ManagementNoticeElement) {
  return html`<!--_html_template_start_-->
${this.managementNotice_ ? html`
  <div id="container" @contextmenu="${this.onContextmenu_}">
    <div id="managementNoticeLogoContainer"
        class="${
            this.managementNotice_.customBitmapDataUrl ? 'custom-logo' : ''}"
        title="${this.managementNotice_.text}">
      ${this.managementNotice_.customBitmapDataUrl ? html`
        <img alt="" src="${this.managementNotice_.customBitmapDataUrl}">
      ` : html`
        <cr-icon icon="cr:domain"></cr-icon>
      `}
    </div>
    <!-- lit-template-format-off -->
    <div id="textContainer">
      <span id="managementNoticeLink" role="link" tabindex="0"
          title="${this.managementNotice_.text}"
          aria-description="${this.i18n('managementLinkDesc')}"
          @click="${this.onManagementNoticeClick_}"
          @keydown="${this.onLinkKeydown_}">${this.managementNotice_.text}</span>${
          this.backgroundAttributionName_ ?
              html`<span class="divider"></span>${
                  this.backgroundAttributionUrl ?
                      html`<span id="backgroundAttributionLink" role="link"
                          tabindex="0"
                          title="${this.backgroundAttributionName_}"
                          aria-description="${this.i18n('backgroundAttributionDesc')}"
                          @click="${this.onBackgroundAttributionClick_}"
                          @keydown="${this.onLinkKeydown_}">${this.backgroundAttributionName_}</span>` :
                      html`<span id="backgroundAttributionText"
                          title="${this.backgroundAttributionName_}">${this.backgroundAttributionName_}</span>`}` : nothing}
    </div>
    <!-- lit-template-format-on -->
  </div>
` : nothing}
<!--_html_template_end_-->`;
}
