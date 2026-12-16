// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsHomePageElement} from './home_page.js';

export function getHtml(this: SettingsHomePageElement) {
  return html`<!--_html_template_start_-->
<profile-header no-search></profile-header>

<div id="quickActionChips" no-search>
  <quick-action-chip icon="settings:palette"
      label="$i18n{homeCustomizeAppearance}" url="chrome://settings/appearance">
  </quick-action-chip>
<if expr="not is_chromeos">
  ${this.showWhatsNewChip_ ? html`
    <quick-action-chip icon="settings20:note-stack-add"
        label="$i18n{homeSeeWhatsNew}" url="chrome://whats-new">
    </quick-action-chip>
  ` : ''}
</if>
  <quick-action-chip icon="cr20:password-manager"
      label="$i18n{homeManagePasswords}"
      url="chrome://password-manager/passwords">
  </quick-action-chip>
</div>

<settings-section>
<if expr="not is_chromeos">
  <div id="defaultBrowserRow" class="cr-row first">
    ${this.maySetDefaultBrowser_ ? html`
      <div class="flex cr-padded-text">
        <div id="canBeDefaultBrowser">$i18n{defaultBrowser}</div>
        <div class="secondary settings-supporting-text" id="makeDefaultLabel">
          ${this.getMakeDefaultLabel_()}
        </div>
      </div>
      <cr-button id="setAsDefaultButton" class="action-button cr-button-gap"
          @click="${this.onSetDefaultBrowserClick_}"
          aria-describedby="canBeDefaultBrowser makeDefaultLabel">
        $i18n{defaultBrowserMakeDefaultButton}
      </cr-button>
    ` : html`
      <div class="flex cr-padded-text" ?hidden="${!this.isDefault_}"
          id="isDefault">
        $i18n{defaultBrowserDefault}
      </div>
      <div class="flex cr-padded-text" ?hidden="${!this.isSecondaryInstall_}"
          id="isSecondaryInstall">
        $i18n{defaultBrowserSecondary}
      </div>
      <div class="flex cr-padded-text" ?hidden="${!this.isUnknownError_}"
          id="isUnknownError">
        $i18n{defaultBrowserError}
      </div>
    `}
  </div>
</if>

  <cr-link-row id="account-subpage-row" label="$i18n{yourAccountInChrome}"
      @click="${this.onAccountClick_}"
      role-description="$i18n{subpageArrowRoleDescription}"
      ?hidden="${!this.shouldLinkToAccountSettingsPage_()}">
  </cr-link-row>

  <cr-link-row id="sync-setup" label="$i18n{syncAndNonPersonalizedServices}"
      .subLabel="${this.getSyncAndNonPersonalizedServicesSubtext_()}"
      @click="${this.onSyncClick_}"
      role-description="$i18n{subpageArrowRoleDescription}"
      ?hidden="${!this.isSyncing_()}">
  </cr-link-row>

  <cr-link-row id="google-services" label="$i18n{googleServicesPageTitle}"
      @click="${this.onGoogleServicesClick_}"
      role-description="$i18n{subpageArrowRoleDescription}"
      ?hidden="${this.isSyncing_()}">
  </cr-link-row>

<if expr="not is_chromeos">
  <div id="importDataRow" class="cr-row">
    <div id="importDataLabel" class="flex cr-padded-text">
      $i18n{importTitle}
    </div>
    <cr-button id="importDataDialogTrigger" class="cr-button-gap"
        @click="${this.onImportDataClick_}" aria-describedby="importDataLabel">
      $i18n{importCommit}
    </cr-button>
  </div>
</if>
</settings-section>

<if expr="not is_chromeos">
${this.showImportDataDialog_ ? html`
  <settings-import-data-dialog @close="${this.onImportDataDialogClose_}">
  </settings-import-data-dialog>
` : ''}
<cr-toast duration="3000" id="toast">
  <span>$i18n{syncSettingsSavedToast}</span>
</cr-toast>
</if>
<!--_html_template_end_-->`;
}
