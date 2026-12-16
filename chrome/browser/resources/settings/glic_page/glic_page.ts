// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import '../icons.html.js';
// <if expr="_google_chrome">
import '../internal/icons.html.js';
// </if>

import '../settings_page/settings_section.js';

import type {CrLinkRowElement} from 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert, assertNotReached} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {AiPageActions} from '../ai_page/constants.js';
import {loadTimeData} from '../i18n_setup.js';
import type {MetricsBrowserProxy} from '../metrics_browser_proxy.js';
import {AiPageInteractions, MetricsBrowserProxyImpl} from '../metrics_browser_proxy.js';
import {routes} from '../route.js';
import {Router} from '../router.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './glic_page.css.js';
import {getHtml} from './glic_page.html.js';

export interface SettingsGlicPageElement {
  $: {
    glicLinkRow: CrLinkRowElement,
    learnMoreLabel: HTMLAnchorElement,
  };
}

const SettingsGlicPageElementBase =
    SettingsViewMixinLit(I18nMixinLit(CrLitElement));

export class SettingsGlicPageElement extends SettingsGlicPageElementBase {
  static get is() {
    return 'settings-glic-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  protected readonly settingsRefresh2026Enabled_: boolean =
      loadTimeData.getString('settingsRefresh2026') !== '';
  protected readonly showInlineCueMenuControl_: boolean =
      loadTimeData.getBoolean('showInlineCueMenuControl');
  private metricsBrowserProxy_: MetricsBrowserProxy =
      MetricsBrowserProxyImpl.getInstance();

  protected onGlicPageClick_() {
    Router.getInstance().navigateTo(routes.GEMINI);
  }

  protected onInlineCueMenuRowClick_() {
    this.metricsBrowserProxy_.recordAiPageInteractions(
        AiPageInteractions.INLINE_CUE_MENU_CLICK);
    this.metricsBrowserProxy_.recordAction(AiPageActions.INLINE_CUE_MENU_CLICK);

    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().INLINE_CUE_MENU);
  }

  protected onSettingsPageLearnMoreClick_(event: Event) {
    this.metricsBrowserProxy_.recordAction(
        AiPageActions.GLIC_COLLAPSED_LEARN_MORE_CLICKED);
    // Prevent navigation to the Glic page if only the learn more link was
    // clicked.
    event.stopPropagation();
  }

  // SettingsViewMixin implementation.
  override getFocusConfig() {
    const map = new Map([
      [routes.GEMINI.path, '#glicLinkRow'],
    ]);
    if (this.settingsRefresh2026Enabled_ && routes.INLINE_CUE_MENU) {
      map.set(routes.INLINE_CUE_MENU.path, '#inlineCueMenuRow');
    }
    return map;
  }

  // SettingsViewMixin implementation.
  override getAssociatedControlFor(childViewId: string): HTMLElement {
    switch (childViewId) {
      case 'gemini':
        return this.$.glicLinkRow;
      case 'inlineCueMenu': {
        assert(
            this.settingsRefresh2026Enabled_ && this.showInlineCueMenuControl_);
        const control =
            this.shadowRoot.querySelector<HTMLElement>('#inlineCueMenuRow');
        assert(control);
        return control;
      }
      default:
        assertNotReached();
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-glic-page': SettingsGlicPageElement;
  }
}

customElements.define(SettingsGlicPageElement.is, SettingsGlicPageElement);
