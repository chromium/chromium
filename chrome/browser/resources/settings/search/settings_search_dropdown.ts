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

import {loadTimeData} from '../i18n_setup.js';
import {RouteObserverMixinLit, Router} from '../router.js';
import type {Route} from '../router.js';
import type {SearchResult} from '../settings_search.mojom-webui.js';

import {getCss} from './settings_search_dropdown.css.js';
import {getHtml} from './settings_search_dropdown.html.js';
import {SettingsSearchManagerImpl} from './settings_search_manager.js';

/** Returns the index of the result whose row `e` was fired on. */
function getResultIndex(e: Event): number {
  return Number((e.currentTarget as HTMLElement).dataset['index']);
}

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
      dismissed_: {type: Boolean},
      results_: {type: Array},
      selectedIndex_: {type: Number},
    };
  }

  accessor query: string = '';
  private accessor dismissed_: boolean = false;
  protected accessor results_: SearchResult[] = [];
  protected accessor selectedIndex_: number = -1;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('results_')) {
      this.selectedIndex_ = -1;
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

  override currentRouteChanged(_newRoute: Route, oldRoute?: Route) {
    // RouteObserverMixinLit calls currentRouteChanged() on connection with
    // `oldRoute === undefined`. Only dismiss on actual navigations.
    if (!oldRoute) {
      return;
    }
    // Dismiss on every navigation, including Back/Forward and navigating to a
    // result, so that results aren't shown over the new page.
    this.hide();
  }

  /** Shows the results, if there are any. */
  show() {
    this.dismissed_ = false;
  }

  /** Hides the results. */
  hide() {
    this.dismissed_ = true;
    this.selectedIndex_ = -1;
  }

  /**
   * Selects the result after the selected one, or the first result if the
   * last or no result is selected. Reopens the dropdown instead if it's
   * closed, e.g. after navigating to a result.
   * @return Whether there are results, i.e. whether this did anything.
   */
  selectNext(): boolean {
    if (!this.results_.length) {
      return false;
    }
    if (this.dismissed_) {
      this.dismissed_ = false;
      return true;
    }
    this.selectedIndex_ = (this.selectedIndex_ + 1) % this.results_.length;
    return true;
  }

  /**
   * Selects the result before the selected one, or the last result if the
   * first or no result is selected.
   * @return Whether a result was selected, i.e. whether results are shown.
   */
  selectPrevious(): boolean {
    if (this.shouldHideDropdown_()) {
      return false;
    }
    this.selectedIndex_ = this.selectedIndex_ <= 0 ? this.results_.length - 1 :
                                                     this.selectedIndex_ - 1;
    return true;
  }

  /**
   * Navigates to the selected result, or to the first (most relevant) result
   * if none is selected.
   * @return Whether it navigated, i.e. whether results are shown.
   */
  navigateToSelected(): boolean {
    if (this.shouldHideDropdown_()) {
      return false;
    }
    const result = this.results_[Math.max(this.selectedIndex_, 0)];
    assert(result);
    this.navigateToResult_(result);
    return true;
  }

  /**
   * Keeps focus in the search field when a result is pressed, so that the
   * dropdown doesn't close before the click.
   */
  protected onDropdownPointerdown_(e: PointerEvent) {
    e.preventDefault();
  }

  protected getListboxAriaLabel_(): string {
    return loadTimeData.getStringF('searchResults', this.query.trim());
  }

  /**
   * Selects the row under the pointer, so that Enter opens what's highlighted.
   */
  protected onResultPointerenter_(e: Event) {
    this.selectedIndex_ = getResultIndex(e);
  }

  /**
   * Clears the selection when the pointer leaves the dropdown, so that a
   * hovered row doesn't stay highlighted.
   */
  protected onDropdownPointerleave_() {
    this.selectedIndex_ = -1;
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
    return this.dismissed_ || !this.results_.length;
  }

  protected onResultClick_(e: Event) {
    const result = this.results_[getResultIndex(e)];
    assert(result);
    this.navigateToResult_(result);
  }

  /** Navigates to `result`'s setting. */
  private navigateToResult_(result: SearchResult) {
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
