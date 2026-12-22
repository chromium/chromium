// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_view_manager/cr_view_manager.js';
import './home_page.js';

import type {CrViewManagerElement} from 'chrome://resources/cr_elements/cr_view_manager/cr_view_manager.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {routes} from '../route.js';
import type {Route, SettingsRoutes} from '../router.js';
import {RouteObserverMixinLit} from '../router.js';
// clang-format off
// <if expr="not is_chromeos">
import type {SearchResult} from '../search_settings.js';
// </if>
// clang-format on
import type {SettingsPlugin} from '../settings_main/settings_plugin.js';
import {SearchableViewContainerMixinLit} from '../settings_page/searchable_view_container_mixin_lit.js';

import {getCss} from './home_page_index.css.js';
import {getHtml} from './home_page_index.html.js';

export interface SettingsHomePageIndexElement {
  $: {
    viewManager: CrViewManagerElement,
  };
}

const SettingsHomePageIndexElementBase =
    SearchableViewContainerMixinLit(RouteObserverMixinLit(CrLitElement));

export class SettingsHomePageIndexElement extends
    SettingsHomePageIndexElementBase implements SettingsPlugin {
  static get is() {
    return 'settings-home-page-index';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      routes_: {type: Object},
    };
  }

  protected accessor routes_: SettingsRoutes = routes;

  protected readonly enableDeviceTabVisibilitySettings_: boolean =
      loadTimeData.getBoolean('enableDeviceTabVisibilitySettings');
  // <if expr="not is_chromeos">
  protected readonly replaceManageProfileWithDialog_: boolean =
      loadTimeData.getBoolean('replaceManageProfileWithDialog');
  private currentQuery_: string = '';
  // </if>

  override currentRouteChanged(newRoute: Route, oldRoute?: Route) {
    super.currentRouteChanged(newRoute, oldRoute);

    // Need to wait for currentRouteChanged observers on child views to run
    // first, before switching views.
    queueMicrotask(() => {
      switch (newRoute) {
        case routes.BASIC:
          this.$.viewManager.switchView(
              'parent', 'no-animation', 'no-animation');
          break;
        case routes.SYNC:
          this.$.viewManager.switchView('sync', 'no-animation', 'no-animation');
          break;
        case routes.SYNC_ADVANCED:
          this.$.viewManager.switchView(
              'syncControls', 'no-animation', 'no-animation');
          break;
        case routes.ACCOUNT:
          this.$.viewManager.switchView(
              'account', 'no-animation', 'no-animation');
          break;
        case routes.GOOGLE_SERVICES:
          this.$.viewManager.switchView(
              'googleServices', 'no-animation', 'no-animation');
          break;
        case routes.DEVICE_TAB_VISIBILITY:
          assert(this.enableDeviceTabVisibilitySettings_);
          this.$.viewManager.switchView(
              'deviceTabVisibility', 'no-animation', 'no-animation');
          break;
        // <if expr="not is_chromeos">
        case routes.IMPORT_DATA:
          // Switch to settings-home-page since this dialog resides
          // there, otherwise it will not be visible even if open.
          this.$.viewManager.switchView(
              'parent', 'no-animation', 'no-animation');
          break;
        case routes.MANAGE_PROFILE:
          assert(!this.replaceManageProfileWithDialog_);
          this.$.viewManager.switchView(
              'manageProfile', 'no-animation', 'no-animation');
          break;
        // </if>
        default:
          // Nothing to do. Other parent elements are responsible for updating
          // the displayed contents.
          break;
      }
    });
  }

  // <if expr="not is_chromeos">
  override async searchContents(query: string): Promise<SearchResult> {
    this.currentQuery_ = query;
    if (query !== '') {
      await this.updateComplete;
      const homePage = this.$.viewManager.querySelector('settings-home-page');
      assert(homePage);
      await homePage.ensureDefaultBrowserState();
      if (query !== this.currentQuery_) {
        return {
          canceled: true,
          matchCount: 0,
          wasClearSearch: false,
        };
      }
    }
    return super.searchContents(query);
  }
  // </if>
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-home-page-index': SettingsHomePageIndexElement;
  }
}

customElements.define(
    SettingsHomePageIndexElement.is, SettingsHomePageIndexElement);
