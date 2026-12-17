// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'site-details-permission' handles showing the state of one permission, such
 * as Geolocation, for a given origin.
 */
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import './site_details_permission_device_entry.js';

import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {getCss as getMdSelectLitCss} from 'chrome://resources/cr_elements/md_select_lit.css.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert, assertNotReached, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {sanitizeInnerHtml} from 'chrome://resources/js/parse_html_subset.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {getCss as getSettingsSharedCss} from '../settings_shared_lit.css.js';

import {ChooserType, ContentSetting, ContentSettingsTypes, SiteSettingSource} from './constants.js';
import {getHtml} from './site_details_permission.html.js';
import type {ChooserException, RawChooserException, RawSiteException} from './site_settings_browser_proxy.js';
import {SiteSettingsMixinLit} from './site_settings_mixin_lit.js';

export interface SiteDetailsPermissionElement {
  $: {
    details: HTMLElement,
    permission: HTMLSelectElement,
    permissionItem: HTMLElement,
  };
}

function isNonDefaultAsk(
    setting: ContentSetting, source: SiteSettingSource): boolean {
  if (setting !== ContentSetting.ASK || source === SiteSettingSource.DEFAULT) {
    return false;
  }

  assert(
      source === SiteSettingSource.EXTENSION ||
          source === SiteSettingSource.POLICY ||
          source === SiteSettingSource.PREFERENCE,
      'Only extensions, enterprise policy or preferences can change ' +
          'the setting to ASK.');
  return true;
}

const SiteDetailsPermissionElementBase =
    SiteSettingsMixinLit(WebUiListenerMixinLit(I18nMixinLit(CrLitElement)));

export class SiteDetailsPermissionElement extends
    SiteDetailsPermissionElementBase {
  static get is() {
    return 'site-details-permission';
  }

  static override get styles() {
    return [
      getSettingsSharedCss(),
      getMdSelectLitCss(),
    ];
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * If this is a sound content setting, then this controls whether it
       * should use "Automatic" instead of "Allow" as the default setting
       * allow label.
       */
      useAutomaticLabel: {type: Boolean},

      /**
       * Controls whether the content setting should use "Block if site is
       * unfamiliar" as the default setting label.
       */
      useBlockIfUnfamiliarLabelForDefault: {type: Boolean},

      /**
       * The site that this widget is showing details for, or null if this
       * widget should be hidden.
       */
      site: {type: Object},

      /**
       * The default setting for this permission category.
       */
      defaultSetting_: {type: String},

      label: {type: String},

      icon: {type: String},

      /**
       * Array of chooser exceptions to display in the widget.
       */
      chooserExceptions_: {type: Array},

      /**
       * The chooser type that this element is displaying data for.
       * See site_settings/constants.js for possible values.
       */
      chooserType: {type: String},

      /**
       * If the permission for this category permission is blocked on the system
       * level, this will be populated with the key that can be used to look up
       * the warning to be shown in the UI.
       */
      systemPermissionWarningKey_: {type: String},
    };
  }

  accessor useAutomaticLabel: boolean = false;
  accessor useBlockIfUnfamiliarLabelForDefault: boolean = false;
  accessor site: RawSiteException|null = null;
  accessor label: string = '';
  accessor icon: string = '';
  accessor chooserType: ChooserType = ChooserType.NONE;
  protected accessor chooserExceptions_: ChooserException[] = [];
  private accessor defaultSetting_: ContentSetting|undefined = undefined;
  private accessor systemPermissionWarningKey_: string|null = null;
  private chooserExceptionsLoadPromise_: Promise<void> = Promise.resolve();
  private chooserExceptionsRequestId_: number = 0;

  override connectedCallback() {
    super.connectedCallback();

    this.addWebUiListener(
        'contentSettingCategoryChanged',
        (category: ContentSettingsTypes) =>
            this.onDefaultSettingChanged_(category));

    this.addWebUiListener(
        'contentSettingChooserPermissionChanged',
        (category: ContentSettingsTypes, chooserType: ChooserType) => {
          if (category === this.category && chooserType === this.chooserType) {
            this.updateChooserExceptions_();
          }
        });

    this.addWebUiListener(
        'osGlobalPermissionChanged', (messages: ContentSettingsTypes[]) => {
          this.setSystemPermissionWarningKey_(messages);
        });
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('site') || changedProperties.has('chooserType')) {
      this.updateChooserExceptions_();
    }

    if (changedProperties.has('site') && this.site) {
      this.updateOsPermissionWarning_();
      if (this.site.source === SiteSettingSource.DEFAULT) {
        this.defaultSetting_ = this.site.setting;
      } else {
        // The default setting is unknown, so consult the C++ backend for it.
        this.updateDefaultPermission_();
      }
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('site') && this.site) {
      this.$.permission.value = this.site.source === SiteSettingSource.DEFAULT ?
          ContentSetting.DEFAULT :
          this.site.setting;

      if (isNonDefaultAsk(this.site.setting, this.site.source)) {
        assert(
            this.$.permission.value === ContentSetting.ASK,
            '\'Ask\' should only show up when it\'s currently selected.');
      }
    }
  }

  /**
   * Update the chooser exception list for display.
   */
  private updateChooserExceptions_() {
    const requestId = ++this.chooserExceptionsRequestId_;
    if (!this.site || this.chooserType === ChooserType.NONE) {
      this.chooserExceptions_ = [];
      this.chooserExceptionsLoadPromise_ = Promise.resolve();
      return;
    }
    // TODO(crbug.com/40887747): Use a backend handler to get chooser
    // exceptions with a given origin so avoid complex logic in
    // processChooserExceptions_.
    this.chooserExceptionsLoadPromise_ =
        this.browserProxy.getChooserExceptionList(this.chooserType)
            .then(exceptionList => {
              if (requestId !== this.chooserExceptionsRequestId_ ||
                  !this.site) {
                return;
              }
              this.processChooserExceptions_(exceptionList);
            });
  }

  async waitForChooserExceptions(): Promise<void> {
    await this.updateComplete;
    const promise = this.chooserExceptionsLoadPromise_;
    await promise;
    if (this.chooserExceptionsLoadPromise_ !== promise) {
      return this.waitForChooserExceptions();
    }
  }

  hasChooserExceptions(): boolean {
    return this.chooserExceptions_.length > 0;
  }

  private updateOsPermissionWarning_() {
    this.browserProxy.getSystemDeniedPermissions().then(
        (messages: ContentSettingsTypes[]) => {
          this.setSystemPermissionWarningKey_(messages);
        });
  }

  /**
   * Process the chooser exception list returned from the native layer by
   * keeping the exception that is relevant to |this.site| and filtering out
   * sites of exception that doesn't match |this.site|.
   */
  private processChooserExceptions_(exceptionList: RawChooserException[]) {
    if (!this.site) {
      return;
    }
    const currentSite = this.site;
    // TODO(crbug.com/40887747): Move this processing logic to the backend and
    // remove this function.
    const siteFilter = (site: RawSiteException) => {
      // Site's origin from backend will have forward slash ending,
      // hence converting it to URL and using URL.origin for
      // comparison to avoid mismatch due to the slash ending.
      const url = this.toUrl(site.origin);
      const targetUrl = this.toUrl(currentSite.origin);
      if (!url || !targetUrl) {
        return false;
      }
      return site.incognito === currentSite.incognito &&
          url.origin === targetUrl.origin;
    };

    this.chooserExceptions_ =
        exceptionList
            .filter(exception => {
              // Filters out exceptions that don't have any site matching
              // |this.site|.
              return exception.sites.some(site => siteFilter(site));
            })
            .map(exception => {
              // Filters out any site of |exception.sites| that doesn't match
              // |this.site|.
              const sites = exception.sites.filter(site => siteFilter(site))
                                .map(site => this.expandSiteException(site));
              return Object.assign(exception, {sites});
            });
  }

  /**
   * Updates the default permission setting for this permission category.
   */
  private updateDefaultPermission_() {
    if (!this.category) {
      return;
    }
    this.browserProxy.getDefaultValueForContentType(this.category)
        .then((defaultValue) => {
          this.defaultSetting_ = defaultValue.setting;
        });
  }

  /**
   * Handles the category permission changing for this origin.
   * @param category The permission category that has changed default
   *     permission.
   */
  private onDefaultSettingChanged_(category: ContentSettingsTypes) {
    if (category === this.category) {
      this.updateDefaultPermission_();
    }
  }

  /**
   * Handles the category permission changing for this origin.
   */
  protected onPermissionSelectionChange_() {
    assert(this.site);
    assert(this.category);
    this.browserProxy.setOriginPermissions(
        this.site.origin, this.category,
        this.$.permission.value as ContentSetting);
  }

  /**
   * Updates the string used for this permission category's default setting.
   */
  protected getDefaultSettingString_(): string {
    if (!this.defaultSetting_ || !this.category) {
      return '';
    }

    if (this.useBlockIfUnfamiliarLabelForDefault) {
      return this.i18n('siteSettingsActionBlockOnUnfamiliarSitesDefaultMenu');
    }

    if (this.defaultSetting_ === ContentSetting.ASK) {
      return this.i18n('siteSettingsActionAskDefault');
    } else if (this.defaultSetting_ === ContentSetting.ALLOW) {
      if (this.category === ContentSettingsTypes.SOUND &&
          this.useAutomaticLabel) {
        return this.i18n('siteSettingsActionAutomaticDefault');
      }
      return this.i18n('siteSettingsActionAllowDefault');
    } else if (this.defaultSetting_ === ContentSetting.BLOCK) {
      if (this.category === ContentSettingsTypes.SOUND) {
        return this.i18n('siteSettingsActionMuteDefault');
      }
      return this.i18n('siteSettingsActionBlockDefault');
    }
    assertNotReached(
        `No string for ${this.category}'s default of ${this.defaultSetting_}`);
  }

  /**
   * Updates the string used for this permission category's block setting.
   */
  protected getBlockSettingString_(): string {
    if (this.category === ContentSettingsTypes.SOUND) {
      return this.i18n('siteSettingsActionMute');
    }
    return this.i18n('siteSettingsActionBlock');
  }

  /**
   * @return true if |this| should be hidden.
   */
  protected shouldHideCategory_(): boolean {
    return !this.site;
  }

  /**
   * Returns true if there's a string to display that provides more information
   * about this permission's setting.
   */
  protected hasPermissionInfoString_(): boolean {
    return this.getPermissionInfoString_().toString() !== '';
  }

  /**
   * Checks if there's additional information to display, and returns the
   * class name to apply to permissions if so.
   */
  protected getPermissionInfoStringClass_(): string {
    return (this.hasPermissionInfoString_() ||
            this.hasSystemPermissionWarning_()) ?
        'two-line' :
        '';
  }

  /**
   * @return Whether this permission can be controlled by the user.
   */
  protected isPermissionUserControlled_(): boolean {
    if (!this.site) {
      return false;
    }
    return !(this.site.source === SiteSettingSource.ALLOWLIST ||
             this.site.source === SiteSettingSource.POLICY ||
             this.site.source === SiteSettingSource.EXTENSION ||
             this.site.source === SiteSettingSource.KILL_SWITCH ||
             this.site.source === SiteSettingSource.INSECURE_ORIGIN) &&
        !this.hasSystemPermissionWarning_();
  }

  /**
   * @return Whether the 'allow' option should be shown.
   */
  protected shouldShowAllowedSetting_(): boolean {
    return !(
        this.category === ContentSettingsTypes.SERIAL_PORTS ||
        this.category === ContentSettingsTypes.USB_DEVICES ||
        this.category === ContentSettingsTypes.BLUETOOTH_SCANNING ||
        this.category === ContentSettingsTypes.FILE_SYSTEM_WRITE ||
        this.category === ContentSettingsTypes.HID_DEVICES ||
        this.category === ContentSettingsTypes.BLUETOOTH_DEVICES
        // <if expr="enable_smart_card">
        || this.category === ContentSettingsTypes.SMART_CARD_READERS
        // </if>
    );
  }

  /**
   * @return Whether the 'ask' option should be shown.
   */
  protected shouldShowAskSetting_(): boolean {
    // For chooser-based permissions 'ask' takes the place of 'allow'.
    if (this.category === ContentSettingsTypes.SERIAL_PORTS ||
        this.category === ContentSettingsTypes.USB_DEVICES ||
        this.category === ContentSettingsTypes.HID_DEVICES ||
        this.category === ContentSettingsTypes.BLUETOOTH_DEVICES) {
      return true;
    }

    // For Bluetooth scanning permission, File System write permission
    // and Smart card readers permission 'ask' takes the place of 'allow'.
    if (
        this.category === ContentSettingsTypes.BLUETOOTH_SCANNING ||
        this.category === ContentSettingsTypes.FILE_SYSTEM_WRITE
        // <if expr="enable_smart_card">
        || this.category === ContentSettingsTypes.SMART_CARD_READERS
        // </if>
    ) {
      return true;
    }

    if (!this.site) {
      return false;
    }

    return isNonDefaultAsk(this.site.setting, this.site.source);
  }

  /**
   * @param messages The message with the blocked permission types.
   */
  private setSystemPermissionWarningKey_(messages: ContentSettingsTypes[]) {
    // We assign null as warningKey in case the category is not one of the
    // listed, as the warning in case of an OS level block is supported only
    // for camera, microphone and location permissions.
    if (!this.category || !messages.includes(this.category)) {
      this.systemPermissionWarningKey_ = null;
      return;
    }
    switch (this.category) {
      case ContentSettingsTypes.CAMERA:
        this.systemPermissionWarningKey_ = 'siteSettingsCameraBlockedByOs';
        break;
      case ContentSettingsTypes.MIC:
        this.systemPermissionWarningKey_ = 'siteSettingsMicrophoneBlockedByOs';
        break;
      case ContentSettingsTypes.GEOLOCATION:
        this.systemPermissionWarningKey_ = 'siteSettingsLocationBlockedByOs';
        break;
      case ContentSettingsTypes.ADS:
      case ContentSettingsTypes.ANTI_ABUSE:
      case ContentSettingsTypes.AR:
      case ContentSettingsTypes.AUTO_PICTURE_IN_PICTURE:
      case ContentSettingsTypes.AUTOMATIC_DOWNLOADS:
      case ContentSettingsTypes.AUTOMATIC_FULLSCREEN:
      case ContentSettingsTypes.BACKGROUND_SYNC:
      case ContentSettingsTypes.BLUETOOTH_DEVICES:
      case ContentSettingsTypes.BLUETOOTH_SCANNING:
      case ContentSettingsTypes.CAPTURED_SURFACE_CONTROL:
      case ContentSettingsTypes.CLIPBOARD:
      case ContentSettingsTypes.COOKIES:
      case ContentSettingsTypes.FEDERATED_IDENTITY_API:
      case ContentSettingsTypes.FILE_SYSTEM_WRITE:
      case ContentSettingsTypes.HAND_TRACKING:
      case ContentSettingsTypes.HID_DEVICES:
      case ContentSettingsTypes.IDLE_DETECTION:
      case ContentSettingsTypes.IMAGES:
      case ContentSettingsTypes.INLINE_CUE_MENU:
      case ContentSettingsTypes.JAVASCRIPT:
      case ContentSettingsTypes.JAVASCRIPT_OPTIMIZER:
      case ContentSettingsTypes.KEYBOARD_LOCK:
      case ContentSettingsTypes.LOCAL_FONTS:
      case ContentSettingsTypes.LOCAL_NETWORK:
      case ContentSettingsTypes.LOOPBACK_NETWORK:
      case ContentSettingsTypes.MIDI_DEVICES:
      case ContentSettingsTypes.MIXEDSCRIPT:
      case ContentSettingsTypes.NOTIFICATIONS:
      case ContentSettingsTypes.OFFER_WRITING_HELP:
      case ContentSettingsTypes.PAYMENT_HANDLER:
      case ContentSettingsTypes.PDF_DOCUMENTS:
      case ContentSettingsTypes.PERFORMANCE:
      case ContentSettingsTypes.POINTER_LOCK:
      case ContentSettingsTypes.POPUPS:
      case ContentSettingsTypes.PROTECTED_CONTENT:
      case ContentSettingsTypes.PROTOCOL_HANDLERS:
      case ContentSettingsTypes.SENSORS:
      case ContentSettingsTypes.SERIAL_PORTS:
      case ContentSettingsTypes.SITE_DATA:
      case ContentSettingsTypes.SMART_CARD_READERS:
      case ContentSettingsTypes.SOUND:
      case ContentSettingsTypes.STORAGE_ACCESS:
      case ContentSettingsTypes.USB_DEVICES:
      case ContentSettingsTypes.VR:
      case ContentSettingsTypes.WEB_APP_INSTALLATION:
      case ContentSettingsTypes.WEB_PRINTING:
      case ContentSettingsTypes.WINDOW_MANAGEMENT:
      case ContentSettingsTypes.ZOOM_LEVELS:
        this.systemPermissionWarningKey_ = null;
        break;
      default:
        assertNotReachedCase(this.category);
    }
  }

  /** Attempts to open the system permission settings. */
  protected onSystemPermissionWarningClick_(event: MouseEvent) {
    if ((event.target as HTMLElement).id === 'openSystemSettingsLink') {
      // Prevents navigation to href='#'.
      event.preventDefault();
      if (this.category) {
        this.browserProxy.openSystemPermissionSettings(this.category);
      }
    }
  }

  /**
   * @return The text of the warning.
   */
  protected getSystemPermissionWarning_(): TrustedHTML {
    if (this.systemPermissionWarningKey_ === null) {
      return window.trustedTypes!.emptyHTML;
    }
    let rawHtml = loadTimeData.getString(this.systemPermissionWarningKey_);
    let settingsPageName: string|null = null;
    if (this.category) {
      switch (this.category) {
        case ContentSettingsTypes.CAMERA:
          settingsPageName = 'Camera';
          break;
        case ContentSettingsTypes.MIC:
          settingsPageName = 'Microphone';
          break;
        case ContentSettingsTypes.GEOLOCATION:
          settingsPageName = 'Location';
          break;
        case ContentSettingsTypes.ADS:
        case ContentSettingsTypes.ANTI_ABUSE:
        case ContentSettingsTypes.AR:
        case ContentSettingsTypes.AUTO_PICTURE_IN_PICTURE:
        case ContentSettingsTypes.AUTOMATIC_DOWNLOADS:
        case ContentSettingsTypes.AUTOMATIC_FULLSCREEN:
        case ContentSettingsTypes.BACKGROUND_SYNC:
        case ContentSettingsTypes.BLUETOOTH_DEVICES:
        case ContentSettingsTypes.BLUETOOTH_SCANNING:
        case ContentSettingsTypes.CAPTURED_SURFACE_CONTROL:
        case ContentSettingsTypes.CLIPBOARD:
        case ContentSettingsTypes.COOKIES:
        case ContentSettingsTypes.FEDERATED_IDENTITY_API:
        case ContentSettingsTypes.FILE_SYSTEM_WRITE:
        case ContentSettingsTypes.HAND_TRACKING:
        case ContentSettingsTypes.HID_DEVICES:
        case ContentSettingsTypes.IDLE_DETECTION:
        case ContentSettingsTypes.IMAGES:
        case ContentSettingsTypes.INLINE_CUE_MENU:
        case ContentSettingsTypes.JAVASCRIPT:
        case ContentSettingsTypes.JAVASCRIPT_OPTIMIZER:
        case ContentSettingsTypes.KEYBOARD_LOCK:
        case ContentSettingsTypes.LOCAL_FONTS:
        case ContentSettingsTypes.LOCAL_NETWORK:
        case ContentSettingsTypes.LOOPBACK_NETWORK:
        case ContentSettingsTypes.MIDI_DEVICES:
        case ContentSettingsTypes.MIXEDSCRIPT:
        case ContentSettingsTypes.NOTIFICATIONS:
        case ContentSettingsTypes.OFFER_WRITING_HELP:
        case ContentSettingsTypes.PAYMENT_HANDLER:
        case ContentSettingsTypes.PDF_DOCUMENTS:
        case ContentSettingsTypes.PERFORMANCE:
        case ContentSettingsTypes.POINTER_LOCK:
        case ContentSettingsTypes.POPUPS:
        case ContentSettingsTypes.PROTECTED_CONTENT:
        case ContentSettingsTypes.PROTOCOL_HANDLERS:
        case ContentSettingsTypes.SENSORS:
        case ContentSettingsTypes.SERIAL_PORTS:
        case ContentSettingsTypes.SITE_DATA:
        case ContentSettingsTypes.SMART_CARD_READERS:
        case ContentSettingsTypes.SOUND:
        case ContentSettingsTypes.STORAGE_ACCESS:
        case ContentSettingsTypes.USB_DEVICES:
        case ContentSettingsTypes.VR:
        case ContentSettingsTypes.WEB_APP_INSTALLATION:
        case ContentSettingsTypes.WEB_PRINTING:
        case ContentSettingsTypes.WINDOW_MANAGEMENT:
        case ContentSettingsTypes.ZOOM_LEVELS:
          break;
        default:
          assertNotReachedCase(this.category);
      }
    }
    if (settingsPageName) {
      rawHtml = rawHtml.replace(
          'id="openSystemSettingsLink"',
          `id="openSystemSettingsLink" aria-label="System Settings: ${
              settingsPageName}"`);
    }
    return sanitizeInnerHtml(
        rawHtml, {tags: ['a'], attrs: ['id', 'aria-label']});
  }

  /**
   * @return Whether the permission is blocked by the OS.
   */
  private hasSystemPermissionWarning_(): boolean {
    return this.systemPermissionWarningKey_ !== null;
  }

  /**
   * @return Whether the system permission warning should be displayed.
   */
  protected shouldShowSystemPermissionWarning_(): boolean {
    if (this.hasPermissionInfoString_()) {
      return false;
    }
    return this.hasSystemPermissionWarning_();
  }

  /**
   * @return The ID of the currently visible secondary description element for
   *     the permission select control, or an empty string if none is visible.
   */
  protected getPermissionAriaDescribedBy_(): string {
    if (this.hasPermissionInfoString_()) {
      return 'permissionInfo';
    }
    if (this.shouldShowSystemPermissionWarning_()) {
      return 'permissionSecondary';
    }
    return '';
  }

  /**
   * Updates the information string for the current permission.
   */
  protected getPermissionInfoString_(): TrustedHTML {
    if (!this.site || !this.category || !this.site.setting) {
      return window.trustedTypes!.emptyHTML;
    }

    const source = this.site.source;
    const category = this.category;
    const setting = this.site.setting;

    if (source === SiteSettingSource.ALLOWLIST) {
      return sanitizeInnerHtml(this.i18n('siteSettingsAllowlisted'));
    } else if (source === SiteSettingSource.ADS_FILTER_BLACKLIST) {
      assert(
          ContentSettingsTypes.ADS === category,
          'The ads filter blocklist only applies to Ads.');
      return sanitizeInnerHtml(
          this.i18n('siteSettingsAdsBlockBlocklistedSingular'));
    } else if (
        category === ContentSettingsTypes.ADS &&
        setting === ContentSetting.BLOCK) {
      return sanitizeInnerHtml(
          this.i18n('siteSettingsAdsBlockNotBlocklistedSingular'));
    } else if (source === SiteSettingSource.EMBARGO) {
      assert(
          ContentSetting.BLOCK === setting,
          'Embargo is only used to block permissions.');
      return sanitizeInnerHtml(this.i18n('siteSettingsSourceEmbargo'));
    } else if (source === SiteSettingSource.EXTENSION) {
      switch (setting) {
        case ContentSetting.ALLOW:
          return sanitizeInnerHtml(
              this.i18n('siteSettingsSourceExtensionAllow'));
        case ContentSetting.BLOCK:
          return sanitizeInnerHtml(
              this.i18n('siteSettingsSourceExtensionBlock'));
        case ContentSetting.ASK:
          return sanitizeInnerHtml(this.i18n('siteSettingsSourceExtensionAsk'));
        case ContentSetting.DEFAULT:
        case ContentSetting.SESSION_ONLY:
          return window.trustedTypes!.emptyHTML;
        default:
          assertNotReachedCase(setting);
      }
    } else if (source === SiteSettingSource.INSECURE_ORIGIN) {
      assert(
          ContentSetting.BLOCK === setting,
          'Permissions can only be blocked due to insecure origins.');
      return sanitizeInnerHtml(this.i18n('siteSettingsSourceInsecureOrigin'));
    } else if (source === SiteSettingSource.KILL_SWITCH) {
      assert(
          ContentSetting.BLOCK === setting,
          'The permissions kill switch can only be used to block permissions.');
      return sanitizeInnerHtml(this.i18n('siteSettingsSourceKillSwitch'));
    } else if (source === SiteSettingSource.POLICY) {
      switch (setting) {
        case ContentSetting.ALLOW:
          return sanitizeInnerHtml(this.i18n('siteSettingsSourcePolicyAllow'));
        case ContentSetting.BLOCK:
          return sanitizeInnerHtml(this.i18n('siteSettingsSourcePolicyBlock'));
        case ContentSetting.ASK:
          return sanitizeInnerHtml(this.i18n('siteSettingsSourcePolicyAsk'));
        case ContentSetting.DEFAULT:
        case ContentSetting.SESSION_ONLY:
          return window.trustedTypes!.emptyHTML;
        default:
          assertNotReachedCase(setting);
      }
      // <if expr="is_win and _google_chrome">
    } else if (
        category === ContentSettingsTypes.PROTECTED_CONTENT &&
        setting === ContentSetting.ALLOW) {
      return sanitizeInnerHtml(
          this.i18n('siteSettingsProtectedContentIdentifiersAllowedSubLabel'));
      // </if>
    } else if (
        source === SiteSettingSource.DEFAULT ||
        source === SiteSettingSource.PREFERENCE) {
      return window.trustedTypes!.emptyHTML;
    }
    assertNotReached(`No string for ${category} setting source '${source}'`);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'site-details-permission': SiteDetailsPermissionElement;
  }
}

customElements.define(
    SiteDetailsPermissionElement.is, SiteDetailsPermissionElement);
