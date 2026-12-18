// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Destination} from 'chrome/browser/resources/print_preview/data/destination.js';
import type {PrintPreviewDestinationListElement} from 'chrome/browser/resources/print_preview/ui/destination_list.js';
import {html} from 'third_party/lit/v3_0/lit.rollup.js';
import type {CrInfiniteListElement} from 'ui/webui/resources/cr_elements/cr_infinite_list/cr_infinite_list.js';

export interface TemplatizedDomNodes {
  'list': CrInfiniteListElement<Destination>;
}

export function getHtml(this: PrintPreviewDestinationListElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<div class="no-destinations-message" ?hidden="${this.hasDestinations_}">
  $i18n{noDestinationsMessage}
</div>

<cr-infinite-list id="list" .items="${this.matchingDestinations_}" role="grid"
    aria-rowcount="${this.matchingDestinations_.length}"
    aria-label="$i18n{printDestinationsTitle}" ?hidden="${this.hideList_}"
    item-size="32" chunk-size="30"
    .template="${(item: Destination, index: number, tabIndex: number) => html`
      <print-preview-destination-list-item class="list-item"
          id="destination_${index}"
          aria-rowindex="${this.getAriaRowindex_(index)}" tabindex="${tabIndex}"
          .searchQuery="${this.searchQuery}" .destination="${item}"
          @click="${this.onDestinationClick_}" @keydown="${this.onKeydown_}"
          role="row">
      </print-preview-destination-list-item>
    `}">
</cr-infinite-list>
<div class="throbber-container" ?hidden="${this.throbberHidden_}">
  <div class="throbber"></div>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
