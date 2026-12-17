// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../settings_page/settings_subpage.js';
import './dictation_section.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './dictation_page.css.js';
import {getHtml} from './dictation_page.html.js';

export interface SettingsDictationPageElement {
  $: {
    dictationLearnMoreLabel: HTMLAnchorElement,
  };
}

const SettingsDictationPageElementBase = SettingsViewMixinLit(CrLitElement);

/**
 * Element for the Talk to type (Dictation) settings page.
 */
export class SettingsDictationPageElement extends
    SettingsDictationPageElementBase {
  static get is() {
    return 'settings-dictation-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  protected readonly settingsRefresh2026Enabled_: boolean =
      loadTimeData.getString('settingsRefresh2026') !== '';

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-dictation-page': SettingsDictationPageElement;
  }
}

customElements.define(
    SettingsDictationPageElement.is, SettingsDictationPageElement);
