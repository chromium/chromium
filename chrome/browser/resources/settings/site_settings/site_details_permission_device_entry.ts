// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'site-details-permission-device-entry' shows a single device for a given
 * chooser exception.
 */
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '/shared/settings/controls/cr_policy_pref_indicator.js';

import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ChooserType} from './constants.js';
import {getCss} from './site_details_permission_device_entry.css.js';
import {getHtml} from './site_details_permission_device_entry.html.js';
import type {ChooserException, SiteException} from './site_settings_browser_proxy.js';
import {SiteSettingsBrowserProxyImpl} from './site_settings_browser_proxy.js';

export interface SiteDetailsPermissionDeviceEntryElement {
  $: {
    resetSite: HTMLElement,
  };
}

export class SiteDetailsPermissionDeviceEntryElement extends CrLitElement {
  static get is() {
    return 'site-details-permission-device-entry';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * The chooser exception to display in the widget.
       */
      exception: {type: Object},
    };
  }

  accessor exception: ChooserException = {
    chooserType: ChooserType.NONE,
    displayName: '',
    object: {},
    sites: [],
  };

  /**
   * Get the SiteException that is enforced from |this.exception.sites| if any.
   */
  private getPolicySite_(): SiteException|null {
    return this.exception.sites.find(site => {
      return site.enforcement === chrome.settingsPrivate.Enforcement.ENFORCED &&
          !!site.controlledBy;
    }) ||
        null;
  }

  protected getPolicyPref_(): chrome.settingsPrivate.PrefObject {
    const site = this.getPolicySite_();
    assert(site);
    return {
      key: '',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
      enforcement: site.enforcement!,
      controlledBy: site.controlledBy,
    };
  }

  protected shouldShowPolicyPrefIndicator_(): boolean {
    return !!this.getPolicySite_();
  }

  protected onResetButtonClick_() {
    const site = this.exception.sites[0];
    assert(site);
    SiteSettingsBrowserProxyImpl.getInstance().resetChooserExceptionForSite(
        this.exception.chooserType, site.origin, this.exception.object);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'site-details-permission-device-entry':
        SiteDetailsPermissionDeviceEntryElement;
  }
}

customElements.define(
    SiteDetailsPermissionDeviceEntryElement.is,
    SiteDetailsPermissionDeviceEntryElement);
