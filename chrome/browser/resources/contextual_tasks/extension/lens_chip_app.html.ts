// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LensChipAppElement} from './lens_chip_app.js';

export function getHtml(this: LensChipAppElement) {
  return html`<!--_html_template_start_-->
${this.dataUri ? html`
  <div id="chipRoot" class="chip">
    ${this.closeStyle === 'corner' ? html`
      <div class="thumbnail">
        <img id="cropImage" src="${this.dataUri}" alt="${this.label_}"
            draggable="false" @load="${this.onCropImageLoad_}"
            @error="${this.onCropImageError_}">
      </div>
      <button id="closeButton" type="button" aria-label="${this.dismissLabel_}"
          title="${this.dismissLabel_}" @click="${this.onCloseClick_}">
        <span class="close-badge" aria-hidden="true">
          <svg class="close-icon" viewBox="0 -960 960 960" aria-hidden="true">
            <path
                d="M336-280l-56-56L424-480L280-623l56-56
                L480-535L623-679l56,56L535-480L679-336l-56,56
                L480-424L336-280Z">
            </path>
          </svg>
        </span>
      </button>
    ` : html`
      <img id="cropImage" src="${this.dataUri}" alt="${this.label_}"
          draggable="false" @load="${this.onCropImageLoad_}"
          @error="${this.onCropImageError_}">
      <cr-icon-button id="closeButton" iron-icon="cr:close" noink
          aria-label="${this.dismissLabel_}" title="${this.dismissLabel_}"
          @click="${this.onCloseClick_}">
      </cr-icon-button>
    `}
  </div>
` : ''}
<!--_html_template_end_-->`;
}
