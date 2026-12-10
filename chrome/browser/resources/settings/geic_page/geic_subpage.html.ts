// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import {GlicAssistantSelection} from '../ai_page/constants.js';

import type {SettingsGeicSubpageElement} from './geic_subpage.js';

export function getHtml(this: SettingsGeicSubpageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{geicSectionTitle}"
    route-path="${this.routePath}">
  <div id="introSection" class="section">
    <h2 id="introHeading" class="cr-title-text">$i18n{geicIntroHeading}</h2>
    <div id="introDescription" class="secondary">
      $i18n{geicIntroDescription}
    </div>
  </div>
  <div class="section">
    <h2 class="cr-title-text">$i18n{glicPreferencesSection}</h2>
    <settings-toggle-button id="tabstripButtonToggle"
        pref-key="glic.pinned_to_tabstrip"
        label="$i18n{glicTabstripButtonToggle}"
        sub-label="$i18n{glicTabstripButtonToggleSublabel}">
    </settings-toggle-button>
  </div>
  <div class="section">
    <h2 class="cr-title-text">$i18n{glicDataSection}</h2>
    <div class="settings-row">
      <div id="defaultTabAccessExpandRow" class="expand-toggle-row flex"
          @click="${this.onDefaultTabAccessExpandClick_}">
        <div class="expand-toggle-label flex">
          <div>$i18n{glicDefaultTabAccessToggle}</div>
          <div class="cr-secondary-text"
              .innerHTML="${this.getDefaultTabAccessSubLabel_()}"
              @click="${this.onDefaultTabAccessSubLabelClick_}">
          </div>
        </div>
        <cr-expand-button id="defaultTabAccessExpandButton" no-hover
            ?expanded="${this.defaultTabAccessToggleExpanded_}"
            @expanded-changed="${
                this.onDefaultTabAccessToggleExpandedChanged_}"
            aria-label="$i18n{glicDefaultTabAccessToggle}">
        </cr-expand-button>
      </div>
      <div class="separator"></div>
      <settings-toggle-button id="defaultTabAccessToggle"
          pref-key="glic.default_tab_context_enabled"
          aria-label="$i18n{glicDefaultTabAccessToggle}">
      </settings-toggle-button>
    </div>
    <cr-collapse id="defaultTabAccessInfoCollapse"
        ?opened="${this.defaultTabAccessToggleExpanded_}">
      <div class="settings-columned-section">
        <div class="column">
          <h2 class="description-header">$i18n{columnHeadingWhenOn}</h2>
          <ul class="icon-bulleted-list">
            <li>
<if expr="not _google_chrome">
              <cr-icon aria-hidden="true" icon="settings20:edit-square">
              </cr-icon>
</if>
<if expr="_google_chrome">
              <cr-icon aria-hidden="true"
                  icon="settings-internal:text-analysis">
              </cr-icon>
</if>
              <div class="secondary">
                $i18n{glicDefaultTabAccessWhenOn1}
              </div>
            </li>
            <li>
<if expr="not _google_chrome">
              <cr-icon aria-hidden="true" icon="settings20:edit-square">
              </cr-icon>
</if>
<if expr="_google_chrome">
              <cr-icon aria-hidden="true"
                  icon="settings-internal:auto-tab-group">
              </cr-icon>
</if>
              <div class="secondary">
                $i18n{glicDefaultTabAccessWhenOn2}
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
                $i18n{glicDefaultTabAccessConsider1}
              </div>
            </li>
          </ul>
        </div>
      </div>
    </cr-collapse>
  </div>
  <settings-glic-web-actuation-section></settings-glic-web-actuation-section>
  ${this.showDevicePolicyToggle_ ? html`
    <settings-geic-assistant-switcher id="assistantSwitcher"
        .targetSelection="${GlicAssistantSelection.CONSUMER}">
    </settings-geic-assistant-switcher>
  ` : ''}
</settings-subpage>
<!--_html_template_end_-->`;
}
