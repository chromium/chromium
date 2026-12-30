// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'settings-downloads-page' is the settings page containing downloads
 * settings.
 */
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import '../controls/controlled_button.js';
import '../controls/settings_toggle_button.js';
import '../settings_page/settings_section.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {getDeepLinkSettingId, showDeepLinkedSetting} from '../search/deep_link.js';
import {getSearchManager} from '../search_settings.js';
import {SettingId} from '../setting_id.mojom-webui.js';
import type {SettingsPlugin} from '../settings_main/settings_plugin.js';

import type {DownloadsBrowserProxy} from './downloads_browser_proxy.js';
import {DownloadsBrowserProxyImpl} from './downloads_browser_proxy.js';
import {getCss} from './downloads_page.css.js';
import {getHtml} from './downloads_page.html.js';

const SettingsDownloadsPageElementBase =
    PrefServiceObserverMixinLit(WebUiListenerMixinLit(CrLitElement));

export class SettingsDownloadsPageElement extends
    SettingsDownloadsPageElementBase implements SettingsPlugin {
  static get is() {
    return 'settings-downloads-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      autoOpenDownloads_: {type: Boolean},

      // <if expr="not is_chromeos">
      downloadDefaultDirectoryPref_: {type: Object},
      // </if>

      // <if expr="is_chromeos">
      /**
       * The download location string that is suitable to display in the UI.
       */
      downloadLocation_: {type: String},
      // </if>

      settingsRefresh2026Enabled_: {type: Boolean},
    };
  }

  protected accessor autoOpenDownloads_: boolean = false;
  // <if expr="not is_chromeos">
  protected accessor downloadDefaultDirectoryPref_:
      chrome.settingsPrivate.PrefObject<string>|undefined = undefined;
  // </if>

  // <if expr="is_chromeos">
  protected accessor downloadLocation_: string = '';
  // </if>

  /**
   * Whether the user can toggle the option to display downloads when
   * they're done.
   */
  protected readonly downloadBubblePartialViewControlledByPref_: boolean =
      loadTimeData.getBoolean('downloadBubblePartialViewControlledByPref');
  protected accessor settingsRefresh2026Enabled_: boolean =
      loadTimeData.getString('settingsRefresh2026') !== '';

  private browserProxy_: DownloadsBrowserProxy =
      DownloadsBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    // <if expr="not is_chromeos">
    this.mirrorPref(
        'download.default_directory', 'downloadDefaultDirectoryPref_');
    // </if>

    // <if expr="is_chromeos">
    this.addPrefObserver<string>('download.default_directory', pref => {
      this.browserProxy_.getDownloadLocationText(pref.value).then(text => {
        this.downloadLocation_ = text;
      });
    });
    // </if>

    let initialized = false;
    this.addWebUiListener(
        'auto-open-downloads-changed', (autoOpen: boolean) => {
          this.autoOpenDownloads_ = autoOpen;
          // The auto-open clear button is hidden until initializeDownloads()
          // fires this event, so settings-main may have looked too early.
          if (!initialized) {
            initialized = true;
            if (autoOpen &&
                getDeepLinkSettingId() === SettingId.kAutoOpenFileTypes) {
              showDeepLinkedSetting(this);
            }
          }
        });

    this.browserProxy_.initializeDownloads();
  }

  protected onChangeDownloadsPathClick_() {
    this.browserProxy_.selectDownloadLocation();
  }

  protected onClearAutoOpenFileTypesClick_() {
    this.browserProxy_.resetAutoOpenFileTypes();
  }

  // SettingsPlugin implementation
  async searchContents(query: string) {
    const searchRequest = await getSearchManager().search(query, this);
    return searchRequest.getSearchResult();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-downloads-page': SettingsDownloadsPageElement;
  }
}

customElements.define(
    SettingsDownloadsPageElement.is, SettingsDownloadsPageElement);
