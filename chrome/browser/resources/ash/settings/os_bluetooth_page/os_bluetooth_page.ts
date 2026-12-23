// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * Settings page for managing Bluetooth properties and devices. This page
 * provides a high-level summary and routing to subpages
 */

import 'chrome://resources/polymer/v3_0/iron-flex-layout/iron-flex-layout-classes.js';
import 'chrome://resources/ash/common/cr_elements/cr_icon_button/cr_icon_button.js';
import '../settings_shared.css.js';
import '../os_settings_page/os_settings_animated_pages.js';
import '../os_settings_page/os_settings_subpage.js';
import '../os_settings_page/settings_card.js';
import './os_bluetooth_summary.js';
import './os_bluetooth_pairing_dialog.js';
// This import is necessary to have since the devices subpage is the default
// page for the Bluetooth section.
// TODO(crbug.com/309808834) Remove this import once the Bluetooth L1 page is
// revamped with up-leveled content.
import './os_bluetooth_devices_subpage.js';

import {getBluetoothConfig} from 'chrome://resources/ash/common/bluetooth/cros_bluetooth_config.js';
import {I18nMixin} from 'chrome://resources/ash/common/cr_elements/i18n_mixin.js';
import type {BluetoothSystemProperties} from 'chrome://resources/mojo/chromeos/ash/services/bluetooth_config/public/mojom/cros_bluetooth_config.mojom-webui.js';
import {BluetoothModificationState, BluetoothSystemState, SystemPropertiesObserverReceiver} from 'chrome://resources/mojo/chromeos/ash/services/bluetooth_config/public/mojom/cros_bluetooth_config.mojom-webui.js';
import {PolymerElement} from 'chrome://resources/polymer/v3_0/polymer/polymer_bundled.min.js';

import {Section} from '../mojom-webui/routes.mojom-webui.js';
import {PrefsMixin} from '../prefs/prefs_mixin.js';

import {getTemplate} from './os_bluetooth_page.html.js';

const SettingsBluetoothPageElementBase = PrefsMixin(I18nMixin(PolymerElement));

export class SettingsBluetoothPageElement extends
    SettingsBluetoothPageElementBase {
  static get is() {
    return 'os-settings-bluetooth-page' as const;
  }

  static get template() {
    return getTemplate();
  }

  static get properties() {
    return {
      section_: {
        type: Number,
        value: Section.kBluetooth,
        readOnly: true,
      },

      systemProperties_: Object,

      shouldShowPairingDialog_: {
        type: Boolean,
        value: false,
      },

      /**
       * Set by Saved Devices subpage. Controls spinner and loading label
       * visibility in the subpage.
       */
      showSavedDevicesLoadingIndicators_: Boolean,
    };
  }

  declare private section_: Section;
  declare private showSavedDevicesLoadingIndicators_: boolean;
  declare private shouldShowPairingDialog_: boolean;
  declare private systemProperties_: BluetoothSystemProperties;
  private systemPropertiesObserverReceiver_: SystemPropertiesObserverReceiver;

  constructor() {
    super();

    this.systemPropertiesObserverReceiver_ =
        new SystemPropertiesObserverReceiver(this);
  }

  override connectedCallback(): void {
    super.connectedCallback();
    getBluetoothConfig().observeSystemProperties(
        this.systemPropertiesObserverReceiver_.$.bindNewPipeAndPassRemote());
  }

  /**
   * SystemPropertiesObserverInterface override
   */
  onPropertiesUpdated(properties: BluetoothSystemProperties): void {
    this.systemProperties_ = properties;
    if (!this.canModifyBluetooth_()) {
      this.shouldShowPairingDialog_ = false;
    }
  }

  private canModifyBluetooth_(): boolean {
    return !!this.systemProperties_ &&
        this.systemProperties_.modificationState ===
        BluetoothModificationState.kCanModifyBluetooth;
  }

  private onStartPairing_(): void {
    if (!this.canModifyBluetooth_()) {
      return;
    }
    this.shouldShowPairingDialog_ = true;
  }

  private onClosePairingDialog_(): void {
    this.shouldShowPairingDialog_ = false;
  }

  private shouldShowPairNewDevice_(): boolean {
    return this.canModifyBluetooth_() &&
        this.systemProperties_.systemState === BluetoothSystemState.kEnabled;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    [SettingsBluetoothPageElement.is]: SettingsBluetoothPageElement;
  }
}

customElements.define(
    SettingsBluetoothPageElement.is, SettingsBluetoothPageElement);
