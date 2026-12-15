// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import 'ui/webui/resources/cr_elements/cr_shared_vars.css.js';
import 'ui/webui/resources/cr_elements/cr_toolbar/cr_toolbar.js';
import 'ui/webui/resources/cr_elements/icons.html.js';
import 'ui/webui/resources/js/util.js';
import '/strings.m.js';

import type {MojomData} from 'chrome/browser/resources/downloads/data.js';
import {SearchService} from 'chrome/browser/resources/downloads/search_service.js';
import {getCss} from 'chrome/browser/resources/downloads/toolbar.css.js';
import {getHtml} from 'chrome/browser/resources/downloads/toolbar.html.js';
import {browserProxyFactory} from 'chrome/browser/ui/webui/downloads/downloads.mojom-webui.js';
import type {BrowserProxy} from 'chrome/browser/ui/webui/downloads/downloads.mojom-webui.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'third_party/lit/v3_0/lit.rollup.js';
import {getToastManager} from 'ui/webui/resources/cr_elements/cr_toast/cr_toast_manager.js';
import type {CrToolbarElement} from 'ui/webui/resources/cr_elements/cr_toolbar/cr_toolbar.js';
import {assert} from 'ui/webui/resources/js/assert.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

export interface DownloadsToolbarElement {
  $: {
    clearAll: HTMLElement,
    toolbar: CrToolbarElement,
  };
}

export class DownloadsToolbarElement extends CrLitElement {
  static get is() {
    return 'downloads-toolbar';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hasClearableDownloads: {type: Boolean},
      items: {type: Array},
      spinnerActive: {type: Boolean},
    };
  }

  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  accessor hasClearableDownloads: boolean = false;
  accessor spinnerActive: boolean = false;
  accessor items: MojomData[] = [];

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('hasClearableDownloads')) {
      this.updateClearAll_();
    }
  }

  /** @return Whether removal can be undone. */
  canUndo(): boolean {
    return !this.isSearchFocused();
  }

  /** @return Whether "Clear all" should be allowed. */
  canClearAll(): boolean {
    return this.getSearchText().length === 0 && this.hasClearableDownloads;
  }

  /** @return The full text being searched. */
  getSearchText(): string {
    return this.$.toolbar.getSearchField().getValue();
  }

  focusOnSearchInput() {
    this.$.toolbar.getSearchField().showAndFocus();
  }

  isSearchFocused(): boolean {
    return this.$.toolbar.getSearchField().isSearchFocused();
  }

  protected onClearAllClick_(e: Event) {
    assert(this.canClearAll());
    this.browserProxy_.handler.clearAll();
    const canUndo =
        this.items.some(data => !data.isDangerous && !data.isInsecure);
    getToastManager().show(
        loadTimeData.getString('toastClearedAll'),
        /* hideSlotted= */ !canUndo);
    // Stop propagating a click to the document to remove toast.
    e.stopPropagation();
    e.preventDefault();
  }

  protected onSearchChanged_(event: CustomEvent<string>) {
    const searchService = SearchService.getInstance();
    if (searchService.search(event.detail)) {
      this.spinnerActive = searchService.isSearching();
      this.fire('spinner-active-changed', {value: this.spinnerActive});
    }
    this.updateClearAll_();
  }

  private updateClearAll_() {
    this.$.clearAll.hidden = !this.canClearAll();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'downloads-toolbar': DownloadsToolbarElement;
  }
}

customElements.define(DownloadsToolbarElement.is, DownloadsToolbarElement);
