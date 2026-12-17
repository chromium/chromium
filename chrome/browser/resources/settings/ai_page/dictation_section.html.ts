// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsDictationSectionElement} from './dictation_section.js';

export function getHtml(this: SettingsDictationSectionElement) {
  return html`<!--_html_template_start_-->
<div class="card">
  <div class="cr-row first">
    <div class="flex cr-padded-text">
      <div class="shortcut-label" aria-hidden="true">
        $i18n{dictationShortcutLabel}
      </div>
      <div class="secondary">
        $i18n{dictationShortcutSublabel}
        <slot name="shortcut-sublabel"></slot>
      </div>
    </div>
    <cr-shortcut-input id="shortcutInput" class="cr-padded-text shortcut-input"
        input-aria-label="$i18n{dictationShortcutLabel}"
        edit-button-aria-label="$i18n{dictationShortcutEditLabel}"
        clear-button-aria-label="$i18n{dictationShortcutClearLabel}"
        .shortcut="${this.registeredShortcut_}" allow-ctrl-alt-shortcuts
        @shortcut-updated="${this.onShortcutUpdated_}">
    </cr-shortcut-input>
  </div>
  ${this.showOnDeviceSetting_ ? html`
    <settings-toggle-button id="useOnDeviceModel" class="hr"
        pref-key="browser.voice_typing_on_device_enabled"
        label="$i18n{dictationOnDeviceLabel}"
        sub-label="${this.onDeviceSublabel_}"
        sub-label-with-link="${this.onDeviceSublabelWithLink_}"
        ?disabled="${!this.isOnDeviceSupported_}"
        @sub-label-link-clicked="${this.onOnDeviceSubLabelLinkClicked_}">
    </settings-toggle-button>
  ` : ''}
</div>
<!--_html_template_end_-->`;
}
