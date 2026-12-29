// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, repeat} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsAgentsPageElement} from './agents_page.js';

export function getHtml(this: SettingsAgentsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{agentsSettingLabel}"
    route-path="${this.routePath}">
  <settings-toggle-button id="autoApprovePermissionsToggle"
      pref-key="agents.auto_approve_permissions"
      label="$i18n{agentsAutoApprovePermissionsLabel}"
      sub-label="$i18n{agentsAutoApprovePermissionsSublabel}">
  </settings-toggle-button>
  <div class="agents-section">
    <h2 id="installedAgentsHeader" class="agents-header cr-title-text">
      $i18n{agentsInstalledAgentsHeader}
    </h2>
    ${this.agents_ !== null ? html`
      ${this.agents_.length > 0 ? html`
        <div id="agentsList" role="list"
            aria-labelledby="installedAgentsHeader">
          ${repeat(this.agents_, item => item.id, (item, index) => html`
            <div role="listitem">
              <cr-link-row class="${index > 0 ? 'agent-row hr' : 'agent-row'}"
                  external using-slotted-label data-agent-id="${item.id}"
                  @click="${this.onAgentRowClick_}">
                <div slot="label" class="agent-row-label">
                  ${item.iconUrl ? html`
                    <img class="agent-icon" src="${item.iconUrl}" alt="">
                  ` : html`
                    <cr-icon class="agent-icon" icon="settings:chrome-extension"
                        aria-hidden="true">
                    </cr-icon>
                  `}
                  <span class="agent-title">${item.title}</span>
                </div>
              </cr-link-row>
              <settings-toggle-button class="agent-toggle pin-toggle"
                  label="$i18n{agentsPinLabel}"
                  .ariaLabel="${this.i18n('agentsPinAriaLabel', item.title)}"
                  data-agent-id="${item.id}" ?checked="${item.pinned}"
                  @change="${this.onPinToggleChange_}">
              </settings-toggle-button>
              <settings-toggle-button class="agent-toggle tab-access-toggle"
                  label="$i18n{agentsTabAccessLabel}"
                  sub-label="$i18n{agentsTabAccessSublabel}" .ariaLabel="${
                      this.i18n('agentsTabAccessAriaLabel', item.title)}"
                  data-agent-id="${item.id}" ?checked="${item.tabAccessAllowed}"
                  @change="${this.onTabAccessToggleChange_}">
              </settings-toggle-button>
            </div>
          `)}
        </div>
      ` : html`
        <div id="noAgents" class="cr-row first cr-secondary-text">
          $i18n{agentsNoAgentsInstalled}
        </div>
      `}
    ` : ''}
  </div>
  <div class="agents-section">
    <div class="origin-section-header">
      <h2 id="alwaysAllowedOriginsHeader" class="cr-title-text">
        $i18n{agentsAlwaysAllowedOriginsHeader}
      </h2>
      <div class="cr-secondary-text">
        $i18n{agentsAlwaysAllowedOriginsSublabel}
      </div>
    </div>
    <div class="origin-input-row">
      <cr-input id="alwaysAllowedOriginInput"
          aria-labelledby="alwaysAllowedOriginsHeader"
          placeholder="$i18n{agentsOriginInputPlaceholder}"
          .value="${this.allowedOriginInput_}"
          @value-changed="${this.onAllowedOriginValueChanged_}"
          @keydown="${this.onAllowedOriginKeydown_}"
          ?invalid="${this.allowedOriginInvalid_}"
          error-message="$i18n{agentsOriginInvalidError}" spellcheck="false">
      </cr-input>
      <cr-button id="addAlwaysAllowedButton"
          @click="${this.onAddAlwaysAllowedClick_}"
          ?disabled="${!this.allowedOriginInput_.trim()}">
        $i18n{add}
      </cr-button>
    </div>
    ${this.alwaysAllowedOrigins_ !== null ? html`
      ${this.alwaysAllowedOrigins_.length > 0 ? html`
        <div id="alwaysAllowedOriginsList" class="origin-list" role="list"
            aria-labelledby="alwaysAllowedOriginsHeader">
          ${repeat(
              this.alwaysAllowedOrigins_, item => this.formatOrigin_(item),
              (item, index) => html`
            <div
                class="${index > 0 ? 'cr-row origin-row hr' :
                                     'cr-row origin-row first'}"
                role="listitem">
              <span class="origin-text">${this.formatOrigin_(item)}</span>
              <cr-icon-button class="icon-delete-gray"
                  aria-label="${this.i18n(
                      'agentsRemoveOriginAriaLabel',
                      this.formatOrigin_(item))}"
                  data-index="${index}"
                  @click="${this.onRemoveAlwaysAllowedClick_}"
                  title="$i18n{delete}">
              </cr-icon-button>
            </div>
          `)}
        </div>
      ` : html`
        <div id="noAlwaysAllowedOrigins" class="cr-row first cr-secondary-text">
          $i18n{agentsAlwaysAllowedOriginsEmpty}
        </div>
      `}
    ` : ''}
  </div>
  <div class="agents-section">
    <div class="origin-section-header">
      <h2 id="alwaysDisallowedOriginsHeader" class="cr-title-text">
        $i18n{agentsAlwaysDisallowedOriginsHeader}
      </h2>
      <div class="cr-secondary-text">
        $i18n{agentsAlwaysDisallowedOriginsSublabel}
      </div>
    </div>
    <div class="origin-input-row">
      <cr-input id="alwaysDisallowedOriginInput"
          aria-labelledby="alwaysDisallowedOriginsHeader"
          placeholder="$i18n{agentsOriginInputPlaceholder}"
          .value="${this.disallowedOriginInput_}"
          @value-changed="${this.onDisallowedOriginValueChanged_}"
          @keydown="${this.onDisallowedOriginKeydown_}"
          ?invalid="${this.disallowedOriginInvalid_}"
          error-message="$i18n{agentsOriginInvalidError}" spellcheck="false">
      </cr-input>
      <cr-button id="addAlwaysDisallowedButton"
          @click="${this.onAddAlwaysDisallowedClick_}"
          ?disabled="${!this.disallowedOriginInput_.trim()}">
        $i18n{add}
      </cr-button>
    </div>
    ${this.alwaysDisallowedOrigins_ !== null ? html`
      ${this.alwaysDisallowedOrigins_.length > 0 ? html`
        <div id="alwaysDisallowedOriginsList" class="origin-list" role="list"
            aria-labelledby="alwaysDisallowedOriginsHeader">
          ${repeat(
              this.alwaysDisallowedOrigins_, item => this.formatOrigin_(item),
              (item, index) => html`
            <div
                class="${index > 0 ? 'cr-row origin-row hr' :
                                     'cr-row origin-row first'}"
                role="listitem">
              <span class="origin-text">${this.formatOrigin_(item)}</span>
              <cr-icon-button class="icon-delete-gray"
                  aria-label="${this.i18n(
                      'agentsRemoveOriginAriaLabel',
                      this.formatOrigin_(item))}"
                  data-index="${index}"
                  @click="${this.onRemoveAlwaysDisallowedClick_}"
                  title="$i18n{delete}">
              </cr-icon-button>
            </div>
          `)}
        </div>
      ` : html`
        <div id="noAlwaysDisallowedOrigins"
            class="cr-row first cr-secondary-text">
          $i18n{agentsAlwaysDisallowedOriginsEmpty}
        </div>
      `}
    ` : ''}
  </div>
</settings-subpage>
<!--_html_template_end_-->`;
}
