// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'settings-search-dropdown' shows the results of a Settings search below the
 * toolbar search field (behind the enableSettingsSearch2026 flag).
 */

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../icons.html.js';
// <if expr="_google_chrome">
import '../internal/icons.html.js';
// </if>
import '../privacy_icons.html.js';

import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {RouteObserverMixinLit, Router} from '../router.js';
import type {SearchResult} from '../settings_search.mojom-webui.js';

import {getCss} from './settings_search_dropdown.css.js';
import {getHtml} from './settings_search_dropdown.html.js';
import {SettingsSearchManagerImpl} from './settings_search_manager.js';

export interface SettingsSearchDropdownElement {
  $: {
    dropdown: HTMLElement,
  };
}

const SettingsSearchDropdownElementBase = RouteObserverMixinLit(CrLitElement);

export class SettingsSearchDropdownElement extends
    SettingsSearchDropdownElementBase {
  static get is() {
    return 'settings-search-dropdown';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      query: {type: String},
      open_: {type: Boolean},
      results_: {type: Array},
    };
  }

  accessor query: string = '';
  private accessor open_: boolean = false;
  protected accessor results_: SearchResult[] = [];

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    // Reopen whenever the query changes. Empty and short queries have no
    // results, so the dropdown stays hidden for them.
    if (changedProperties.has('query')) {
      this.open_ = true;
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    // Skip the initial update from `undefined`, so that no search runs while
    // the element is being initialized.
    if (changedProperties.has('query') &&
        changedProperties.get('query') !== undefined) {
      this.onQueryChanged_();
    }
  }

  override currentRouteChanged() {
    // Close on every navigation, including Back/Forward and navigating to a
    // result, so that results aren't shown over the new page.
    this.open_ = false;
  }

  /** Requests results for `query` and shows them. */
  private async onQueryChanged_(): Promise<void> {
    const request =
        await SettingsSearchManagerImpl.getInstance().search(this.query);
    if (request.canceled) {
      // A newer query replaced this request, and `results_` is updated when
      // that query's results arrive. Keep showing the current results until
      // then.
      return;
    }
    // A result whose route doesn't exist (e.g. its page is hidden) can't be
    // navigated to, so don't show it.
    const router = Router.getInstance();
    this.results_ = request.results.filter(
        result => router.getRouteForPath(result.route) !== null);
  }

  /** Returns the icon of the route that contains `item`. */
  protected getResultIcon_(item: SearchResult): string {
    const route = Router.getInstance().getRouteForPath(item.route);
    assert(route);
    return route.getIcon();
  }

  protected shouldHideDropdown_(): boolean {
    return !this.open_ || !this.results_.length;
  }

  /** Navigates to the clicked result's setting. */
  protected onResultClick_(e: Event) {
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const result = this.results_[index];
    assert(result);
    const router = Router.getInstance();
    const route = router.getRouteForPath(result.route);
    assert(route);
    const params = new URLSearchParams({settingId: String(result.id)});
    // Let settings-ui know that the upcoming navigation comes from a result,
    // so that it keeps the search query.
    this.fire('search-result-selected');
    if (route === router.getCurrentRoute()) {
      // Replace the history entry for a result on the current page, so that
      // Back goes to the previous page.
      router.updateRouteParams(params);
      return;
    }
    router.navigateTo(route, params, /* removeSearch */ true);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-search-dropdown': SettingsSearchDropdownElement;
  }
}

customElements.define(
    SettingsSearchDropdownElement.is, SettingsSearchDropdownElement);
