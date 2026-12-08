// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsPrivacyPageIndexElement} from './privacy_page_index.js';

export function getHtml(this: SettingsPrivacyPageIndexElement) {
  return html`<!--_html_template_start_-->
<cr-view-manager id="viewManager" class="cr-centered-card-container"
    ?show-all="${this.shouldShowAll}">

  ${this.isPrivacyGuideAvailable ? html`
    <settings-section slot="view" id="privacyGuidePromo" page-title=""
        ?hidden="${!this.showPrivacyGuidePromo_}">
      <settings-privacy-guide-promo></settings-privacy-guide-promo>
    </settings-section>
  ` : ''}

  ${this.shouldShowPage_(this.pageVisibility_.safetyHub) ? html`
    ${this.shouldRenderView_(this.routes_.PRIVACY) ? html`
      <settings-safety-hub-entry-point slot="view" id="safetyHubEntryPoint">
      </settings-safety-hub-entry-point>
    ` : ''}

    ${this.shouldRenderView_(this.routes_.SAFETY_HUB) ? html`
      <!-- TODO(crbug.com/40267370): Make the page searchable.-->
      <settings-safety-hub-page slot="view" id="safetyHub" no-search
          data-parent-view-id="safetyHubEntryPoint"
          route-path="${this.routes_.SAFETY_HUB.path}">
      </settings-safety-hub-page>
    ` : ''}
  ` : ''}

  ${this.shouldRenderPrivacyView_() ? html`
    <settings-privacy-page slot="view" id="privacy"
        route-path="${this.routes_.PRIVACY.path}">
    </settings-privacy-page>
  ` : ''}

  <!-- Keep entries below sorted based on the route name. -->

  ${this.shouldRenderView_(this.routes_.COOKIES) ? html`
    <settings-cookies-page slot="view" id="cookies"
        data-parent-view-id="privacy" route-path="${this.routes_.COOKIES.path}">
    </settings-cookies-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SECURITY) ? html`
    <settings-security-page slot="view" id="security"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SECURITY.path}">
    </settings-security-page>
  ` : ''}

  ${this.enableSecurityKeysSubpage_ &&
          this.shouldRenderView_(this.routes_.SECURITY_KEYS) ?
      html`
    <security-keys-subpage slot="view" id="securityKeys"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SECURITY_KEYS.path}">
    </security-keys-subpage>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS) ? html`
    <settings-site-settings-page slot="view" id="siteSettings"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS.path}">
    </settings-site-settings-page>
  ` : ''}

  ${this.enableSafeBrowsingSubresourceFilter_ &&
          this.shouldRenderView_(this.routes_.SITE_SETTINGS_ADS) ?
      html`
    <settings-ads-page slot="view" id="siteSettingsAds"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_ADS.path}">
    </settings-ads-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_ALL) ? html`
    <all-sites slot="view" id="siteSettingsAll" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_ALL.path}">
    </all-sites>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_AR) ? html`
    <settings-ar-page slot="view" id="siteSettingsAr"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_AR.path}">
    </settings-ar-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_AUTO_VERIFY) ? html`
    <settings-anti-abuse-page slot="view" id="siteSettingsAutoVerify"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_AUTO_VERIFY.path}">
    </settings-anti-abuse-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_AUTO_PICTURE_IN_PICTURE) ?
      html`
    <settings-auto-picture-in-picture-page slot="view"
        id="siteSettingsAutoPictureInPicture" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_AUTO_PICTURE_IN_PICTURE.path}">
    </settings-auto-picture-in-picture-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_AUTOMATIC_DOWNLOADS) ?
      html`
    <settings-automatic-downloads-page slot="view"
        id="siteSettingsAutomaticDownloads" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_AUTOMATIC_DOWNLOADS.path}">
    </settings-automatic-downloads-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_AUTOMATIC_FULLSCREEN) ?
      html`
    <settings-automatic-full-screen-page slot="view"
        id="siteSettingsAutomaticFullscreen" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_AUTOMATIC_FULLSCREEN.path}">
    </settings-automatic-full-screen-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_BACKGROUND_SYNC) ?
      html`
    <settings-background-sync-page slot="view" id="siteSettingsBackgroundSync"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_BACKGROUND_SYNC.path}">
    </settings-background-sync-page>
  ` : ''}

  ${this.enableWebBluetoothNewPermissionsBackend_ &&
          this.shouldRenderView_(
              this.routes_.SITE_SETTINGS_BLUETOOTH_DEVICES) ?
      html`
    <settings-bluetooth-devices-page slot="view"
        id="siteSettingsBluetoothDevices"
        route-path="${this.routes_.SITE_SETTINGS_BLUETOOTH_DEVICES.path}"
        data-parent-view-id="privacy">
    </settings-bluetooth-devices-page>
  ` : ''}

  ${this.enableExperimentalWebPlatformFeatures_ &&
          this.shouldRenderView_(
              this.routes_.SITE_SETTINGS_BLUETOOTH_SCANNING) ?
      html`
    <settings-bluetooth-scanning-page slot="view"
        id="siteSettingsBluetoothScanning" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_BLUETOOTH_SCANNING.path}">
    </settings-bluetooth-scanning-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_CAMERA) ? html`
    <settings-camera-page slot="view" id="siteSettingsCamera"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_CAMERA.path}">
    </settings-camera-page>
  ` : ''}

  ${this.enableCapturedSurfaceControl_ &&
          this.shouldRenderView_(
              this.routes_.SITE_SETTINGS_CAPTURED_SURFACE_CONTROL) ?
      html`
    <settings-captured-surface-control-page slot="view"
        id="siteSettingsCapturedSurfaceControl" data-parent-view-id="privacy"
        route-path="${
            this.routes_.SITE_SETTINGS_CAPTURED_SURFACE_CONTROL.path}">
    </settings-captured-surface-control-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_CLIPBOARD) ? html`
    <settings-clipboard-page slot="view" id="siteSettingsClipboard"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_CLIPBOARD.path}">
    </settings-clipboard-page>
  ` : ''}

  ${this.enableFederatedIdentityApiContentSetting_ &&
          this.shouldRenderView_(
              this.routes_.SITE_SETTINGS_FEDERATED_IDENTITY_API) ?
      html`
    <settings-federated-identity-api-page slot="view"
        id="siteSettingsFederatedIdentityApi"
        route-path="${this.routes_.SITE_SETTINGS_FEDERATED_IDENTITY_API.path}"
        data-parent-view-id="privacy">
    </settings-federated-identity-api-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_FILE_SYSTEM_WRITE) ?
      html`
    <settings-filesystem-page slot="view" id="siteSettingsFilesystemWrite"
        route-path="${this.routes_.SITE_SETTINGS_FILE_SYSTEM_WRITE.path}"
        data-parent-view-id="privacy">
    </settings-filesystem-page>
  ` : ''}

  ${this.enablePersistentPermissions_ &&
          this.shouldRenderView_(
              this.routes_.SITE_SETTINGS_FILE_SYSTEM_WRITE_DETAILS) ?
      html`
    <file-system-site-details slot="view"
        id="siteSettingsFilesystemWriteDetails" route-path="${
            this.routes_.SITE_SETTINGS_FILE_SYSTEM_WRITE_DETAILS.path}"
        data-parent-view-id="privacy">
    </file-system-site-details>
  ` : ''}

  ${this.enableHandTrackingContentSetting_ &&
          this.shouldRenderView_(this.routes_.SITE_SETTINGS_HAND_TRACKING) ?
      html`
    <settings-hand-tracking-page slot="view" id="siteSettingsHandTracking"
        route-path="${this.routes_.SITE_SETTINGS_HAND_TRACKING.path}"
        data-parent-view-id="privacy">
    </settings-hand-tracking-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_HANDLERS) ? html`
    <protocol-handlers slot="view" id="siteSettingsHandlers"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_HANDLERS.path}">
    </protocol-handlers>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_HID_DEVICES) ? html`
    <settings-hid-devices-page slot="view" id="siteSettingsHidDevices"
        route-path="${this.routes_.SITE_SETTINGS_HID_DEVICES.path}"
        data-parent-view-id="privacy">
    </settings-hid-devices-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_IDLE_DETECTION) ? html`
    <settings-idle-detection-page slot="view" id="siteSettingsIdleDetection"
        route-path="${this.routes_.SITE_SETTINGS_IDLE_DETECTION.path}"
        data-parent-view-id="privacy">
    </settings-idle-detection-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_IMAGES) ? html`
    <settings-images-page slot="view" id="siteSettingsImages"
        route-path="${this.routes_.SITE_SETTINGS_IMAGES.path}"
        data-parent-view-id="privacy">
    </settings-images-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_MIXEDSCRIPT) ? html`
    <settings-insecure-content-page slot="view" id="siteSettingsMixedscript"
        route-path="${this.routes_.SITE_SETTINGS_MIXEDSCRIPT.path}"
        data-parent-view-id="privacy">
    </settings-insecure-content-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_JAVASCRIPT) ? html`
    <settings-javascript-page slot="view" id="siteSettingsJavascript"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_JAVASCRIPT.path}">
    </settings-javascript-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_JAVASCRIPT_OPTIMIZER) ?
      html`
    <settings-v8-page slot="view" id="siteSettingsJavascriptOptimizer"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_JAVASCRIPT_OPTIMIZER.path}">
    </settings-v8-page>
  ` : ''}

  ${this.enableKeyboardLockPrompt_ &&
          this.shouldRenderView_(this.routes_.SITE_SETTINGS_KEYBOARD_LOCK) ?
      html`
    <settings-keyboard-lock-page slot="view" id="siteSettingsKeyboardLock"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_KEYBOARD_LOCK.path}">
    </settings-keyboard-lock-page>
  ` : ''}

  ${this.enableLocalNetworkAccessSetting_ ? html`
    ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_LOCAL_NETWORK) ?
        html`
      <settings-local-network-page slot="view" id="siteSettingsLocalNetwork"
          data-parent-view-id="privacy"
          route-path="${this.routes_.SITE_SETTINGS_LOCAL_NETWORK.path}">
      </settings-local-network-page>
    ` : ''}
    ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_LOOPBACK_NETWORK) ?
        html`
      <settings-loopback-network-page slot="view"
          id="siteSettingsLoopbackNetwork" data-parent-view-id="privacy"
          route-path="${this.routes_.SITE_SETTINGS_LOOPBACK_NETWORK.path}">
      </settings-loopback-network-page>
    ` : ''}
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_LOCAL_FONTS) ? html`
    <settings-local-fonts-page slot="view" id="siteSettingsLocalFonts"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_LOCAL_FONTS.path}">
    </settings-local-fonts-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_LOCATION) ? html`
    <settings-geolocation-page slot="view" id="siteSettingsLocation"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_LOCATION.path}">
    </settings-geolocation-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_MICROPHONE) ? html`
    <settings-microphone-page slot="view" id="siteSettingsMicrophone"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_MICROPHONE.path}">
    </settings-microphone-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_MIDI_DEVICES) ? html`
    <settings-midi-devices-page slot="view" id="siteSettingsMidiDevices"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_MIDI_DEVICES.path}">
    </settings-midi-devices-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_NOTIFICATIONS) ? html`
    <settings-notifications-page slot="view" id="siteSettingsNotifications"
        route-path="${this.routes_.SITE_SETTINGS_NOTIFICATIONS.path}"
        data-parent-view-id="privacy">
    </settings-notifications-page>
  ` : ''}

  ${this.enablePaymentHandlerContentSetting_ &&
          this.shouldRenderView_(this.routes_.SITE_SETTINGS_PAYMENT_HANDLER) ?
      html`
    <settings-payment-handler-page slot="view" id="siteSettingsPaymentHandler"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_PAYMENT_HANDLER.path}">
    </settings-payment-handler-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_PDF_DOCUMENTS) ? html`
    <settings-pdf-documents-page slot="view" id="siteSettingsPdfDocuments"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_PDF_DOCUMENTS.path}">
    </settings-pdf-documents-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_POPUPS) ? html`
    <settings-popups-page slot="view" id="siteSettingsPopups"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_POPUPS.path}">
    </settings-popups-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_PROTECTED_CONTENT) ?
      html`
    <settings-protected-content-page slot="view"
        id="siteSettingsProtectedContent" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_PROTECTED_CONTENT.path}">
    </settings-protected-content-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_SENSORS) ? html`
    <settings-sensors-page slot="view" id="siteSettingsSensors"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_SENSORS.path}">
    </settings-sensors-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_SERIAL_PORTS) ? html`
    <settings-serial-ports-page slot="view" id="siteSettingsSerialPorts"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_SERIAL_PORTS.path}">
    </settings-serial-ports-page>
  ` : ''}

<if expr="enable_smart_card">
  ${this.enableSmartCardReadersContentSetting_ &&
          this.shouldRenderView_(
              this.routes_.SITE_SETTINGS_SMART_CARD_READERS) ?
      html`
    <settings-smart-card-readers-page slot="view"
        id="siteSettingsSmartCardReaders" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_SMART_CARD_READERS.path}">
    </settings-smart-card-readers-page>
  ` : ''}
</if>

<if expr="is_chromeos">
  ${this.enableWebPrintingContentSetting_ &&
          this.shouldRenderView_(this.routes_.SITE_SETTINGS_WEB_PRINTING) ?
      html`
    <settings-web-printing-page slot="view" id="siteSettingsWebPrinting"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_WEB_PRINTING.path}">
    </settings-web-printing-page>
  ` : ''}
</if>

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_SOUND) ? html`
    <settings-sound-page slot="view" id="siteSettingsSound"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_SOUND.path}">
    </settings-sound-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_SITE_DATA) ? html`
    <settings-site-data slot="view" id="siteSettingsSiteData"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_SITE_DATA.path}">
    </settings-site-data>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_SITE_DETAILS) ? html`
    <site-details slot="view" id="siteSettingsSiteDetails"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_SITE_DETAILS.path}">
    </site-details>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_STORAGE_ACCESS) ? html`
    <settings-storage-access-page slot="view" id="siteSettingsStorageAccess"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_STORAGE_ACCESS.path}">
    </settings-storage-access-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_USB_DEVICES) ? html`
    <settings-usb-devices-page slot="view" id="siteSettingsUsbDevices"
        route-path="${this.routes_.SITE_SETTINGS_USB_DEVICES.path}"
        data-parent-view-id="privacy">
    </settings-usb-devices-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_VR) ? html`
    <settings-vr-page slot="view" id="siteSettingsVr"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_VR.path}">
    </settings-vr-page>
  ` : ''}

  ${this.enableWebAppInstallation_ &&
          this.shouldRenderView_(
              this.routes_.SITE_SETTINGS_WEB_APP_INSTALLATION) ?
      html`
    <settings-web-applications-page slot="view"
        id="siteSettingsWebAppInstallation" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_WEB_APP_INSTALLATION.path}">
    </settings-web-applications-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_WINDOW_MANAGEMENT) ?
      html`
    <settings-window-management-page slot="view"
        id="siteSettingsWindowManagement" data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_WINDOW_MANAGEMENT.path}">
    </settings-window-management-page>
  ` : ''}

  ${this.shouldRenderView_(this.routes_.SITE_SETTINGS_ZOOM_LEVELS) ? html`
    <zoom-levels slot="view" id="siteSettingsZoomLevels"
        data-parent-view-id="privacy"
        route-path="${this.routes_.SITE_SETTINGS_ZOOM_LEVELS.path}">
    </zoom-levels>
  ` : ''}

</cr-view-manager>
<!--_html_template_end_-->`;
}
