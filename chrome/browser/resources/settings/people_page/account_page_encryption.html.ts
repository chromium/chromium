// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {SettingsAccountPageElement} from './account_page.js';

export function getHtml(this: SettingsAccountPageElement) {
  return html`<!--_html_template_start_-->
<!-- Encryption options -->
<cr-expand-button id="encryptionDescription"
    ?hidden="${!!this.syncPrefs?.passphraseRequired}"
    ?expanded="${this.encryptionExpanded_}"
    @expanded-changed="${this.onEncryptionExpandedChanged_}"
    class="${this.settingsRefresh2026Enabled_ ? 'cr-row' : 'hr'}">
  $i18n{encryptionOptionsTitle}
  <div class="secondary settings-supporting-text">
    $i18n{syncDataEncryptedText}
    <div @click="${this.onResetSyncClick_}"
        ?hidden="${!this.syncPrefs?.encryptAllData}"
        class="passphrase-reset-container">
      <cr-icon icon="cr:info" class="passphrase-reset-icon"></cr-icon>
      <span>$i18nRaw{passphraseResetHintEncryption}</span>
    </div>
  </div>
</cr-expand-button>

<cr-collapse id="encryptionCollapse" ?opened="${this.encryptionExpanded_}">
  <settings-sync-encryption-options .syncStatus="${this.syncStatus_}"
      .syncPrefs="${this.syncPrefs}"
      @sync-prefs-changed="${this.onSyncEncryptionOptionsSyncPrefsChanged_}"
      .existingPassphraseLabel="${this.existingPassphraseLabel_}">
  </settings-sync-encryption-options>
</cr-collapse>
<!--_html_template_end_-->`;
}
