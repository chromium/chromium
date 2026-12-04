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
    ${!this.isWebActuationDisabledForEnterprise_ ? html`
      <settings-toggle-button id="webActuationToggle"
          pref-key="${WEB_ACTUATION_ENABLED_PREF_KEY}"
          label="$i18n{glicWebActuationToggle}"
          sub-label-with-link="${this.getWebActuationSubLabel_()}"
          @sub-label-link-clicked="${
              this.onWebActuationToggleSubLabelLinkClicked_}"
          @settings-boolean-control-change="${
              this.onWebActuationToggleSettingsBooleanControlChange_}"
          no-toggle-on-host-click @click="${this.onWebActuationExpandClick_}">
        <div id="webActuationToggleActions" class="toggle-actions-container"
            slot="more-actions">
          <cr-expand-button id="webActuationExpandButton" no-hover
              ?expanded="${this.webActuationEnabledExpanded_}"
              @expanded-changed="${this.onWebActuationEnabledExpandedChanged_}"
              aria-label="$i18n{glicWebActuationToggle}">
          </cr-expand-button>
          <div class="separator"></div>
        </div>
      </settings-toggle-button>
    ` : html`
      <settings-toggle-button disabled id="webActuationToggle"
          pref-key="${WEB_ACTUATION_DISABLED_FOR_ENTERPRISE_PREF_KEY}"
          label="$i18n{glicWebActuationToggle}"
          sub-label-with-link="${this.getWebActuationSubLabel_()}"
          @sub-label-link-clicked="${
              this.onWebActuationToggleSubLabelLinkClicked_}"
          no-toggle-on-host-click @click="${this.onWebActuationExpandClick_}">
        <div id="webActuationToggleActions" class="toggle-actions-container"
            slot="more-actions">
          <cr-expand-button id="webActuationExpandButton" no-hover
              ?expanded="${this.webActuationEnabledExpanded_}"
              @expanded-changed="${this.onWebActuationEnabledExpandedChanged_}"
              aria-label="$i18n{glicWebActuationToggle}">
          </cr-expand-button>
          <div class="separator"></div>
        </div>
      </settings-toggle-button>
    `}
    <cr-collapse id="webActuationInfoCollapse"
        ?opened="${this.webActuationEnabledExpanded_}">
      <div class="settings-columned-section">
        <div class="column">
          <h2 class="description-header">$i18n{columnHeadingWhenOn}</h2>
          <ul class="icon-bulleted-list">
            <li>
<if expr="not _google_chrome">
              <cr-icon aria-hidden="true" icon="settings20:arrow-selector-tool">
              </cr-icon>
</if>
<if expr="_google_chrome">
              <cr-icon aria-hidden="true"
                  icon="settings-internal:arrow-selector-spark-new">
              </cr-icon>
</if>
              <div class="secondary">$i18n{glicWebActuationToggleWhenOn1}</div>
            </li>
            <li>
              <cr-icon aria-hidden="true" icon="cr:check-circle"></cr-icon>
              <div class="secondary">$i18n{glicWebActuationToggleWhenOn2}</div>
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
                $i18n{glicWebActuationToggleConsider1}
              </div>
            </li>
            <li>
              <cr-icon aria-hidden="true" icon="settings20:shield"></cr-icon>
              <div class="secondary"
                  .innerHTML="${this.getWebActuationToggleConsider_()}">
              </div>
            </li>
          </ul>
        </div>
      </div>
    </cr-collapse>
    <slot></slot>
  `}
</div>
<!--_html_template_end_-->`;
}
