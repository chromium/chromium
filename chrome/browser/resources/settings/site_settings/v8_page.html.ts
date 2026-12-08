// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes, JavascriptOptimizerSetting} from './constants.js';
import type {V8PageElement} from './v8_page.js';

export function getHtml(this: V8PageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryJavascriptOptimizer}"
    search-label="$i18n{siteSettingsAllSitesSearch}"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsJavascriptOptimizerDescription}
  </div>
  <div class="radio-group">
    <h2>$i18n{siteSettingsDefaultBehavior}</h2>
    <div id="radioGroupSubLabel" class="secondary">
      $i18n{siteSettingsDefaultBehaviorDescription}
    </div>
    <settings-radio-group id="javascriptOptimizerRadioGroup"
        pref-key="generated.javascript_optimizer"
        selectable-elements="settings-collapse-radio-button"
        group-aria-label="$i18n{siteSettingsDefaultBehavior}">
      <settings-collapse-radio-button id="enableForAllSites" class="two-line"
          name="${JavascriptOptimizerSetting.ALLOWED}"
          pref-key="generated.javascript_optimizer"
          label="$i18n{siteSettingsJavascriptOptimizerAllowed}"
          sub-label="$i18n{siteSettingsJavascriptOptimizerAllowedSubLabel}"
          no-collapse>
      </settings-collapse-radio-button>
      ${this.enableBlockV8OptimizerOnUnfamiliarSites_ ? html`
        <settings-collapse-radio-button id="blockForUnfamiliarSites"
            class="two-line"
            name="${JavascriptOptimizerSetting.BLOCKED_FOR_UNFAMILIAR_SITES}"
            pref-key="generated.javascript_optimizer"
            label="$i18n{siteSettingsJavascriptOptimizerBlockedUnfamiliarSites}"
            .subLabel="${this.blockForUnfamiliarSitesSubLabel_}" no-collapse>
        </settings-collapse-radio-button>
      ` : ''}
      <settings-collapse-radio-button id="blockForAllSites" class="two-line"
          name="${JavascriptOptimizerSetting.BLOCKED}"
          pref-key="generated.javascript_optimizer"
          label="$i18n{siteSettingsJavascriptOptimizerBlocked}"
          sub-label="$i18n{siteSettingsJavascriptOptimizerBlockedSubLabel}"
          no-collapse>
      </settings-collapse-radio-button>
    </settings-radio-group>
  </div>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.JAVASCRIPT_OPTIMIZER}"
      allow-header="$i18n{siteSettingsJavascriptOptimizerAllowedExceptions}"
      block-header="$i18n{siteSettingsJavascriptOptimizerBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
