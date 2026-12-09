// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {WebuiGalleryAppElement} from './app.js';

export function getHtml(this: WebuiGalleryAppElement) {
  return html`
<div id="sidebar">
  <h1>WebUI Gallery</h1>
  <cr-menu-selector id="selector" selectable="a" selected-attribute="selected"
      @iron-select="${this.onMenuItemIronSelect_}">
    ${this.demos_.map(item => html`
      <a role="menuitem" href="${item.path}" class="cr-nav-menu-item"
          @click="${this.onMenuItemClick_}">
        ${item.name}
      </a>
    `)}
  </cr-menu-selector>

  <div class="cr-row">
    <span id="colorPipelineDescription" class="toggle-description">
      Follow color pipeline
    </span>
    <cr-toggle aria-labelledby="colorPipelineDescription"
        @change="${this.onFollowColorPipelineChange_}">
    </cr-toggle>
  </div>

  <div class="cr-row">
    <span id="webuiRefresh2027Description" class="toggle-description">
      WebUI Refresh 2027
    </span>
    <cr-toggle aria-labelledby="webuiRefresh2027Description"
        @change="${this.onWebuiRefresh2027Change_}">
    </cr-toggle>
  </div>
</div>

<div id="main"></div>`;
}
