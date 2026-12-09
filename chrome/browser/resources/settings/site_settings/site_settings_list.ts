// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../icons.html.js';
import '../privacy_icons.html.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {FocusConfig} from '../focus_config.js';
import {loadTimeData} from '../i18n_setup.js';
import type {Route} from '../router.js';
import {Router} from '../router.js';

import {ContentSetting, ContentSettingsTypes, CookieControlsMode, SettingsState} from './constants.js';
import type {SiteSettingsBrowserProxy} from './site_settings_browser_proxy.js';
import {SiteSettingsBrowserProxyImpl} from './site_settings_browser_proxy.js';
import {getCss} from './site_settings_list.css.js';
import {getHtml} from './site_settings_list.html.js';

export interface CategoryListItem {
  route: Route;
  id: ContentSettingsTypes;
  label: string;
  subLabel?: string;
  enabledLabel?: string;
  disabledLabel?: string;
  askLabel?: string;
  otherLabel?: string;
  shouldShow?: () => boolean;
}

export function defaultSettingLabel(
    setting: string, enabled: string, disabled: string, ask?: string,
    other?: string): string {
  if (setting === ContentSetting.BLOCK) {
    return disabled;
  }
  if (setting === ContentSetting.ALLOW) {
    return enabled;
  }
  if (setting === ContentSetting.ASK && ask) {
    return ask;
  }

  return other || enabled;
}

const SettingsSiteSettingsListElementBase = PrefServiceObserverMixinLit(
    WebUiListenerMixinLit(I18nMixinLit(CrLitElement)));

export class SettingsSiteSettingsListElement extends
    SettingsSiteSettingsListElementBase {
  static get is() {
    return 'settings-site-settings-list';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      categoryList: {type: Array},
      sensorsIcon_: {type: String},
    };
  }

  accessor categoryList: CategoryListItem[] = [];

  private categoryMap_: Map<ContentSettingsTypes, CategoryListItem> = new Map();
  private accessor sensorsIcon_: string = '';
  private browserProxy_: SiteSettingsBrowserProxy =
      SiteSettingsBrowserProxyImpl.getInstance();

  override connectedCallback() {
    this.addPrefObserver<SettingsState>(
        'generated.geolocation',
        pref => this.onGeneratedGeolocationChanged_(pref));
    this.addPrefObserver<SettingsState>(
        'generated.notification',
        pref => this.onGeneratedNotificationChanged_(pref));
    this.addPrefObserver<ContentSetting>(
        'generated.cookie_default_content_setting',
        pref => this.onGeneratedCookieDefaultContentSettingChanged_(pref));
    this.addPrefObserver<CookieControlsMode>(
        'profile.cookie_controls_mode',
        pref => this.onProfileCookieControlsModeChanged_(pref));
    this.addPrefObserver<boolean>(
        'compose.proactive_nudge_enabled',
        pref => this.onComposeProactiveNudgeEnabledChanged_(pref));

    this.addWebUiListener(
        'contentSettingCategoryChanged',
        (category: ContentSettingsTypes) =>
            this.refreshDefaultValueLabel_(category));

    // The protocol handlers have a separate enabled/disabled notifier.
    this.addWebUiListener('setHandlersEnabled', (enabled: boolean) => {
      this.updateDefaultValueLabel_(
          ContentSettingsTypes.PROTOCOL_HANDLERS,
          enabled ? ContentSetting.ALLOW : ContentSetting.BLOCK);
    });

    super.connectedCallback();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('categoryList')) {
      this.categoryMap_ =
          new Map(this.categoryList.map(item => [item.id, item]));
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('categoryList') && this.categoryList.length > 0) {
      Promise
          .all(this.categoryList.map(
              item => this.refreshDefaultValueLabel_(item.id)))
          .then(() => {
            this.fire('site-settings-list-labels-updated-for-testing');
          });

      if (this.categoryMap_.has(ContentSettingsTypes.PROTOCOL_HANDLERS)) {
        this.browserProxy_.observeProtocolHandlersEnabledState();
      }
    }
  }

  getFocusConfig(): FocusConfig {
    const focusConfig: FocusConfig = new Map();
    // Populate the |focusConfig| map with entries that correspond to subpage
    // trigger elements residing in this element's Shadow DOM.
    for (const item of this.categoryList) {
      focusConfig.set(item.route.path, () => {
        const toFocus =
            this.shadowRoot.querySelector<HTMLElement>(`#${item.id}`);
        assert(toFocus);
        focusWithoutInk(toFocus);
      });
    }
    return focusConfig;
  }

  private setSubLabel_(category: ContentSettingsTypes, subLabel: string) {
    const dataItem = this.categoryMap_.get(category);
    if (!dataItem || dataItem.subLabel === subLabel) {
      return;
    }
    dataItem.subLabel = subLabel;
    this.requestUpdate();
  }

  /**
   * @param category The category to refresh (fetch current value + update UI)
   * @return A promise firing after the label has been updated.
   */
  private refreshDefaultValueLabel_(category: ContentSettingsTypes):
      Promise<void> {
    // Default labels are not applicable to ZOOM_LEVELS, PDF, PROTECTED_CONTENT,
    // SITE_DATA, or OFFER_WRITING_HELP.
    if (category === ContentSettingsTypes.ZOOM_LEVELS ||
        category === ContentSettingsTypes.PROTECTED_CONTENT ||
        category === ContentSettingsTypes.PDF_DOCUMENTS ||
        category === ContentSettingsTypes.SITE_DATA ||
        category === ContentSettingsTypes.OFFER_WRITING_HELP ||
        // Updates to the cookies label are handled by a preference observer.
        category === ContentSettingsTypes.COOKIES) {
      return Promise.resolve();
    }

    if (category === ContentSettingsTypes.NOTIFICATIONS) {
      // Updates to the notifications label are handled by a preference
      // observer.
      return Promise.resolve();
    }

    if (category === ContentSettingsTypes.PERFORMANCE) {
      this.setSubLabel_(
          ContentSettingsTypes.PERFORMANCE,
          this.i18n('siteSettingsPerformanceSublabel'));
      return Promise.resolve();
    }

    if (!this.categoryMap_.has(category)) {
      return Promise.resolve();
    }

    return this.browserProxy_.getDefaultValueForContentType(category).then(
        defaultValue => {
          this.updateDefaultValueLabel_(category, defaultValue.setting);
          this.updateDefaultValueIcon_(category, defaultValue.setting);
        });
  }

  /**
   * Updates the sub-label for the given |category| to display a label that
   * corresponds to the given |setting|.
   */
  private updateDefaultValueLabel_(
      category: ContentSettingsTypes, setting: ContentSetting) {
    const dataItem = this.categoryMap_.get(category);
    if (!dataItem) {
      // |category| is not part of this list.
      return;
    }

    this.setSubLabel_(
        category,
        defaultSettingLabel(
            setting,
            dataItem.enabledLabel ? this.i18n(dataItem.enabledLabel) : '',
            dataItem.disabledLabel ? this.i18n(dataItem.disabledLabel) : '',
            dataItem.askLabel ? this.i18n(dataItem.askLabel) : undefined,
            dataItem.otherLabel ? this.i18n(dataItem.otherLabel) : undefined));
  }

  /**
   * Updates the icon for the given |category| that corresponds to the given
   * |setting|.
   */
  private updateDefaultValueIcon_(
      category: ContentSettingsTypes, setting: ContentSetting) {
    if (category !== ContentSettingsTypes.SENSORS) {
      return;
    }

    let sensorIcon = '';
    if (setting === ContentSetting.ASK) {
      sensorIcon = 'privacy:sensors-ask-custom';
    } else if (setting === ContentSetting.BLOCK) {
      sensorIcon = 'privacy:sensors-off';
    }
    this.sensorsIcon_ = sensorIcon;
  }

  // Static icons live in route.ts; Sensors overrides its icon dynamically
  // based on the current default setting.
  protected getIcon_(item: CategoryListItem): string {
    if (item.id === ContentSettingsTypes.SENSORS && this.sensorsIcon_) {
      return this.sensorsIcon_;
    }
    return item.route.getIcon();
  }

  /**
   * Update the geolocation link row label when the geolocation setting
   * description changes.
   */
  private onGeneratedGeolocationChanged_(
      pref: chrome.settingsPrivate.PrefObject<SettingsState>) {
    const state = pref.value;

    let label = 'siteSettingsLocationBlocked';
    if (state === SettingsState.LOUD) {
      label = 'siteSettingsLocationAskLoud';
    } else if (state === SettingsState.QUIET) {
      label = 'siteSettingsLocationAskQuiet';
    } else if (state === SettingsState.CPSS) {
      label = 'siteSettingsLocationAskCPSS';
    }
    this.setSubLabel_(ContentSettingsTypes.GEOLOCATION, this.i18n(label));
  }

  /**
   * Update the notifications link row label when the notifications setting
   * description changes.
   */
  private onGeneratedNotificationChanged_(
      pref: chrome.settingsPrivate.PrefObject<SettingsState>) {
    const state = pref.value;

    let label = 'siteSettingsNotificationsBlocked';
    if (state === SettingsState.LOUD) {
      label = 'siteSettingsNotificationsAskLoud';
    } else if (state === SettingsState.QUIET) {
      label = 'siteSettingsNotificationsAskQuiet';
    } else if (state === SettingsState.CPSS) {
      label = 'siteSettingsNotificationsAskCPSS';
    }
    this.setSubLabel_(ContentSettingsTypes.NOTIFICATIONS, this.i18n(label));
  }

  /**
   * Update the site data link row label when the default cookies content
   * setting changes.
   */
  private onGeneratedCookieDefaultContentSettingChanged_(
      pref: chrome.settingsPrivate.PrefObject<ContentSetting>) {
    const state = pref.value;

    let label;
    if (state === ContentSetting.ALLOW) {
      label = 'siteSettingsSiteDataAllowedSubLabel';
    } else if (state === ContentSetting.SESSION_ONLY) {
      label = 'siteSettingsSiteDataDeleteOnExitSubLabel';
    } else if (state === ContentSetting.BLOCK) {
      label = 'siteSettingsSiteDataBlockedSubLabel';
    }
    assert(label);
    this.setSubLabel_(ContentSettingsTypes.SITE_DATA, this.i18n(label));
  }

  /**
   * Update the third-party cookies link row label when the pref changes.
   */
  private onProfileCookieControlsModeChanged_(
      pref: chrome.settingsPrivate.PrefObject<CookieControlsMode>) {
    let label;
    const state = pref.value;
    if (state === CookieControlsMode.OFF ||
        state === CookieControlsMode.INCOGNITO_ONLY) {
      label = 'thirdPartyCookiesLinkRowSublabelEnabled';
    } else if (state === CookieControlsMode.BLOCK_THIRD_PARTY) {
      label = 'thirdPartyCookiesLinkRowSublabelDisabled';
    }
    assert(label);
    this.setSubLabel_(ContentSettingsTypes.COOKIES, this.i18n(label));
  }

  private onComposeProactiveNudgeEnabledChanged_(
      pref: chrome.settingsPrivate.PrefObject<boolean>) {
    if (!loadTimeData.getBoolean('enableComposeProactiveNudge')) {
      return;
    }

    const enabled = pref.value;

    const label = enabled ? 'siteSettingsOfferWritingHelpEnabledSublabel' :
                            'siteSettingsOfferWritingHelpDisabledSublabel';
    this.setSubLabel_(
        ContentSettingsTypes.OFFER_WRITING_HELP, this.i18n(label));
  }

  protected onLinkRowClick_(event: Event) {
    const index = Number((event.currentTarget as HTMLElement).dataset['index']);
    const item = this.categoryList[index];
    assert(item);
    Router.getInstance().navigateTo(item.route);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-site-settings-list': SettingsSiteSettingsListElement;
  }
}

customElements.define(
    SettingsSiteSettingsListElement.is, SettingsSiteSettingsListElement);
