// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_view_manager/cr_view_manager.js';
import '../safety_hub/safety_hub_entry_point.js';
import '../settings_page/settings_section.js';
import './privacy_guide/privacy_guide_promo.js';
import './privacy_page.js';

import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import type {CrViewManagerElement} from 'chrome://resources/cr_elements/cr_view_manager/cr_view_manager.js';
import {assert} from 'chrome://resources/js/assert.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {pageVisibility} from '../page_visibility.js';
import type {PageVisibility} from '../page_visibility.js';
import {routes} from '../route.js';
import {RouteObserverMixinLit} from '../router.js';
import type {Route, SettingsRoutes} from '../router.js';
import type {SettingsPlugin} from '../settings_main/settings_plugin.js';
import {SearchableViewContainerMixinLit} from '../settings_page/searchable_view_container_mixin_lit.js';

import {PrivacyGuideAvailabilityMixinLit} from './privacy_guide/privacy_guide_availability_mixin_lit.js';
import type {PrivacyGuideBrowserProxy} from './privacy_guide/privacy_guide_browser_proxy.js';
import {MAX_PRIVACY_GUIDE_PROMO_IMPRESSION, PrivacyGuideBrowserProxyImpl} from './privacy_guide/privacy_guide_browser_proxy.js';
import {getCss} from './privacy_page_index.css.js';
import {getHtml} from './privacy_page_index.html.js';

// clang-format off
// <if expr="is_chromeos">
import {getTopLevelRoute} from '../route.js';
// </if>
// clang-format on

export interface SettingsPrivacyPageIndexElement {
  $: {
    viewManager: CrViewManagerElement,
  };
}

export type PrivacyPageIndexElement = SettingsPrivacyPageIndexElement;

const SettingsPrivacyPageIndexElementBase =
    SearchableViewContainerMixinLit(PrivacyGuideAvailabilityMixinLit(
        PrefServiceObserverMixinLit(RouteObserverMixinLit(CrLitElement))));

export class SettingsPrivacyPageIndexElement extends
    SettingsPrivacyPageIndexElementBase implements SettingsPlugin {
  static get is() {
    return 'settings-privacy-page-index';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      privacyGuideViewedPref_: {type: Object},
      showPrivacyGuidePromo_: {type: Boolean},
    };
  }

  private accessor privacyGuideViewedPref_:
      chrome.settingsPrivate.PrefObject<boolean>|undefined;
  protected accessor showPrivacyGuidePromo_: boolean = false;

  protected readonly pageVisibility_: PageVisibility = pageVisibility || {};
  protected readonly routes_: SettingsRoutes = routes;
  protected readonly enableCapturedSurfaceControl_: boolean =
      loadTimeData.getBoolean('enableCapturedSurfaceControl');
  protected readonly enableFederatedIdentityApiContentSetting_: boolean =
      loadTimeData.getBoolean('enableFederatedIdentityApiContentSetting');
  protected readonly enableExperimentalWebPlatformFeatures_: boolean =
      loadTimeData.getBoolean('enableExperimentalWebPlatformFeatures');
  protected readonly enableHandTrackingContentSetting_: boolean =
      loadTimeData.getBoolean('enableHandTrackingContentSetting');
  protected readonly enablePaymentHandlerContentSetting_: boolean =
      loadTimeData.getBoolean('enablePaymentHandlerContentSetting');
  protected readonly enablePersistentPermissions_: boolean =
      loadTimeData.getBoolean('enablePersistentPermissions');
  protected readonly enableSecurityKeysSubpage_: boolean =
      loadTimeData.getBoolean('enableSecurityKeysSubpage');
  // <if expr="enable_smart_card">
  protected readonly enableSmartCardReadersContentSetting_: boolean =
      loadTimeData.getBoolean('enableSmartCardReadersContentSetting');
  // </if>
  // <if expr="is_chromeos">
  protected readonly enableWebPrintingContentSetting_: boolean =
      loadTimeData.getBoolean('enableWebPrintingContentSetting');
  // </if>
  protected readonly enableSafeBrowsingSubresourceFilter_: boolean =
      loadTimeData.getBoolean('enableSafeBrowsingSubresourceFilter');
  protected readonly enableKeyboardLockPrompt_: boolean =
      loadTimeData.getBoolean('enableKeyboardLockPrompt');
  protected readonly enableLocalNetworkAccessSetting_: boolean =
      loadTimeData.getBoolean('enableLocalNetworkAccessSetting');
  protected readonly enableWebAppInstallation_: boolean =
      loadTimeData.getBoolean('enableWebAppInstallation');
  protected readonly enableWebBluetoothNewPermissionsBackend_: boolean =
      loadTimeData.getBoolean('enableWebBluetoothNewPermissionsBackend');

  private hasEnteredSearchMode_: boolean = false;
  private visitedRoutes_: Set<Route> = new Set();
  private pendingViewSwitching_: PromiseResolver<void> = new PromiseResolver();
  private privacyGuidePromoWasShown_: boolean = false;
  private privacyGuideBrowserProxy_: PrivacyGuideBrowserProxy =
      PrivacyGuideBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    this.mirrorPref('privacy_guide.viewed', 'privacyGuideViewedPref_');
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('inSearchMode') && this.inSearchMode) {
      this.hasEnteredSearchMode_ = true;
    }
    if (changedProperties.has('currentRoute') && this.currentRoute) {
      this.visitedRoutes_.add(this.currentRoute);
    }

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedProperties.has('isPrivacyGuideAvailable') ||
        changedPrivateProperties.has('privacyGuideViewedPref_') ||
        changedProperties.has('currentRoute')) {
      this.updatePrivacyGuidePromoVisibility_();
    }
  }

  private getDefaultViews_(): string[] {
    const defaultViews = ['privacy'];

    if (this.isPrivacyGuideAvailable) {
      defaultViews.push('privacyGuidePromo');
    }

    if (this.shouldShowPage_(this.pageVisibility_.safetyHub)) {
      defaultViews.push('safetyHubEntryPoint');
    }

    return defaultViews;
  }

  private isRouteHostedWithinPrivacyView_(route: Route): boolean {
    const nestedRoutes = [routes.CLEAR_BROWSER_DATA];
    if (loadTimeData.getBoolean('showPrivacyGuide')) {
      nestedRoutes.push(routes.PRIVACY_GUIDE);
    }
    return nestedRoutes.includes(route);
  }

  // Return the list of view IDs to be displayed, or null if a view should
  // exist but was not found. Caller is responsible for re-querying the DOM
  // after any conditional elements have been rendered.
  private getViewIdsForRoute_(route: Route): string[]|null {
    switch (route) {
      case routes.PRIVACY:
        return this.getDefaultViews_();
      case routes.BASIC:
        // <if expr="is_chromeos">
        if (getTopLevelRoute() === routes.PRIVACY) {
          // On CrOS guest mode the "Privacy" section should be displayed when
          // on chrome://settings/.
          return this.getDefaultViews_();
        }
        // </if>

        // Display the default views if in search mode, since they could be part
        // of search results.
        return this.inSearchMode ? this.getDefaultViews_() : [];
      default: {
        // Handle case of routes whose UIs are still hosted within
        // settings-privacy-page.
        if (this.isRouteHostedWithinPrivacyView_(route)) {
          return ['privacy'];
        }

        // Handle case of a Privacy child route.
        if (routes.PRIVACY.contains(route)) {
          const view = this.$.viewManager.querySelector(
              `[slot='view'][route-path='${route.path}']`);
          return view ? [view.id] : null;
        }

        // Nothing to do. Other parent elements are responsible for updating
        // the displayed contents.
        return [];
      }
    }
  }

  override currentRouteChanged(newRoute: Route, oldRoute?: Route) {
    super.currentRouteChanged(newRoute, oldRoute);

    this.pendingViewSwitching_ = new PromiseResolver();

    // Need to wait for currentRouteChanged observers on child views to run
    // first, before switching views.
    queueMicrotask(async () => {
      let viewIds = this.getViewIdsForRoute_(newRoute);

      if (viewIds !== null && viewIds.length === 0) {
        // Nothing to do. Other parent elements are responsible for updating
        // the displayed contents.
        this.pendingViewSwitching_.resolve();
        return;
      }

      // Wait for any pending Lit render pass so lazy views are in the DOM.
      await this.updateComplete;

      if (this.currentRoute !== newRoute || !this.isConnected) {
        // A newer currentRouteChanged call happened while awaiting or no
        // longer connected (both can happen in tests). Do nothing.
        this.pendingViewSwitching_.resolve();
        return;
      }

      viewIds = this.getViewIdsForRoute_(newRoute);
      assert(viewIds !== null, `No views found for route ${newRoute.path}`);
      await this.$.viewManager.switchViews(
          viewIds, 'no-animation', 'no-animation');
      this.pendingViewSwitching_.resolve();
    });
  }

  override async searchContents(query: string) {
    // Wait for any pending render pass so lazy views gated on `inSearchMode`
    // are rendered in the DOM before searching.
    await this.updateComplete;
    return super.searchContents(query);
  }

  // Exposed for tests, to allow making visibility assertions about
  // cr-view-manager views without flaking. Should be called after
  // currentRouteChanged is called.
  whenViewSwitchingDone(): Promise<void> {
    return this.pendingViewSwitching_.promise;
  }

  protected shouldShowPage_(visibility?: boolean): boolean {
    return visibility !== false;
  }

  protected shouldRenderView_(route: Route): boolean {
    return this.hasEnteredSearchMode_ || this.visitedRoutes_.has(route);
  }

  protected shouldRenderPrivacyView_(): boolean {
    // <if expr="is_chromeos">
    if (getTopLevelRoute() === routes.PRIVACY &&
        this.visitedRoutes_.has(routes.BASIC)) {
      // On CrOS guest mode the "Privacy" section should be displayed when
      // on chrome://settings/.
      return true;
    }
    // </if>

    return this.hasEnteredSearchMode_ ||
        this.visitedRoutes_.has(routes.PRIVACY) ||
        Array.from(this.visitedRoutes_)
            .some(route => this.isRouteHostedWithinPrivacyView_(route));
  }

  private updatePrivacyGuidePromoVisibility_() {
    if (!this.isPrivacyGuideAvailable ||
        this.privacyGuideViewedPref_ === undefined ||
        this.privacyGuideViewedPref_.value ||
        this.privacyGuideBrowserProxy_.getPromoImpressionCount() >=
            MAX_PRIVACY_GUIDE_PROMO_IMPRESSION ||
        this.currentRoute !== routes.PRIVACY) {
      this.showPrivacyGuidePromo_ = false;
      return;
    }
    this.showPrivacyGuidePromo_ = true;
    if (!this.privacyGuidePromoWasShown_) {
      this.privacyGuideBrowserProxy_.incrementPromoImpressionCount();
      this.privacyGuidePromoWasShown_ = true;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-privacy-page-index': SettingsPrivacyPageIndexElement;
  }
}

customElements.define(
    SettingsPrivacyPageIndexElement.is, SettingsPrivacyPageIndexElement);
