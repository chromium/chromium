// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {SettingsAccountPageElement} from './account_page.js';

export function getHtml(this: SettingsAccountPageElement) {
  return html`<!--_html_template_start_-->
<!-- Chrome data in your account -->
<cr-link-row id="syncDashboardLink" class="hr"
    label="$i18n{manageSyncedDataTitle}"
    @click="${this.onSyncDashboardLinkClick_}"
    ?hidden="${!!this.syncStatus_?.supervisedUser}" external>
</cr-link-row>

${(this.settingsRefresh2026Enabled_ ? ['activity', 'manage'] : [
  'manage',
  'activity',
]).map(item => html`
  ${item === 'manage' ? html`
    <!-- Manage your Google Account -->
    <cr-link-row id="manage-google-account" class="hr"
        label="$i18n{manageGoogleAccount}"
        @click="${this.onManageGoogleAccountClick_}"
        ?hidden="${!!this.syncStatus_?.hasError}" external>
    </cr-link-row>

<if expr="is_chromeos">
    <!-- Manage accounts on this device -->
    <cr-link-row id="manage-device-accounts" class="hr"
        label="$i18n{manageDeviceAccounts}"
        @click="${this.onManageDeviceAccountsClick_}" external>
    </cr-link-row>
</if>
  ` : html`
    <!-- Control how browsing history is used / Web & App Activity -->
    ${!this.mayShowLinkedGoogleServicesSetting_ ? html`
      <cr-link-row class="hr" id="activityControlsLinkRowV2"
          label="${this.i18n(
              this.settingsRefresh2026Enabled_ ?
                  'personalizeGoogleServicesWaaTitle' :
                  'personalizeGoogleServicesTitleV2')}"
          sub-label="${this.settingsRefresh2026Enabled_ ?
              '' :
              this.i18n('personalizeGoogleServicesDesc')}"
          @click="${this.onActivityControlsClick_}" external>
        ${this.settingsRefresh2026Enabled_ ? html`
          <div class="settings-supporting-text" slot="sub-label">
            $i18n{personalizeGoogleServicesWaaDesc}
          </div>
        ` : ''}
      </cr-link-row>
    ` : html`
      <cr-expand-button
          class="${this.settingsRefresh2026Enabled_ ? 'cr-row' : 'hr'}"
          id="personalizationExpandButton"
          ?expanded="${this.personalizationCollapseExpanded_}"
          @expanded-changed="${this.onPersonalizationCollapseExpandedChanged_}">
        $i18n{personalizeGoogleServicesTitleV2}
        <div class="secondary settings-supporting-text">
          $i18n{personalizeGoogleServicesDescWithLinkedServices}
        </div>
      </cr-expand-button>
      <cr-collapse id="personalizationCollapse"
          ?opened="${this.personalizationCollapseExpanded_}">
        <cr-link-row external @click="${this.onActivityControlsClick_}"
            label="$i18n{personalizeGoogleServicesWaaTitle}">
        </cr-link-row>
        <cr-link-row external id="linkedServicesLinkRow"
            @click="${this.onLinkedServicesClick_}"
            label="$i18n{personalizeGoogleServicesLinkedServicesTitle}"
            sub-label="${this.settingsRefresh2026Enabled_ ?
                '' :
                this.i18n('personalizeGoogleServicesLinkedServicesDesc')}">
          ${this.settingsRefresh2026Enabled_ ? html`
            <div class="settings-supporting-text" slot="sub-label">
              $i18n{personalizeGoogleServicesLinkedServicesDesc}
            </div>
          ` : ''}
        </cr-link-row>
      </cr-collapse>
    `}
  `}
`)}
<!--_html_template_end_-->`;
}
