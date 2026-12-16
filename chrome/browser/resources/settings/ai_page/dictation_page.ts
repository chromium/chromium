// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/cr_shortcut_input/cr_shortcut_input.js';
import '../controls/settings_toggle_button.js';
import '../settings_page/settings_subpage.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import type {CrShortcutInputElement} from 'chrome://resources/cr_components/cr_shortcut_input/cr_shortcut_input.js';
// <if expr="_google_chrome">
import {assert} from 'chrome://resources/js/assert.js';
// </if>
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import type {Route} from '../router.js';
import {Router} from '../router.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {DictationBrowserProxyImpl} from './dictation_browser_proxy.js';
import {getCss} from './dictation_page.css.js';
import {getHtml} from './dictation_page.html.js';

export interface SettingsDictationPageElement {
  $: {
    dictationLearnMoreLabel: HTMLAnchorElement,
    shortcutInput: CrShortcutInputElement,
  };
}

const SettingsDictationPageElementBase =
    SettingsViewMixinLit(PrefServiceObserverMixinLit(CrLitElement));

/**
 * Element for the Talk to type (Dictation) settings page.
 * Handles configuration of the dictation hotkey and on-device speech model.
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

  static override get properties() {
    return {
      isOnDeviceSupported_: {type: Boolean},
      registeredShortcut_: {type: String},
    };
  }

  protected accessor isOnDeviceSupported_: boolean = false;
  protected accessor registeredShortcut_: string = '';

  protected readonly settingsRefresh2026Enabled_: boolean =
      loadTimeData.getString('settingsRefresh2026') !== '';
  protected readonly showOnDeviceSetting_: boolean =
      loadTimeData.getBoolean('showDictationOnDeviceSetting');
  // <if expr="_google_chrome">
  private readonly hasOnDeviceAiSubpage_: boolean =
      Boolean(Router.getInstance().getRoutes().ON_DEVICE_AI);
  protected readonly onDeviceSublabel_: string = this.hasOnDeviceAiSubpage_ ?
      '' :
      loadTimeData.getString('dictationOnDeviceSublabel');
  protected readonly onDeviceSublabelWithLink_: string =
      this.hasOnDeviceAiSubpage_ ?
      loadTimeData.getString('dictationOnDeviceSublabelWithLink') :
      '';
  // </if>
  // <if expr="not _google_chrome">
  protected readonly onDeviceSublabel_: string =
      loadTimeData.getString('dictationOnDeviceSublabel');
  protected readonly onDeviceSublabelWithLink_: string = '';
  // </if>

  override connectedCallback() {
    super.connectedCallback();
    this.addPrefObserver(
        'browser.voice_typing_hotkey', () => this.onPrefChanged_());
  }

  // SettingsViewMixinLit implementation.
  override currentRouteChanged(newRoute: Route, oldRoute?: Route) {
    super.currentRouteChanged(newRoute, oldRoute);
    if (this.showOnDeviceSetting_ &&
        newRoute === Router.getInstance().getRoutes().DICTATION) {
      this.updateOnDeviceModelSupported_();
    }
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }

  private async onPrefChanged_() {
    // We don't read the pref directly, as we want a formatted string that the
    // browser produces.
    this.registeredShortcut_ =
        await DictationBrowserProxyImpl.getInstance().getDictationShortcut();
  }

  private async updateOnDeviceModelSupported_() {
    this.isOnDeviceSupported_ = await DictationBrowserProxyImpl.getInstance()
                                    .getOnDeviceModelSupported();
  }

  protected onOnDeviceSubLabelLinkClicked_() {
    // <if expr="_google_chrome">
    const route = Router.getInstance().getRoutes().ON_DEVICE_AI;
    assert(route);
    Router.getInstance().navigateTo(route);
    // </if>
  }

  protected async onShortcutUpdated_(event: CustomEvent<string>) {
    // TODO(b/540531389): Add interaction metrics for hotkey changes.
    const shortcut = event.detail;
    await DictationBrowserProxyImpl.getInstance().setDictationShortcut(
        shortcut);
    this.registeredShortcut_ =
        await DictationBrowserProxyImpl.getInstance().getDictationShortcut();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-dictation-page': SettingsDictationPageElement;
  }
}

customElements.define(
    SettingsDictationPageElement.is, SettingsDictationPageElement);
