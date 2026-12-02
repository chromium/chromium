// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import 'chrome://resources/cr_elements/cr_radio_group/cr_radio_group.js';
import 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button.js';
import 'chrome://resources/cr_elements/cr_shared_vars.css.js';

import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {BrowsingDataHandling} from './managed_user_profile_notice_browser_proxy.js';
import {getCss} from './managed_user_profile_notice_data_handling_refresh.css.js';
import {getHtml} from './managed_user_profile_notice_data_handling_refresh.html.js';

export class ManagedUserProfileNoticeDataHandlingRefreshElement extends
    CrLitElement {
  static get is() {
    return 'managed-user-profile-notice-data-handling-refresh';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      title: {type: String},
      separateDataChoiceTitle: {type: String},
      separateDataChoiceDetails: {type: String},
      mergeDataChoiceTitle: {type: String},
      mergeDataChoiceDetails: {type: String},
      selectedDataHandling: {type: String, notify: true},
    };
  }

  override accessor title: string = '';
  accessor separateDataChoiceTitle: string = '';
  accessor separateDataChoiceDetails: string = '';
  accessor mergeDataChoiceTitle: string = '';
  accessor mergeDataChoiceDetails: string = '';
  accessor selectedDataHandling: BrowsingDataHandling|undefined;

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    const titleElement = this.shadowRoot.querySelector<HTMLElement>('.title');
    assert(titleElement);
    titleElement.focus();
  }

  protected onSelectedChanged_(e: CustomEvent<{value: BrowsingDataHandling}>) {
    this.selectedDataHandling = e.detail.value;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'managed-user-profile-notice-data-handling-refresh':
        ManagedUserProfileNoticeDataHandlingRefreshElement;
  }
}

customElements.define(
    ManagedUserProfileNoticeDataHandlingRefreshElement.is,
    ManagedUserProfileNoticeDataHandlingRefreshElement);
