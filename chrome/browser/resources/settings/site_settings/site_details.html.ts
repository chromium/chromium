// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ChooserType, ContentSettingsTypes} from './constants.js';
import type {SiteDetailsElement} from './site_details.js';

export function getHtml(this: SiteDetailsElement) {
  return html`<!--_html_template_start_-->
<settings-subpage .pageTitle="${this.pageTitle_}"
    route-path="${this.routePath}">
  <!-- Confirm reset settings dialog. -->
  <cr-dialog id="confirmResetSettings" close-text="$i18n{close}"
      @close="${this.onResetSettingsDialogClose_}">
    <div slot="title">$i18n{siteSettingsSiteResetDialogTitle}</div>
    <div slot="body">
      ${this.i18n('siteSettingsSiteResetConfirmation', this.pageTitle_)}
    </div>
    <div slot="button-container">
      <cr-button class="cancel-button" @click="${this.onCloseDialogClick_}">
        $i18n{cancel}
      </cr-button>
      <cr-button class="action-button" @click="${this.onResetSettingsClick_}">
        $i18n{siteSettingsSiteResetAll}
      </cr-button>
    </div>
  </cr-dialog>

  <!-- Confirm clear storage dialog. -->
  <cr-dialog id="confirmClearStorage" close-text="$i18n{close}"
      @close="${this.onClearStorageDialogClose_}">
    <div slot="title">
      $i18n{siteSettingsSiteDeleteStorageDialogTitle}
    </div>
    <div slot="body">
      ${this.i18n(
          'siteSettingsSiteClearStorageConfirmationNew', this.pageTitle_)}
      <div class="detail-list">
        <div class="detail">
          <cr-icon icon="all-sites:logout-custom" aria-hidden="true"
              role="presentation">
          </cr-icon>
          $i18n{siteSettingsSiteClearStorageSignOut}
        </div>
        <div class="detail">
          <cr-icon icon="all-sites:offline-custom" aria-hidden="true"
              role="presentation">
          </cr-icon>
          $i18n{siteSettingsSiteDeleteStorageOfflineData}
        </div>
        <div class="detail" id="adPersonalization">
          <cr-icon icon="all-sites:shoppingmode" aria-hidden="true"
              role="presentation">
          </cr-icon>
          $i18n{siteSettingsRemoveSiteAdPersonalization}
        </div>
      </div>
    </div>
    <div slot="button-container">
      <cr-button class="cancel-button" @click="${this.onCloseDialogClick_}">
        $i18n{cancel}
      </cr-button>
      <cr-button class="action-button" @click="${this.onClearStorageClick_}">
        $i18n{siteSettingsSiteClearStorage}
      </cr-button>
    </div>
  </cr-dialog>

  <div id="usage">
    <div id="usageHeader">
      <h2 class="first">$i18n{siteSettingsUsage}</h2>
    </div>
    <div class="list-frame">
      <div class="list-item" id="noStorage" ?hidden="${this.hasUsage_()}">
        <div class="start">$i18n{siteSettingsUsageNone}</div>
      </div>
      <div class="list-item" id="storage" ?hidden="${!this.hasUsage_()}">
        <div id="usageDetails">
          <div>
            <div id="storageText">
              <div id="storedData" ?hidden="${!this.storedData_}">
                ${this.storedData_}
              </div>
              <div ?hidden="${!this.hasDataAndCookies_()}">
                &nbsp;&middot;&nbsp;
              </div>
              <div id="numCookies" ?hidden="${!this.numCookies_}">
                ${this.numCookies_}
              </div>
            </div>
          </div>
        </div>
        <cr-button id="clearStorage" role="button" aria-disabled="false"
            @click="${this.onConfirmClearStorageClick_}"
            aria-label="$i18n{siteSettingsDelete}">
          $i18n{siteSettingsDelete}
        </cr-button>
      </div>
    </div>
  </div>

  <div class="cr-row first">
    <h2 class="flex">$i18n{siteSettingsPermissions}</h2>
    <cr-button id="resetSettingsButton" class="header-aligned-button"
        role="button" aria-disabled="false"
        @click="${this.onConfirmClearSettingsClick_}">
      $i18n{siteSettingsReset}
    </cr-button>
  </div>

  <div id="subAppsPermissionExplanation" class="cr-row continuation secondary"
      ?hidden="${!this.subAppsPermissionExplanation_}">
    <localized-link .localizedString="${this.subAppsPermissionExplanation_}"
        @link-clicked="${this.onSubAppPermissionExplanationLinkClicked_}">
    </localized-link>
  </div>

  <div id="permissionsList" class="list-frame">
    <hr id="permissionSeparator" hidden>
    <site-details-permission .category="${ContentSettingsTypes.GEOLOCATION}"
        icon="settings:location-on" label="$i18n{siteSettingsLocation}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.CAMERA}"
        icon="cr:videocam" label="$i18n{siteSettingsCamera}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.MIC}"
        icon="privacy:mic" label="$i18n{siteSettingsMic}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.SENSORS}"
        icon="privacy:sensors" label="$i18n{siteSettingsSensors}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.NOTIFICATIONS}"
        icon="privacy:notifications" label="$i18n{siteSettingsNotifications}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.JAVASCRIPT}"
        icon="privacy:code" label="$i18n{siteSettingsJavascript}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.IMAGES}"
        icon="privacy:imagesmode" label="$i18n{siteSettingsImages}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.POPUPS}"
        icon="cr:open-in-new" label="$i18n{siteSettingsPopups}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.ADS}"
        icon="privacy:web-asset" label="$i18n{siteSettingsAds}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.BACKGROUND_SYNC}"
        icon="cr:sync" label="$i18n{siteSettingsBackgroundSync}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.SOUND}"
        icon="privacy:volume-up" label="$i18n{siteSettingsSound}"
        .useAutomaticLabel="${this.blockAutoplayEnabled_}">
    </site-details-permission>
    <site-details-permission
        .category="${ContentSettingsTypes.AUTOMATIC_DOWNLOADS}"
        icon="cr:download" label="$i18n{siteSettingsAutomaticDownloads}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.MIDI_DEVICES}"
        icon="privacy:piano" label="$i18n{siteSettingsMidiDevices}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.USB_DEVICES}"
        icon="privacy:usb" label="$i18n{siteSettingsUsbDevices}"
        .chooserType="${ChooserType.USB_DEVICES}">
    </site-details-permission>
<if expr="enable_smart_card">
    ${this.enableSmartCardReadersContentSetting_ ? html`
      <site-details-permission
          .category="${ContentSettingsTypes.SMART_CARD_READERS}"
          icon="privacy:smart-card-reader"
          label="$i18n{siteSettingsSmartCardReaders}"
          .chooserType="${ChooserType.SMART_CARD_READERS_DEVICES}">
      </site-details-permission>
    ` : ''}
</if>
<if expr="is_chromeos">
    <site-details-permission .category="${ContentSettingsTypes.WEB_PRINTING}"
        icon="settings:print" label="$i18n{siteSettingsWebPrinting}">
    </site-details-permission>
</if>
    <site-details-permission .category="${ContentSettingsTypes.SERIAL_PORTS}"
        icon="privacy:developer-board" label="$i18n{siteSettingsSerialPorts}"
        .chooserType="${ChooserType.SERIAL_PORTS}">
    </site-details-permission>
    ${this.enableWebBluetoothNewPermissionsBackend_ ? html`
      <site-details-permission
          .category="${ContentSettingsTypes.BLUETOOTH_DEVICES}"
          icon="settings:bluetooth"
          .chooserType="${ChooserType.BLUETOOTH_DEVICES}"
          label="$i18n{siteSettingsBluetoothDevices}">
      </site-details-permission>
    ` : ''}
    <site-details-permission
        .category="${ContentSettingsTypes.FILE_SYSTEM_WRITE}"
        icon="privacy:file-save" label="$i18n{siteSettingsFileSystemWrite}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.HID_DEVICES}"
        .chooserType="${ChooserType.HID_DEVICES}" icon="privacy:videogame-asset"
        label="$i18n{siteSettingsHidDevices}">
    </site-details-permission>
<if expr="is_chromeos or is_win">
    <site-details-permission
        .category="${ContentSettingsTypes.PROTECTED_CONTENT}"
        icon="privacy:sync-saved-locally"
        label="$i18n{siteSettingsProtectedContentIdentifiers}">
    </site-details-permission>
</if>
    <site-details-permission .category="${ContentSettingsTypes.CLIPBOARD}"
        icon="privacy:content-paste" label="$i18n{siteSettingsClipboard}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.PAYMENT_HANDLER}"
        icon="privacy:credit-card" label="$i18n{siteSettingsPaymentHandler}">
    </site-details-permission>
    ${this.enableExperimentalWebPlatformFeatures_ ? html`
      <site-details-permission
          .category="${ContentSettingsTypes.BLUETOOTH_SCANNING}"
          icon="settings:bluetooth-searching"
          label="$i18n{siteSettingsBluetoothScanning}">
      </site-details-permission>
    ` : ''}
    <site-details-permission .category="${ContentSettingsTypes.MIXEDSCRIPT}"
        icon="privacy:warning" label="$i18n{siteSettingsInsecureContent}">
    </site-details-permission>
    <site-details-permission
        .category="${ContentSettingsTypes.JAVASCRIPT_OPTIMIZER}"
        .useBlockIfUnfamiliarLabelForDefault="${
            this.useBlockIfUnfamiliarLabelForV8OptimizerDefault_}"
        icon="privacy:v8" label="$i18n{siteSettingsJavascriptOptimizer}">
    </site-details-permission>
    <site-details-permission
        .category="${ContentSettingsTypes.FEDERATED_IDENTITY_API}"
        icon="privacy:account-circle"
        label="$i18n{siteSettingsFederatedIdentityApi}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.AR}"
        icon="privacy:cardboard" label="$i18n{siteSettingsAr}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.VR}"
        icon="privacy:cardboard" label="$i18n{siteSettingsVr}">
    </site-details-permission>
    ${this.enableHandTrackingContentSetting_ ? html`
      <site-details-permission .category="${ContentSettingsTypes.HAND_TRACKING}"
          icon="privacy:hand-gesture" label="$i18n{siteSettingsHandTracking}">
      </site-details-permission>
    ` : ''}
    <site-details-permission .category="${ContentSettingsTypes.IDLE_DETECTION}"
        icon="settings:devices" label="$i18n{siteSettingsIdleDetection}">
    </site-details-permission>
    <site-details-permission
        .category="${ContentSettingsTypes.WINDOW_MANAGEMENT}"
        icon="privacy:select-window"
        label="$i18n{siteSettingsWindowManagement}">
    </site-details-permission>
    <site-details-permission .category="${ContentSettingsTypes.LOCAL_FONTS}"
        icon="privacy:font-download" label="$i18n{fonts}">
    </site-details-permission>
    <site-details-permission
        .category="${ContentSettingsTypes.AUTO_PICTURE_IN_PICTURE}"
        icon="settings:picture-in-picture"
        label="$i18n{siteSettingsAutoPictureInPicture}">
    </site-details-permission>
    ${this.enableCapturedSurfaceControl_ ? html`
      <site-details-permission
          .category="${ContentSettingsTypes.CAPTURED_SURFACE_CONTROL}"
          icon="settings:touchpad-mouse"
          label="$i18n{siteSettingsCapturedSurfaceControl}">
      </site-details-permission>
    ` : ''}
    <site-details-permission
        .category="${ContentSettingsTypes.AUTOMATIC_FULLSCREEN}"
        icon="cr:fullscreen" label="$i18n{siteSettingsAutomaticFullscreen}">
    </site-details-permission>
    ${this.enableKeyboardLockPrompt_ ? html`
      <site-details-permission .category="${ContentSettingsTypes.KEYBOARD_LOCK}"
          icon="settings20:keyboard-lock"
          label="$i18n{siteSettingsKeyboardLock}">
      </site-details-permission>
    ` : ''}
    ${this.enableWebAppInstallation_ ? html`
      <site-details-permission
          .category="${ContentSettingsTypes.WEB_APP_INSTALLATION}"
          icon="settings:install-desktop"
          label="$i18n{siteSettingsWebAppInstallation}">
      </site-details-permission>
    ` : ''}
    ${this.enableLocalNetworkAccessSetting_ ? html`
      <site-details-permission .category="${ContentSettingsTypes.LOCAL_NETWORK}"
          icon="settings20:router" label="$i18n{siteSettingsLocalNetwork}">
      </site-details-permission>
      <site-details-permission
          .category="${ContentSettingsTypes.LOOPBACK_NETWORK}"
          icon="settings20:desktop-windows"
          label="$i18n{siteSettingsLoopbackNetwork}">
      </site-details-permission>
    ` : ''}
  </div>
</settings-subpage>
<!--_html_template_end_-->`;
}
