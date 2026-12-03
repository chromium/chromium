// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {PageContentPageElement} from './page_content_page.js';

export function getHtml(this: PageContentPageElement) {
  return html`<!--_html_template_start_-->
<settings-section page-title="$i18n{a11yPageContentTitle}">
  <div class="cr-row" ?hidden="${!this.showPageZoom_}">
    <div id="pageZoom" class="flex cr-padded-text" aria-hidden="true">
      $i18n{pageZoom}
    </div>
    <select id="zoomLevel" class="md-select" aria-labelledby="pageZoom"
        @change="${this.onZoomLevelChange_}">
      ${this.pageZoomLevels_.map(item => html`
        <option value="${item}"
            ?selected="${this.zoomValuesEqual_(item, this.defaultZoom_)}">
          ${this.formatZoom_(item)}%
        </option>
      `)}
    </select>
  </div>
  <div class="cr-row">
    <div class="flex cr-padded-text" aria-hidden="true">
      $i18n{fontSize}
    </div>
    <settings-dropdown-menu id="defaultFontSize" label="$i18n{fontSize}"
        pref-key="webkit.webprefs.default_font_size"
        .menuOptions="${this.fontSizeOptions_}" @settings-control-change="${
            this.onDefaultFontSizeSettingsControlChange_}">
    </settings-dropdown-menu>
  </div>
  <cr-link-row id="customizeFonts" label="$i18n{customizeFonts}"
      @click="${this.onCustomizeFontsClick_}"
      role-description="$i18n{subpageArrowRoleDescription}">
  </cr-link-row>
<if expr="not is_chromeos">
  ${this.showPageColors_ ? html`
    <div class="cr-row">
      <div class="flex cr-padded-text" aria-hidden="true">
        <div>$i18n{pageColorsTitle}</div>
        <div class="secondary">$i18n{pageColorsSubtitle}</div>
      </div>
      <settings-dropdown-menu id="pageColorsDropdown"
          label="$i18n{pageColorsTitle}" sub-label="$i18n{pageColorsSubtitle}"
          pref-key="settings.a11y.requested_page_colors"
          .menuOptions="${this.pageColorsOptions_}">
      </settings-dropdown-menu>
    </div>
    <settings-toggle-button id="applyPageColorsOnlyOnIncreasedContrast"
        ?disabled="${!this.isPageColorsThemeSelected_}"
        pref-key="settings.a11y.apply_page_colors_only_on_increased_contrast"
        label="$i18n{applyPageColorsOnlyOnIncreasedContrastTitle}"
        sub-label="$i18n{applyPageColorsOnlyOnIncreasedContrastSubtitle}">
    </settings-toggle-button>
  ` : ''}
</if>
</settings-section>
<!--_html_template_end_-->`;
}
