// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'settings-glic-web-actuation-section' displays the Auto Browse / Web
 * Actuation toggle and disclosure.
 */

import 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import '../controls/settings_toggle_button.js';
import '../icons.html.js';
// <if expr="_google_chrome">
import '../internal/icons.html.js';

// </if>

import {PrefService} from '/shared/settings/prefs2/pref_service.js';
import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsToggleButtonElement} from '../controls/settings_toggle_button.js';
import type {MetricsBrowserProxy} from '../metrics_browser_proxy.js';
import {MetricsBrowserProxyImpl} from '../metrics_browser_proxy.js';

import type {GlicBrowserProxy} from './glic_browser_proxy.js';
import {GlicBrowserProxyImpl} from './glic_browser_proxy.js';
import {getCss} from './glic_web_actuation_section.css.js';
import {getHtml} from './glic_web_actuation_section.html.js';

// Frontend-only synthetic prefs from settings_shared/prefs2/pref_service.ts
// (moved unchanged from glic_subpage): `web_actuation_enabled` mirrors the
// user pref `glic.user_enabled_actuation_on_web` via GlicHandler, whereas
// `web_actuation_disabled_for_enterprise` is a static ENFORCED/DEVICE_POLICY
// false placeholder shown when `isWebActuationDisabledForEnterprise` is true
// (`glic.actuation_on_web` / GeminiActOnWebSettings) so the user's stored
// toggle pref is preserved while enterprise policy locks the UI off.
export const WEB_ACTUATION_ENABLED_PREF_KEY =
    'synthetic.settings.glic.web_actuation_enabled';
export const WEB_ACTUATION_DISABLED_FOR_ENTERPRISE_PREF_KEY =
    'synthetic.settings.glic.web_actuation_disabled_for_enterprise';

const SettingsGlicWebActuationSectionElementBase = I18nMixinLit(
    WebUiListenerMixinLit(PrefServiceObserverMixinLit(CrLitElement)));

export class SettingsGlicWebActuationSectionElement extends
    SettingsGlicWebActuationSectionElementBase {
  static get is() {
    return 'settings-glic-web-actuation-section';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hidden: {
        type: Boolean,
        reflect: true,
        notify: true,
      },
      cardLayout: {type: Boolean, reflect: true},
      disallowedByAdmin: {type: Boolean},
      isWebActuationDisabledForEnterprise_: {type: Boolean},
      webActuationEnabledExpanded_: {type: Boolean},
    };
  }

  override accessor hidden: boolean = true;
  accessor cardLayout: boolean = false;
  accessor disallowedByAdmin: boolean = false;
  protected accessor isWebActuationDisabledForEnterprise_: boolean =
      loadTimeData.getBoolean('isWebActuationDisabledForEnterprise');
  protected accessor webActuationEnabledExpanded_: boolean = false;

  private browserProxy_: GlicBrowserProxy = GlicBrowserProxyImpl.getInstance();
  private metricsBrowserProxy_: MetricsBrowserProxy =
      MetricsBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();
    this.addPrefObserver(
        WEB_ACTUATION_ENABLED_PREF_KEY,
        (pref: chrome.settingsPrivate.PrefObject<boolean>) => {
          this.webActuationEnabledExpanded_ =
              !this.isWebActuationDisabledForEnterprise_ && pref.value;
        });
    this.addWebUiListener(
        'glic-web-actuation-disabled-for-enterprise-changed',
        (disabledForEnterprise: boolean) => {
          this.onWebActuationDisabledForEnterpriseChanged_(
              disabledForEnterprise);
        });
    this.addWebUiListener(
        'glic-web-actuation-toggle-visibility-changed',
        (visible: boolean) =>
            this.onWebActuationToggleVisibilityChanged_(visible));
    this.addWebUiListener(
        'glic-web-actuation-enabled-changed', async (enabled: boolean) => {
          await PrefService.getInstance().whenInitialized();
          if (!this.isConnected) {
            return;
          }
          PrefService.getInstance().setPrefValue(
              WEB_ACTUATION_ENABLED_PREF_KEY, enabled);
        });

    this.browserProxy_.getWebActuationToggleVisibility().then(
        (visible: boolean) => {
          if (this.isConnected) {
            this.onWebActuationToggleVisibilityChanged_(visible);
          }
        });

    Promise
        .all([
          this.browserProxy_.getWebActuationEnabled(),
          PrefService.getInstance().whenInitialized(),
        ])
        .then(([enabled]) => {
          if (this.isConnected) {
            PrefService.getInstance().setPrefValue(
                WEB_ACTUATION_ENABLED_PREF_KEY, enabled);
          }
        });
  }

  protected onWebActuationToggleSettingsBooleanControlChange_(
      event: CustomEvent<boolean>) {
    const target = event.target as SettingsToggleButtonElement;
    const enabled = target.checked;
    this.browserProxy_.setWebActuationEnabled(enabled);
    this.metricsBrowserProxy_.recordAction(loadTimeData.getString(
        enabled ? 'webActuationEnabledAction' : 'webActuationDisabledAction'));
  }

  protected onWebActuationEnabledExpandedChanged_(
      e: CustomEvent<{value: boolean}>) {
    this.webActuationEnabledExpanded_ = e.detail.value;
  }

  protected onWebActuationExpandClick_() {
    this.webActuationEnabledExpanded_ = !this.webActuationEnabledExpanded_;
  }

  protected onWebActuationSubLabelClick_(e: Event) {
    if ((e.target as HTMLElement).tagName !== 'A') {
      return;
    }
    e.preventDefault();
    e.stopPropagation();
    this.onWebActuationToggleSubLabelLinkClicked_();
  }

  protected onWebActuationToggleSubLabelLinkClicked_() {
    this.metricsBrowserProxy_.recordAction(
        loadTimeData.getString('webActuationLearnMoreAction'));
    OpenWindowProxyImpl.getInstance().openUrl(
        loadTimeData.getString('webActuationLearnMoreUrl'));
  }

  protected getWebActuationSubLabel_(): TrustedHTML {
    return this.i18nAdvanced('webActuationToggleSublabel', {
      attrs: ['aria-label', 'aria-description', 'target'],
    });
  }

  protected getWebActuationToggleConsider_(): TrustedHTML {
    return this.i18nAdvanced('webActuationToggleConsider2', {
      attrs: ['aria-label', 'aria-description', 'target'],
    });
  }

  private onWebActuationDisabledForEnterpriseChanged_(
      disabledForEnterprise: boolean) {
    this.isWebActuationDisabledForEnterprise_ = disabledForEnterprise;
    if (this.isWebActuationDisabledForEnterprise_) {
      this.webActuationEnabledExpanded_ = false;
    }
  }

  private onWebActuationToggleVisibilityChanged_(visible: boolean) {
    this.hidden = !visible;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-glic-web-actuation-section':
        SettingsGlicWebActuationSectionElement;
  }
}

customElements.define(
    SettingsGlicWebActuationSectionElement.is,
    SettingsGlicWebActuationSectionElement);
