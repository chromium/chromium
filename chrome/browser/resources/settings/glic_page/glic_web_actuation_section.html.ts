// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {SettingsGlicWebActuationSectionElement} from './glic_web_actuation_section.js';
import {WEB_ACTUATION_DISABLED_FOR_ENTERPRISE_PREF_KEY, WEB_ACTUATION_ENABLED_PREF_KEY} from './glic_web_actuation_section.js';

export function getHtml(this: SettingsGlicWebActuationSectionElement) {
  return html`<!--_html_template_start_-->
<div class="section">
  <h2 class="cr-title-text">$i18n{glicAutoBrowseSection}</h2>
  <div class="${this.cardLayout ? 'card' : ''}">
    <!-- Policy Disabled - show disabled controls -->
    ${this.disallowedByAdmin ? html`
      <settings-toggle-button id="webActuationToggleDisabled"
          pref-key="synthetic.settings.glic.fake_pref" disabled
          label="$i18n{glicWebActuationToggle}"
          sub-label-with-link="${this.getWebActuationSubLabel_()}"
          @sub-label-link-clicked="${
              this.onWebActuationToggleSubLabelLinkClicked_}">
      </settings-toggle-button>
    ` : html`
      <!-- Policy Enabled -->
      <div class="settings-row-group">
        <div class="settings-row">
          <div id="webActuationExpandRow" class="expand-toggle-row flex"
              @click="${this.onWebActuationExpandClick_}">
            <div class="expand-toggle-label flex">
              <div>$i18n{glicWebActuationToggle}</div>
              <div class="cr-secondary-text"
                  .innerHTML="${this.getWebActuationSubLabel_()}"
                  @click="${this.onWebActuationSubLabelClick_}">
              </div>
            </div>
            <cr-expand-button id="webActuationExpandButton" no-hover
                ?expanded="${this.webActuationEnabledExpanded_}"
                @expanded-changed="${
                    this.onWebActuationEnabledExpandedChanged_}"
                aria-label="$i18n{glicWebActuationToggle}">
            </cr-expand-button>
          </div>
          <div class="separator"></div>
          ${!this.isWebActuationDisabledForEnterprise_ ? html`
            <settings-toggle-button id="webActuationToggle"
                pref-key="${WEB_ACTUATION_ENABLED_PREF_KEY}"
                aria-label="$i18n{glicWebActuationToggle}"
                @settings-boolean-control-change="${
                    this.onWebActuationToggleSettingsBooleanControlChange_}">
            </settings-toggle-button>
          ` : html`
            <settings-toggle-button disabled id="webActuationToggle"
                pref-key="${WEB_ACTUATION_DISABLED_FOR_ENTERPRISE_PREF_KEY}"
                aria-label="$i18n{glicWebActuationToggle}">
            </settings-toggle-button>
          `}
        </div>
        <cr-collapse id="webActuationInfoCollapse"
            ?opened="${this.webActuationEnabledExpanded_}">
          <div class="settings-columned-section">
            <div class="column">
              <h2 class="description-header">$i18n{columnHeadingWhenOn}</h2>
              <ul class="icon-bulleted-list">
                <li>
<if expr="not _google_chrome">
                  <cr-icon aria-hidden="true"
                      icon="settings20:arrow-selector-tool">
                  </cr-icon>
</if>
<if expr="_google_chrome">
                  <cr-icon aria-hidden="true"
                      icon="settings-internal:arrow-selector-spark-new">
                  </cr-icon>
</if>
                  <div class="secondary">
                    $i18n{webActuationToggleWhenOn1}
                  </div>
                </li>
                <li>
                  <cr-icon aria-hidden="true" icon="cr:check-circle"></cr-icon>
                  <div class="secondary">
                    $i18n{webActuationToggleWhenOn2}
                  </div>
                </li>
              </ul>
            </div>
            <div class="column">
              <h2 class="description-header">$i18n{columnHeadingConsider}</h2>
              <ul class="icon-bulleted-list">
                <li>
<if expr="not _google_chrome">
                  <cr-icon aria-hidden="true" icon="settings20:web"></cr-icon>
</if>
<if expr="_google_chrome">
                  <cr-icon aria-hidden="true"
                      icon="settings-internal:screensaver-auto">
                  </cr-icon>
</if>
                  <div class="secondary">
                    $i18n{webActuationToggleConsider1}
                  </div>
                </li>
                <li>
                  <cr-icon aria-hidden="true" icon="settings20:shield">
                  </cr-icon>
                  <div class="secondary"
                      .innerHTML="${this.getWebActuationToggleConsider_()}">
                  </div>
                </li>
              </ul>
            </div>
          </div>
        </cr-collapse>
      </div>
      <slot></slot>
    `}
  </div>
</div>
<!--_html_template_end_-->`;
}
