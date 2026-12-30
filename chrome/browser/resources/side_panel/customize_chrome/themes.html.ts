// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {ThemesElement} from './themes.js';

export function getHtml(this: ThemesElement) {
  return html`<!--_html_template_start_-->
<div class="sp-card">
  <sp-heading id="heading" @back-button-click="${this.onBackButtonClick_}"
      back-button-aria-label="$i18n{backButton}"
      back-button-title="$i18n{backButton}" ?hidden="${this.hideHeading}">
    <h2 slot="heading">${this.header_}</h2>
  </sp-heading>
  <div id="refreshDailyToggleContainer"
      @click="${this.refreshDailyRowClickable_ ?
          this.onRefreshDailyToggleContainerClick_ :
          nothing}">
    <div id="refreshDailyToggleTitle"
        aria-hidden="${this.refreshDailyRowClickable_ ? 'true' : nothing}">
      $i18n{refreshDaily}
    </div>
    <cr-toggle id="refreshDailyToggle" title="$i18n{refreshDaily}"
        ?checked="${this.isRefreshToggleChecked_}"
        @change="${this.onRefreshDailyToggleChange_}">
    </cr-toggle>
  </div>
  <cr-grid columns="3" role="radiogroup">
    ${this.themes_.map((item, index) => html`
      <div class="tile theme" tabindex="0" role="radio" data-index="${index}"
          @click="${this.onThemeClick_}" title="${item.attribution1}"
          aria-checked="${this.isThemeSelected_(item.imageUrl)}"
          ?hidden="${!this.shouldShowTheme_(item.imageVerified)}"
          @focus="${this.onThemeFocus_}" @blur="${this.onThemeBlur_}">
        <customize-chrome-check-mark-wrapper
            ?checked="${this.isThemeSelected_(item.imageUrl)}">
          <div class="image-container">
            <img is="cr-auto-img" data-index="${index}"
                .autoSrc="${item.previewImageUrl}" draggable="false"
                @load="${this.onPreviewImageLoad_}"
                @error="${this.onPreviewImageError_}">
          </div>
        </customize-chrome-check-mark-wrapper>
      </div>
    `)}
  </cr-grid>
  <cr-tooltip id="themeTooltip" position="bottom" fit-to-visible-bounds
      manual-mode>
  </cr-tooltip>
</div>
<!--_html_template_end_-->`;
}
