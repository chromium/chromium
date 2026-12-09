// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/icons.html.js';
import '../controls/collapse_radio_button.js';
import '../controls/settings_radio_group.js';
import '../privacy_icons.html.js';
import '../settings_page/settings_subpage.js';
import './category_setting_exceptions.js';
import './settings_category_default_radio_group.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';
import {getCss as getSettingsSharedCss} from '../settings_shared_lit.css.js';

import {getHtml} from './protected_content_page.html.js';
import {getCss as getSiteSettingsSharedCss} from './site_settings_shared_lit.css.js';

const ProtectedContentPageElementBase = SettingsViewMixinLit(CrLitElement);

export class ProtectedContentPageElement extends
    ProtectedContentPageElementBase {
  static get is() {
    return 'settings-protected-content-page';
  }

  static override get styles() {
    return [
      getSettingsSharedCss(),
      getSiteSettingsSharedCss(),
    ];
  }

  override render() {
    return getHtml.bind(this)();
  }

  // <if expr="is_chromeos or is_win">
  static override get properties() {
    return {
      searchTerm_: {type: String},
    };
  }

  protected accessor searchTerm_: string = '';
  protected readonly searchLabel_: string =
      loadTimeData.getString('siteSettingsAllSitesSearch');
  // </if>
  // <if expr="not is_chromeos and not is_win">
  protected readonly searchLabel_: string = '';
  // </if>

  // <if expr="is_win or is_macosx">
  protected readonly allowedSubLabel_: string =
      loadTimeData.getString('siteSettingsProtectedContentAllowedSubLabel');
  // </if>
  // <if expr="not is_win and not is_macosx">
  protected readonly allowedSubLabel_: string = '';
  // </if>

  // <if expr="is_win and _google_chrome">
  protected readonly allowOptionSubLabel_: string = loadTimeData.getString(
      'siteSettingsProtectedContentIdentifiersAllowedSubLabel');
  // </if>
  // <if expr="is_chromeos or (is_win and not _google_chrome)">
  protected readonly allowOptionSubLabel_: string = '';
  // </if>

  protected readonly isGuest_: boolean = loadTimeData.getBoolean('isGuest');

  // <if expr="is_chromeos or is_win">
  protected onSearchTermChanged_(e: CustomEvent<{value: string}>) {
    this.searchTerm_ = e.detail.value;
  }
  // </if>
  // <if expr="not is_chromeos and not is_win">
  protected onSearchTermChanged_() {}
  // </if>

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-protected-content-page': ProtectedContentPageElement;
  }
}

customElements.define(
    ProtectedContentPageElement.is, ProtectedContentPageElement);
