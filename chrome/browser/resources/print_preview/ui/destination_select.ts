// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/ui/icons.html.js';
import 'chrome/browser/resources/print_preview/ui/settings_section.js';
import 'ui/webui/resources/js/util.js';
import '/strings.m.js';

import type {Destination} from 'chrome/browser/resources/print_preview/data/destination.js';
import {PDF_DESTINATION_KEY} from 'chrome/browser/resources/print_preview/data/destination.js';
import {getSelectDropdownBackground} from 'chrome/browser/resources/print_preview/print_preview_utils.js';
import {getCss} from 'chrome/browser/resources/print_preview/ui/destination_select.css.js';
import {getHtml} from 'chrome/browser/resources/print_preview/ui/destination_select.html.js';
import {SelectMixin} from 'chrome/browser/resources/print_preview/ui/select_mixin.js';
import type {PropertyValues} from 'third_party/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import {IconsetMap} from 'ui/webui/resources/cr_elements/cr_icon/iconset_map.js';
import {assert} from 'ui/webui/resources/js/assert.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

export interface PrintPreviewDestinationSelectElement {
  $: {
    select: HTMLSelectElement,
  };
}

const PrintPreviewDestinationSelectElementBase = SelectMixin(CrLitElement);

export class PrintPreviewDestinationSelectElement extends
    PrintPreviewDestinationSelectElementBase {
  static get is() {
    return 'print-preview-destination-select';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      dark: {type: Boolean},
      destination: {type: Object},
      disabled: {type: Boolean},
      loaded: {type: Boolean},
      noDestinations: {type: Boolean},
      pdfPrinterDisabled: {type: Boolean},
      recentDestinationList: {type: Array},
      pdfDestinationKey_: {type: String},
    };
  }

  accessor dark: boolean = false;
  accessor destination: Destination|null = null;
  accessor disabled: boolean = false;
  accessor loaded: boolean = false;
  accessor noDestinations: boolean = false;
  accessor pdfPrinterDisabled: boolean = false;
  accessor recentDestinationList: Destination[] = [];
  protected accessor pdfDestinationKey_: string = PDF_DESTINATION_KEY;

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('noDestinations') ||
        changedProperties.has('recentDestinationList') ||
        changedProperties.has('selectedValue')) {
      this.$.select.value =
          this.noDestinations ? 'noDestinations' : this.selectedValue;
    }
  }

  override focus() {
    this.$.select.focus();
  }

  /** Sets the select to the current value of |destination|. */
  updateDestination() {
    this.selectedValue = this.destination?.key || '';
  }

  /**
   * Returns the iconset and icon for the selected printer. If printer details
   * have not yet been retrieved from the backend, attempts to return an
   * appropriate icon early based on the printer's sticky information.
   * @return The iconset and icon for the current selection.
   */
  private getDestinationIcon_(): string {
    if (!this.selectedValue) {
      return '';
    }

    // If the destination matches the selected value, pull the icon from the
    // destination.
    if (this.destination && this.destination.key === this.selectedValue) {
      return this.destination.icon;
    }

    // Check for the Save as PDF id first.
    if (this.selectedValue === PDF_DESTINATION_KEY) {
      return 'cr:draft-filled';
    }

    // Otherwise, must be in the recent list.
    const recent = this.recentDestinationList.find(d => {
      return d.key === this.selectedValue;
    });
    if (recent && recent.icon) {
      return recent.icon;
    }

    // The key/recent destinations don't have information about what icon to
    // use, so just return the generic print icon for now. It will be updated
    // when the destination is set.
    return loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'print-preview:print-filled' :
        'print-preview:print-old';
  }

  /**
   * @return An inline svg corresponding to the icon for the current
   *     destination and the image for the dropdown arrow.
   */
  protected getBackgroundImages_(): string {
    const icon = this.getDestinationIcon_();
    if (!icon) {
      return '';
    }

    let iconSetAndIcon = null;
    if (this.noDestinations) {
      iconSetAndIcon = ['cr', 'error'];
    }
    iconSetAndIcon = iconSetAndIcon || icon.split(':');

    const iconset = IconsetMap.getInstance().get(iconSetAndIcon[0]!);
    assert(iconset);
    return getSelectDropdownBackground(iconset, iconSetAndIcon[1]!, this);
  }

  override onProcessSelectChange(value: string) {
    this.fire('selected-option-change', value);
  }

  /**
   * Return the options currently visible to the user for testing purposes.
   */
  getVisibleItemsForTest(): NodeListOf<HTMLOptionElement> {
    return this.shadowRoot.querySelectorAll<HTMLOptionElement>(
        'option:not([hidden])');
  }

  protected isSelected_(destinationKey: string): boolean {
    return this.selectedValue === destinationKey;
  }
}

export type DestinationSelectElement = PrintPreviewDestinationSelectElement;

declare global {
  interface HTMLElementTagNameMap {
    'print-preview-destination-select': PrintPreviewDestinationSelectElement;
  }
}

customElements.define(
    PrintPreviewDestinationSelectElement.is,
    PrintPreviewDestinationSelectElement);
