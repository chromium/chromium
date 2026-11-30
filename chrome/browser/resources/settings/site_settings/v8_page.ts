// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './category_setting_exceptions.js';
import '../controls/collapse_radio_button.js';
import '../controls/settings_radio_group.js';
import '../settings_page/settings_subpage.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {SafeBrowsingSetting} from '../privacy_page/security/safe_browsing_types.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';
import {getCss as getSettingsSharedCss} from '../settings_shared_lit.css.js';

import {getCss as getSiteSettingsSharedCss} from './site_settings_shared_lit.css.js';
import {getHtml} from './v8_page.html.js';

const V8PageElementBase = SettingsViewMixinLit(
    I18nMixinLit(PrefServiceObserverMixinLit(CrLitElement)));

export class V8PageElement extends V8PageElementBase {
  static get is() {
    return 'settings-v8-page';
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

  static override get properties() {
    return {
      searchTerm_: {type: String},
      blockForUnfamiliarSitesSubLabel_: {type: String},
    };
  }

  protected accessor searchTerm_: string = '';
  protected accessor blockForUnfamiliarSitesSubLabel_: string = '';

  protected readonly enableBlockV8OptimizerOnUnfamiliarSites_: boolean =
      loadTimeData.getBoolean('enableBlockV8OptimizerOnUnfamiliarSites');

  override connectedCallback() {
    super.connectedCallback();
    this.addPrefObserver<
        SafeBrowsingSetting>('generated.safe_browsing', pref => {
      this.blockForUnfamiliarSitesSubLabel_ = this.i18n(
          pref.value === SafeBrowsingSetting.DISABLED ?
              'siteSettingsJavascriptOptimizerBlockedUnfamiliarSitesSafeBrowsingOffSubLabel' :
              'siteSettingsJavascriptOptimizerBlockedUnfamiliarSitesSubLabel');
    });
  }

  protected onSearchTermChanged_(e: CustomEvent<{value: string}>) {
    this.searchTerm_ = e.detail.value;
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-v8-page': V8PageElement;
  }
}

customElements.define(V8PageElement.is, V8PageElement);
