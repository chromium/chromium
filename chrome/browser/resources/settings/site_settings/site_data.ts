// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'settings-site-data' is the element for showing the
 * settings for site data under Site Settings.
 */
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import '../controls/collapse_radio_button.js';
import '../controls/settings_radio_group.js';
import '../settings_page/settings_subpage.js';
import './site_list.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsCollapseRadioButtonElement} from '../controls/collapse_radio_button.js';
import type {SettingsRadioGroupElement} from '../controls/settings_radio_group.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';
import {getCss as getSettingsSharedCss} from '../settings_shared_lit.css.js';

import {ContentSetting} from './constants.js';
import {getHtml} from './site_data.html.js';
import {getCss as getSiteSettingsSharedCss} from './site_settings_shared_lit.css.js';

export interface SettingsSiteDataElement {
  $: {
    defaultGroup: SettingsRadioGroupElement,
    defaultAllow: SettingsCollapseRadioButtonElement,
    defaultSessionOnly: SettingsCollapseRadioButtonElement,
    defaultBlock: SettingsCollapseRadioButtonElement,
  };
}

export type SiteDataElement = SettingsSiteDataElement;

const SettingsSiteDataElementBase =
    SettingsViewMixinLit(PrefServiceObserverMixinLit(CrLitElement));

export class SettingsSiteDataElement extends SettingsSiteDataElementBase {
  static get is() {
    return 'settings-site-data';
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
      /** Current search term. */
      searchTerm_: {type: String},

      exceptionListsReadOnly_: {type: Boolean},
      showDefaultBlockDialog_: {type: Boolean},
    };
  }

  protected accessor searchTerm_: string = '';
  protected accessor exceptionListsReadOnly_: boolean = false;
  protected accessor showDefaultBlockDialog_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();

    this.addPrefObserver<ContentSetting>(
        'generated.cookie_default_content_setting', pref => {
          this.onGeneratedPrefsUpdated_(pref);
        });
  }

  protected onSearchTermChanged_(e: CustomEvent<{value: string}>) {
    this.searchTerm_ = e.detail.value;
  }

  private onGeneratedPrefsUpdated_(
      pref: chrome.settingsPrivate.PrefObject<ContentSetting>) {
    // If the pref is managed this implies a content setting policy is present
    // and the exception lists should be disabled.
    this.exceptionListsReadOnly_ =
        pref.enforcement === chrome.settingsPrivate.Enforcement.ENFORCED;
  }

  protected onDefaultRadioChange_() {
    const selected = this.$.defaultGroup.selected;
    if (selected === ContentSetting.BLOCK) {
      this.showDefaultBlockDialog_ = true;
    } else {
      this.$.defaultGroup.sendPrefChange();
    }
  }

  protected onDefaultBlockDialogCancel_() {
    this.$.defaultGroup.resetToPrefValue();

    this.showDefaultBlockDialog_ = false;

    // Set focus back to the block button regardless of user interaction
    // with the dialog, as it was the entry point to the dialog.
    focusWithoutInk(this.$.defaultBlock);
  }

  protected onDefaultBlockDialogCancelClick_() {
    this.onDefaultBlockDialogCancel_();
  }

  protected onDefaultBlockDialogConfirmClick_() {
    this.$.defaultGroup.sendPrefChange();

    this.showDefaultBlockDialog_ = false;

    // Set focus back to the block button regardless of user interaction
    // with the dialog, as it was the entry point to the dialog.
    focusWithoutInk(this.$.defaultBlock);
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-site-data': SettingsSiteDataElement;
  }
}

customElements.define(SettingsSiteDataElement.is, SettingsSiteDataElement);
