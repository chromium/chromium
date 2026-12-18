// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DestinationSettingsElement} from 'chrome/browser/resources/print_preview/ui/destination_settings.js';
import {html} from 'third_party/lit/v3_0/lit.rollup.js';

export function getHtml(this: DestinationSettingsElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<print-preview-destination-select id="destinationSelect" ?dark="${this.dark}"
    .destination="${this.destination}"
    ?disabled="${this.shouldDisableDropdown_()}" ?loaded="${this.loaded_}"
    ?no-destinations="${this.noDestinations_}"
    ?pdf-printer-disabled="${this.pdfPrinterDisabled_}"
    .recentDestinationList="${this.displayedDestinations_}"
    @selected-option-change="${this.onSelectedOptionChange_}">
</print-preview-destination-select>
<cr-button id="seeMore" ?disabled="${this.shouldDisableSeeMore_()}"
    aria-label="$i18n{seeMoreDestinationsLabel}"
    @click="${this.onSeeMoreClick_}">
  $i18n{seeMoreButton}
</cr-button>
<cr-lazy-render-lit id="destinationDialog"
    .template="${() => html`
      <print-preview-destination-dialog
          .destinationStore="${this.destinationStore_}"
          @close="${this.onDialogClose_}">
      </print-preview-destination-dialog>
    `}">
</cr-lazy-render-lit>
<!--_html_template_end_-->`;
  // clang-format on
}
