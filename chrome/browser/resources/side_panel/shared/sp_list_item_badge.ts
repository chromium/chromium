// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview A badge component that is used to denote additional information
 * or an updated state and is displayed inside of a cr-url-list-item.
 */

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './sp_list_item_badge.css.js';
import {getHtml} from './sp_list_item_badge.html.js';

export class SpListItemBadgeElement extends CrLitElement {
  static get is() {
    return 'sp-list-item-badge';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      wasUpdated: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  accessor wasUpdated: boolean = false;
}

declare global {
  interface HTMLElementTagNameMap {
    'sp-list-item-badge': SpListItemBadgeElement;
  }
}

customElements.define(SpListItemBadgeElement.is, SpListItemBadgeElement);
