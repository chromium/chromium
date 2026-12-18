// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../settings_page/settings_subpage.js';
import './dictation_section.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './voice_features_page.css.js';
import {getHtml} from './voice_features_page.html.js';

const SettingsVoiceFeaturesPageElementBase = SettingsViewMixinLit(CrLitElement);

/**
 * Element for the Voice features settings page, which groups voice features
 * such as Dictation.
 */
export class SettingsVoiceFeaturesPageElement extends
    SettingsVoiceFeaturesPageElementBase {
  static get is() {
    return 'settings-voice-features-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  protected readonly settingsRefresh2026Enabled_: boolean =
      loadTimeData.getString('settingsRefresh2026') !== '';
  protected readonly showTtcControl_: boolean =
      loadTimeData.getBoolean('showTtcControl');
  protected readonly showDictationControl_: boolean =
      loadTimeData.getBoolean('showDictationControl');

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-voice-features-page': SettingsVoiceFeaturesPageElement;
  }
}

customElements.define(
    SettingsVoiceFeaturesPageElement.is, SettingsVoiceFeaturesPageElement);
