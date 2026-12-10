// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/policy/cr_tooltip_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
import '../icons.html.js';
import '../site_favicon.js';
import '../i18n_setup.js';

import type {CrTooltipElement} from 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import type {CrTooltipIconElement} from 'chrome://resources/cr_elements/policy/cr_tooltip_icon.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {FocusConfig} from '../focus_config.js';
import {routes} from '../route.js';
import type {Route} from '../router.js';
import {RouteObserverMixinLit, Router} from '../router.js';
import {TooltipMixinLit} from '../tooltip_mixin_lit.js';

import type {ContentSettingsTypes} from './constants.js';
import {AllSitesAction2, ContentSetting, SiteSettingSource} from './constants.js';
import {getCss} from './recent_site_permissions.css.js';
import {getHtml} from './recent_site_permissions.html.js';
import type {RawSiteException, RecentSitePermissions} from './site_settings_browser_proxy.js';
import {SiteSettingsMixinLit} from './site_settings_mixin_lit.js';
import {getLocalizationStringForContentType} from './site_settings_util.js';

export interface SettingsRecentSitePermissionsElement {
  $: {
    tooltip: CrTooltipElement,
  };
}

const SettingsRecentSitePermissionsElementBase =
    TooltipMixinLit(RouteObserverMixinLit(SiteSettingsMixinLit(
        WebUiListenerMixinLit(I18nMixinLit(CrLitElement)))));

export class SettingsRecentSitePermissionsElement extends
    SettingsRecentSitePermissionsElementBase {
  static get is() {
    return 'settings-recent-site-permissions';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      noRecentPermissions: {
        type: Boolean,
        notify: true,
      },

      /**
       * List of recent site permissions grouped by source.
       */
      recentSitePermissionsList_: {type: Array},
    };
  }

  accessor noRecentPermissions: boolean = true;
  protected accessor recentSitePermissionsList_: RecentSitePermissions[] = [];

  private shouldFocusAfterPopulation_: boolean = false;
  /**
   * When navigating to a site details sub-page, |lastSelected_| holds the
   * origin and incognito bit associated with the link that sent the user
   * there, as well as the index in recent permission list for that entry.
   * This allows for an intelligent re-focus upon a back navigation.
   */
  private lastSelected_: {origin: string, incognito: boolean, index: number}|
      null = null;

  override connectedCallback() {
    super.connectedCallback();

    this.addWebUiListener(
        'onIncognitoStatusChanged',
        (hasIncognito: boolean) =>
            this.onIncognitoStatusChanged_(hasIncognito));
    this.browserProxy.updateIncognitoStatus();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('recentSitePermissionsList_')) {
      this.noRecentPermissions = this.recentSitePermissionsList_.length === 0;
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('recentSitePermissionsList_') &&
        this.shouldFocusAfterPopulation_) {
      this.focusLastSelected_();
      this.shouldFocusAfterPopulation_ = false;
    }
  }

  getFocusConfig(): FocusConfig {
    return new Map([
      [
        routes.SITE_SETTINGS_SITE_DETAILS.path + '_' +
            routes.SITE_SETTINGS.path,
        () => {
          this.shouldFocusAfterPopulation_ = true;
        },
      ],
    ]);
  }

  /**
   * Reload the site recent site permission list whenever the user navigates
   * to the site settings page.
   */
  override currentRouteChanged(currentRoute: Route) {
    if (currentRoute.path === routes.SITE_SETTINGS.path) {
      this.populateList_();
    }
  }

  /**
   * @return a user-friendly name for the origin a set of recent permissions
   *     is associated with.
   */
  protected getDisplayName_(recentSitePermissions: RecentSitePermissions):
      string {
    return recentSitePermissions.displayName;
  }

  /**
   * @return the site scheme for the origin of a set of recent permissions.
   */
  protected getSiteScheme_({origin}: RecentSitePermissions): string {
    const url = this.toUrl(origin);
    if (!url) {
      return '';
    }
    const scheme = url.protocol.slice(0, -1);
    return scheme === 'https' ? '' : scheme;
  }

  /**
   * @return the display text which describes the set of recent permissions.
   */
  protected getPermissionsText_({recentPermissions}: RecentSitePermissions):
      string {
    // Recently changed permissions for a site are grouped into three buckets,
    // each described by a single sentence.
    const groupSentences = [
      this.getPermissionGroupText_(
          'Allowed',
          recentPermissions.filter(
              exception => exception.setting === ContentSetting.ALLOW)),
      this.getPermissionGroupText_(
          'AutoBlocked',
          recentPermissions.filter(
              exception => exception.source === SiteSettingSource.EMBARGO)),
      this.getPermissionGroupText_(
          'Blocked', recentPermissions.filter(exception => {
            return exception.setting === ContentSetting.BLOCK &&
                exception.source !== SiteSettingSource.EMBARGO;
          })),
    ].filter(string => string.length > 0);

    let finalText = '';
    // The final text may be composed of multiple sentences, so may need the
    // appropriate sentence separators.
    for (const sentence of groupSentences) {
      if (finalText.length > 0) {
        // Whitespace is a valid sentence separator w.r.t i18n.
        finalText += `${this.i18n('sentenceEnd')} ${sentence}`;
      } else {
        finalText = sentence;
      }
    }
    if (groupSentences.length > 1) {
      finalText += this.i18n('sentenceEnd');
    }
    return finalText;
  }

  /**
   * @return the display sentence which groups the provided |exceptions|
   *    together and applies the appropriate description based on |setting|.
   */
  private getPermissionGroupText_(
      setting: string, exceptions: RawSiteException[]): string {
    if (exceptions.length === 0) {
      return '';
    }

    const typeStrings = exceptions.map(exception => {
      const localizationString = getLocalizationStringForContentType(
          exception.type as ContentSettingsTypes);
      return localizationString ? this.i18n(localizationString) : '';
    });

    if (exceptions.length === 1) {
      return this.i18n(`recentPermission${setting}OneItem`, ...typeStrings);
    }
    if (exceptions.length === 2) {
      return this.i18n(`recentPermission${setting}TwoItems`, ...typeStrings);
    }

    const firstTypeString = typeStrings[0];
    assert(firstTypeString !== undefined);
    return this.i18n(
        `recentPermission${setting}MoreThanTwoItems`, firstTypeString,
        exceptions.length - 1);
  }

  /**
   * @return the correct CSS class to apply depending on this recent site
   *     permissions entry based on the index.
   */
  protected getClassForIndex_(index: number): string {
    return index === 0 ? 'first' : '';
  }

  /**
   * Called for when incognito is enabled or disabled. Only called on change
   * (opening N incognito windows only fires one message). Another message is
   * sent when the *last* incognito window closes.
   */
  private onIncognitoStatusChanged_(hasIncognito: boolean) {
    // We're only interested in the case where we transition out of incognito
    // and we are currently displaying an incognito entry.
    if (hasIncognito === false &&
        this.recentSitePermissionsList_.some(p => p.incognito)) {
      this.populateList_();
    }
  }

  /**
   * A handler for selecting a recent site permissions entry.
   */
  protected onRecentSitePermissionClick_(e: Event) {
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const item = this.recentSitePermissionsList_[index];
    assert(item);
    Router.getInstance().navigateTo(
        routes.SITE_SETTINGS_SITE_DETAILS,
        new URLSearchParams({site: item.origin}));
    this.browserProxy.recordAction(AllSitesAction2.ENTER_SITE_DETAILS);
    this.lastSelected_ = {
      index,
      origin: item.origin,
      incognito: item.incognito,
    };
  }

  protected onIncognitoTooltipClick_(e: Event) {
    this.showIncognitoTooltip_(e);
  }

  protected onIncognitoTooltipMouseenter_(e: Event) {
    this.showIncognitoTooltip_(e);
  }

  protected onIncognitoTooltipFocus_(e: Event) {
    this.showIncognitoTooltip_(e);
  }

  private showIncognitoTooltip_(e: Event) {
    e.stopPropagation();

    this.showTooltipAtTarget(this.$.tooltip, e.target as Element);
  }

  /**
   * Called after the list has finished populating and |lastSelected_| contains
   * a valid entry that should attempt to be focused. If lastSelected_ cannot
   * be found the index where it used to be is focused. This may result in
   * focusing another link arrow, or an incognito information icon. If the
   * recent permission list is empty, focus is lost.
   */
  private focusLastSelected_() {
    if (this.noRecentPermissions) {
      return;
    }
    assert(this.lastSelected_);
    const lastSelected = this.lastSelected_;
    const currentIndex =
        this.recentSitePermissionsList_.findIndex((permissions) => {
          return permissions.origin === lastSelected.origin &&
              permissions.incognito === lastSelected.incognito;
        });

    const fallbackIndex = Math.min(
        lastSelected.index, this.recentSitePermissionsList_.length - 1);

    const index = currentIndex > -1 ? currentIndex : fallbackIndex;
    const item = this.recentSitePermissionsList_[index];
    assert(item);

    if (item.incognito) {
      const icon = this.shadowRoot.querySelector<CrTooltipIconElement>(
          `#incognitoInfoIcon_${index}`);
      assert(icon);
      const toFocus = icon.getFocusableElement();
      assert(toFocus);
      focusWithoutInk(toFocus);
    } else {
      const toFocus = this.shadowRoot.querySelector<HTMLElement>(
          `#siteEntryButton_${index}`);
      assert(toFocus);
      focusWithoutInk(toFocus);
    }
  }

  /**
   * Retrieve the list of recently changed permissions and implicitly trigger
   * the update of the display list.
   */
  private async populateList_() {
    this.recentSitePermissionsList_ =
        await this.browserProxy.getRecentSitePermissions(3);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-recent-site-permissions': SettingsRecentSitePermissionsElement;
  }
}

customElements.define(
    SettingsRecentSitePermissionsElement.is,
    SettingsRecentSitePermissionsElement);
