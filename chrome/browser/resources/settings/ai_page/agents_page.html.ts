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
            <cr-link-row class="${index > 0 ? 'agent-row hr' : 'agent-row'}"
                role="listitem" external using-slotted-label
                data-agent-id="${item.id}" @click="${this.onAgentRowClick_}">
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
          `)}
        </div>
      ` : html`
        <div id="noAgents" class="cr-row first cr-secondary-text">
          $i18n{agentsNoAgentsInstalled}
        </div>
      `}
    ` : ''}
  </div>
</settings-subpage>
<!--_html_template_end_-->`;
}
