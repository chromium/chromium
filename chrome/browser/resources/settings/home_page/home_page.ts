// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// <if expr="not is_chromeos">
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
// </if>
import '../settings_page/settings_section.js';

// <if expr="not is_chromeos">
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
// </if>
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

// <if expr="not is_chromeos">
import {routes} from '../route.js';
import type {Route} from '../router.js';
import {Router} from '../router.js';
// </if>
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './home_page.css.js';
import {getHtml} from './home_page.html.js';

// <if expr="not is_chromeos">
export interface SettingsHomePageElement {
  $: {
    importDataDialogTrigger: CrButtonElement,
  };
}
// </if>

const SettingsHomePageElementBase = SettingsViewMixinLit(CrLitElement);

export class SettingsHomePageElement extends SettingsHomePageElementBase {
  static get is() {
    return 'settings-home-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  // <if expr="not is_chromeos">
  static override get properties() {
    return {
      showImportDataDialog_: {type: Boolean},
    };
  }

  protected accessor showImportDataDialog_: boolean = false;

  override currentRouteChanged(newRoute: Route, oldRoute?: Route) {
    super.currentRouteChanged(newRoute, oldRoute);

    this.showImportDataDialog_ =
        Router.getInstance().getCurrentRoute() === routes.IMPORT_DATA;
  }

  protected onImportDataClick_() {
    Router.getInstance().navigateTo(routes.IMPORT_DATA);
  }

  protected onImportDataDialogClose_() {
    Router.getInstance().navigateToPreviousRoute();
    focusWithoutInk(this.$.importDataDialogTrigger);
  }
  // </if>
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-home-page': SettingsHomePageElement;
  }
}

customElements.define(SettingsHomePageElement.is, SettingsHomePageElement);
