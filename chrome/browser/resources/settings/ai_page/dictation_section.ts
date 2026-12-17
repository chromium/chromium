// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/cr_shortcut_input/cr_shortcut_input.js';
import '../controls/settings_toggle_button.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import type {CrShortcutInputElement} from 'chrome://resources/cr_components/cr_shortcut_input/cr_shortcut_input.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import type {Route} from '../router.js';
// clang-format off
// <if expr="_google_chrome">
import {Router} from '../router.js';
// </if>
// clang-format on
import {RouteObserverMixinLit} from '../router.js';

import {DictationBrowserProxyImpl} from './dictation_browser_proxy.js';
import {getCss} from './dictation_section.css.js';
import {getHtml} from './dictation_section.html.js';

export interface SettingsDictationSectionElement {
  $: {
    shortcutInput: CrShortcutInputElement,
  };
}

const SettingsDictationSectionElementBase =
    RouteObserverMixinLit(PrefServiceObserverMixinLit(CrLitElement));

/**
 * Talk to type (Dictation) controls that settings pages can embed.
 * Handles configuration of the dictation hotkey and on-device speech model.
 */
export class SettingsDictationSectionElement extends
    SettingsDictationSectionElementBase {
  static get is() {
    return 'settings-dictation-section';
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

  /**
   * The route of the page hosting this section. Must be set before connecting.
   * On-device model support is queried whenever this route becomes current.
   */
  route: Route|null = null;
  protected readonly showOnDeviceSetting_: boolean =
      loadTimeData.getBoolean('showDictationOnDeviceSetting');
  protected readonly onDeviceSublabel_: string;
  protected readonly onDeviceSublabelWithLink_: string;

  constructor() {
    super();
    // <if expr="_google_chrome">
    const hasOnDeviceAiSubpage =
        Boolean(Router.getInstance().getRoutes().ON_DEVICE_AI);
    this.onDeviceSublabel_ = hasOnDeviceAiSubpage ?
        '' :
        loadTimeData.getString('dictationOnDeviceSublabel');
    this.onDeviceSublabelWithLink_ = hasOnDeviceAiSubpage ?
        loadTimeData.getString('dictationOnDeviceSublabelWithLink') :
        '';
    // </if>
    // <if expr="not _google_chrome">
    this.onDeviceSublabel_ =
        loadTimeData.getString('dictationOnDeviceSublabel');
    this.onDeviceSublabelWithLink_ = '';
    // </if>
  }

  override connectedCallback() {
    assert(this.route);
    super.connectedCallback();
    this.addPrefObserver(
        'browser.voice_typing_hotkey', () => this.onPrefChanged_());
  }

  // RouteObserverMixinLit implementation.
  override currentRouteChanged(newRoute: Route, _oldRoute?: Route) {
    if (this.showOnDeviceSetting_ && newRoute === this.route) {
      this.updateOnDeviceModelSupported_();
    }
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
    'settings-dictation-section': SettingsDictationSectionElement;
  }
}

customElements.define(
    SettingsDictationSectionElement.is, SettingsDictationSectionElement);
