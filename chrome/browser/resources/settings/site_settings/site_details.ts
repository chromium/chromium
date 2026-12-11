// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'site-details' show the details (permissions and usage) for a given origin
 * under Site Settings.
 */
import 'chrome://resources/cr_components/localized_link/localized_link.js';
import 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../icons.html.js';
import '../privacy_icons.html.js';
import '../settings_page/settings_subpage.js';
import './all_sites_icons.html.js';
import './site_details_permission.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import type {CrDialogElement} from 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {MetricsBrowserProxyImpl, PrivacyElementInteractions} from '../metrics_browser_proxy.js';
import {routes} from '../route.js';
import type {Route} from '../router.js';
import {Router} from '../router.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import type {ContentSettingsTypes} from './constants.js';
import {ContentSetting, JavascriptOptimizerSetting, SiteSettingSource} from './constants.js';
import {getCss} from './site_details.css.js';
import {getHtml} from './site_details.html.js';
import type {SiteDetailsPermissionElement} from './site_details_permission.js';
import {SiteSettingsMixinLit} from './site_settings_mixin_lit.js';
import type {WebsiteUsageBrowserProxy} from './website_usage_browser_proxy.js';
import {WebsiteUsageBrowserProxyImpl} from './website_usage_browser_proxy.js';

interface BlockAutoplayStatus {
  enabled: boolean;
  pref: chrome.settingsPrivate.PrefObject<boolean>;
}

export interface SiteDetailsElement {
  $: {
    confirmClearStorage: CrDialogElement,
    confirmResetSettings: CrDialogElement,
    noStorage: HTMLElement,
    permissionSeparator: HTMLElement,
    permissionsList: HTMLElement,
    storage: HTMLElement,
    usage: HTMLElement,
  };
}

const SiteDetailsElementBase =
    SettingsViewMixinLit(SiteSettingsMixinLit(WebUiListenerMixinLit(
        PrefServiceObserverMixinLit(I18nMixinLit(CrLitElement)))));

export class SiteDetailsElement extends SiteDetailsElementBase {
  static get is() {
    return 'site-details';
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
       * Whether unified autoplay blocking is enabled.
       */
      blockAutoplayEnabled_: {type: Boolean},

      /**
       * Use the string representing the origin or extension name as the page
       * title of the settings-subpage parent.
       */
      pageTitle_: {type: String},

      /**
       * The amount of data stored for the origin.
       */
      storedData_: {type: String},

      /**
       * The number of cookies stored for the origin.
       */
      numCookies_: {type: String},

      /**
       * Whether the "Block if site is unfamiliar" label should be used for the
       * default javascript-optimizer content setting.
       */
      useBlockIfUnfamiliarLabelForV8OptimizerDefault_: {type: Boolean},

      /**
       * When the app at url is an isolated web app or an isolated sub app,
       * this returns a string explaining that sub apps share permissions
       * with the parent app that installed them.
       */
      subAppsPermissionExplanation_: {type: String},
    };
  }

  protected accessor blockAutoplayEnabled_: boolean = false;
  protected accessor pageTitle_: string = '';
  protected accessor storedData_: string = '';
  protected accessor numCookies_: string = '';
  protected accessor useBlockIfUnfamiliarLabelForV8OptimizerDefault_: boolean =
      false;
  protected accessor subAppsPermissionExplanation_: string = '';

  protected readonly enableExperimentalWebPlatformFeatures_: boolean =
      loadTimeData.getBoolean('enableExperimentalWebPlatformFeatures');
  protected readonly enableWebBluetoothNewPermissionsBackend_: boolean =
      loadTimeData.getBoolean('enableWebBluetoothNewPermissionsBackend');
  // <if expr="enable_smart_card">
  protected readonly enableSmartCardReadersContentSetting_: boolean =
      loadTimeData.getBoolean('enableSmartCardReadersContentSetting');
  // </if>
  protected readonly enableHandTrackingContentSetting_: boolean =
      loadTimeData.getBoolean('enableHandTrackingContentSetting');
  protected readonly enableCapturedSurfaceControl_: boolean =
      loadTimeData.getBoolean('enableCapturedSurfaceControl');
  protected readonly enableKeyboardLockPrompt_: boolean =
      loadTimeData.getBoolean('enableKeyboardLockPrompt');
  protected readonly enableWebAppInstallation_: boolean =
      loadTimeData.getBoolean('enableWebAppInstallation');
  protected readonly enableLocalNetworkAccessSetting_: boolean =
      loadTimeData.getBoolean('enableLocalNetworkAccessSetting');

  /**
   * The origin that this widget is showing details for.
   */
  private origin_: string = '';
  private originLoadId_: number = 0;
  private websiteUsageProxy_: WebsiteUsageBrowserProxy =
      WebsiteUsageBrowserProxyImpl.getInstance();
  private parentAppOrigin_: string|null = null;
  private permissionElements_: SiteDetailsPermissionElement[] = [];

  override connectedCallback() {
    super.connectedCallback();

    this.addPrefObserver<JavascriptOptimizerSetting>(
        'generated.javascript_optimizer', pref => {
          this.useBlockIfUnfamiliarLabelForV8OptimizerDefault_ = pref.value ===
              JavascriptOptimizerSetting.BLOCKED_FOR_UNFAMILIAR_SITES;
        });

    this.addWebUiListener(
        'usage-total-changed',
        (host: string, data: string, cookies: string) => {
          this.onUsageTotalChanged_(host, data, cookies);
        });

    this.addWebUiListener(
        'contentSettingSitePermissionChanged',
        (category: ContentSettingsTypes, origin: string) =>
            this.onPermissionChanged_(category, origin));

    this.addWebUiListener(
        'onBlockAutoplayStatusChanged',
        (status: BlockAutoplayStatus) =>
            this.onBlockAutoplayStatusChanged_(status));

    // Refresh block autoplay status from the backend.
    this.browserProxy.fetchBlockAutoplayStatus();
  }

  /**
   * RouteObserverMixin
   */
  override currentRouteChanged(route: Route, oldRoute?: Route) {
    super.currentRouteChanged(route, oldRoute);

    const loadId = ++this.originLoadId_;
    if (route !== routes.SITE_SETTINGS_SITE_DETAILS) {
      return;
    }

    const site = Router.getInstance().getQueryParameters().get('site') ?? '';
    this.origin_ = site;
    this.browserProxy.isOriginValid(this.origin_).then((valid) => {
      if (loadId !== this.originLoadId_) {
        return;
      }
      if (!valid) {
        Router.getInstance().navigateToPreviousRoute();
      } else {
        this.storedData_ = '';
        this.websiteUsageProxy_.fetchUsageTotal(this.origin_);
        this.browserProxy.getCategoryList(this.origin_)
            .then((categoryList) => {
              return this.updatePermissions_(
                  categoryList, /*hideOthers=*/ true);
            })
            .then(() => {
              if (loadId === this.originLoadId_ &&
                  loadTimeData.getBoolean(
                      'siteDetailsHighlightConfiguredPermissions')) {
                this.groupPermissions_();
              }
            });

        this.browserProxy.getSubAppsPermissionExplanation(this.origin_)
            .then((info) => {
              if (info.isSubApp && info.appName && info.parentAppName &&
                  info.parentAppOrigin) {
                this.parentAppOrigin_ = info.parentAppOrigin;
                this.subAppsPermissionExplanation_ = this.i18n(
                    'siteSettingsSubAppPermissionExplanation', info.appName,
                    info.parentAppName);
              } else if (info.hasSubApps && info.appName) {
                this.parentAppOrigin_ = null;
                this.subAppsPermissionExplanation_ = this.i18n(
                    'siteSettingsParentAppPermissionExplanation', info.appName);
              } else {
                this.parentAppOrigin_ = null;
                this.subAppsPermissionExplanation_ = '';
              }
            });
      }
    });
  }

  /**
   * Called when a site within a category has been changed.
   * @param category The category that changed.
   * @param origin The origin of the site that changed.
   */
  private onPermissionChanged_(category: ContentSettingsTypes, origin: string) {
    if (!this.origin_ || !origin) {
      return;
    }

    this.browserProxy.getCategoryList(this.origin_).then((categoryList) => {
      if (categoryList.includes(category)) {
        this.updatePermissions_([category], /*hideOthers=*/ false);
      }
    });
  }

  /**
   * Callback for when the usage total is known.
   * @param origin The origin that the usage was fetched for.
   * @param usage The string showing how much data the given host is using.
   * @param cookies The string showing how many cookies the given host is using.
   */
  private onUsageTotalChanged_(origin: string, usage: string, cookies: string) {
    if (this.origin_ === origin) {
      this.storedData_ = usage;
      this.numCookies_ = cookies;
    }
  }

  private getPermissionElements_(): SiteDetailsPermissionElement[] {
    if (this.permissionElements_.length === 0) {
      this.permissionElements_ = Array.from(
          this.shadowRoot.querySelectorAll('site-details-permission'));
    }
    return this.permissionElements_;
  }

  /**
   * Retrieves the permissions listed in |categoryList| from the backend for
   * |this.origin_|.
   * @param categoryList The list of categories to update permissions for.
   * @param hideOthers If true, permissions for categories not in
   *     |categoryList| will be hidden.
   */
  private updatePermissions_(
      categoryList: ContentSettingsTypes[],
      hideOthers: boolean): Promise<void> {
    const permissionsMap =
        new Map<ContentSettingsTypes, SiteDetailsPermissionElement>();
    for (const element of this.getPermissionElements_()) {
      assert(element.category);
      if (categoryList.includes(element.category)) {
        permissionsMap.set(element.category, element);
      } else if (hideOthers) {
        // This will hide any permission not in the category list.
        element.site = null;
      }
    }

    return this.browserProxy.getOriginPermissions(this.origin_, categoryList)
        .then((exceptionList) => {
          exceptionList.forEach((exception, i) => {
            // |exceptionList| should be in the same order as
            // |categoryList|.
            const category = categoryList[i];
            assert(category);
            const element = permissionsMap.get(category);
            if (element) {
              element.site = exception;
            }
          });

          // The displayName won't change, so just use the first
          // exception.
          const firstException = exceptionList[0];
          assert(firstException);
          this.pageTitle_ = firstException.displayName;

          return Promise
              .all(Array.from(permissionsMap.values())
                       .map(element => element.waitForChooserExceptions()))
              .then(() => undefined);
        });
  }

  private isPermissionConfigured_(element: SiteDetailsPermissionElement):
      boolean {
    if (!element.site) {
      return false;
    }
    if (element.hasChooserExceptions()) {
      return true;
    }
    return element.site.setting !== ContentSetting.DEFAULT &&
        element.site.source !== SiteSettingSource.DEFAULT &&
        element.site.source !== SiteSettingSource.INSECURE_ORIGIN &&
        element.site.source !== SiteSettingSource.KILL_SWITCH;
  }

  /**
   * Splits permissions into configured (before #permissionSeparator) and
   * default (after #permissionSeparator) sections, preserving their initial
   * DOM declaration order.
   *
   * Note: All conditional permission blocks in #permissionsList are gated on
   * static loadTimeData flags (never toggled after initial render), so
   * reordering their <site-details-permission> children is safe.
   */
  private groupPermissions_() {
    let hasConfigured = false;
    let hasDefault = false;
    const list = this.$.permissionsList;
    const separator = this.$.permissionSeparator;
    for (const element of this.getPermissionElements_()) {
      if (this.isPermissionConfigured_(element)) {
        list.insertBefore(element, separator);
        hasConfigured = true;
      } else {
        list.appendChild(element);
        hasDefault ||= element.site != null;
      }
    }
    separator.hidden = !(hasConfigured && hasDefault);
  }

  protected onCloseDialogClick_(e: Event) {
    (e.target as HTMLElement).closest('cr-dialog')!.close();
  }

  /**
   * Confirms the resetting of all content settings for an origin.
   */
  protected onConfirmClearSettingsClick_(e: Event) {
    e.preventDefault();
    this.$.confirmResetSettings.showModal();
  }

  /**
   * Confirms the clearing of storage for an origin.
   */
  protected onConfirmClearStorageClick_(e: Event) {
    e.preventDefault();
    this.$.confirmClearStorage.showModal();
  }

  /**
   * Resets all permissions for the current origin.
   */
  protected onResetSettingsClick_() {
    this.browserProxy.setOriginPermissions(
        this.origin_, null, ContentSetting.DEFAULT);

    this.$.confirmResetSettings.close();
  }

  /**
   * Clears all data stored, except cookies, for the current origin.
   */
  protected onClearStorageClick_() {
    MetricsBrowserProxyImpl.getInstance().recordSettingsPageHistogram(
        PrivacyElementInteractions.SITE_DETAILS_CLEAR_DATA);
    if (this.hasUsage_()) {
      this.websiteUsageProxy_.clearUsage(this.toUrl(this.origin_)!.href);
      this.storedData_ = '';
      this.numCookies_ = '';
    }

    this.$.confirmClearStorage.close();
    const toFocus =
        this.shadowRoot.querySelector<HTMLElement>('#resetSettingsButton');
    assert(toFocus);
    focusWithoutInk(toFocus);
  }

  /**
   * Checks whether this site has any usage information to show.
   * @return Whether there is any usage information to show (e.g. disk or
   *     battery).
   */
  protected hasUsage_(): boolean {
    return this.storedData_ !== '' || this.numCookies_ !== '';
  }

  /**
   * Checks whether this site has both storage and cookies information to show.
   * @return Whether there are both storage and cookies information to show.
   */
  protected hasDataAndCookies_(): boolean {
    return this.storedData_ !== '' && this.numCookies_ !== '';
  }

  protected onResetSettingsDialogClose_() {
    const toFocus =
        this.shadowRoot.querySelector<HTMLElement>('#resetSettingsButton');
    assert(toFocus);
    focusWithoutInk(toFocus);
  }

  protected onClearStorageDialogClose_() {
    const toFocus = this.shadowRoot.querySelector<HTMLElement>('#clearStorage');
    assert(toFocus);
    focusWithoutInk(toFocus);
  }

  // Called when the block autoplay status changes.
  private onBlockAutoplayStatusChanged_(autoplayStatus: BlockAutoplayStatus) {
    this.blockAutoplayEnabled_ = autoplayStatus.pref.value;
  }

  // SettingsViewMixin implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }

  protected onSubAppPermissionExplanationLinkClicked_() {
    if (this.parentAppOrigin_) {
      Router.getInstance().navigateTo(
          routes.SITE_SETTINGS_SITE_DETAILS,
          new URLSearchParams('site=' + this.parentAppOrigin_));
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'site-details': SiteDetailsElement;
  }
}

customElements.define(SiteDetailsElement.is, SiteDetailsElement);
