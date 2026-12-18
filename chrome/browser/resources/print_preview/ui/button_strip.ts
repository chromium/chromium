// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import 'ui/webui/resources/cr_elements/cr_shared_vars.css.js';
import '/strings.m.js';

import type {Destination} from 'chrome/browser/resources/print_preview/data/destination.js';
import {PrinterType} from 'chrome/browser/resources/print_preview/data/destination.js';
import {State} from 'chrome/browser/resources/print_preview/data/state.js';
import {getCss} from 'chrome/browser/resources/print_preview/ui/button_strip.css.js';
import {getHtml} from 'chrome/browser/resources/print_preview/ui/button_strip.html.js';
import type {PropertyValues} from 'third_party/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {CrButtonElement} from 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import {assertNotReachedCase} from 'ui/webui/resources/js/assert.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';


export class PrintPreviewButtonStripElement extends CrLitElement {
  static get is() {
    return 'print-preview-button-strip';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      destination: {type: Object},
      firstLoad: {type: Boolean},
      state: {type: Number},
      printButtonEnabled_: {type: Boolean},
      printButtonLabel_: {type: String},
    };
  }

  accessor destination: Destination|null = null;
  accessor firstLoad: boolean = false;
  accessor state: State = State.NOT_READY;
  protected accessor printButtonEnabled_: boolean = false;
  protected accessor printButtonLabel_: string =
      loadTimeData.getString('printButton');
  private lastState_: State = State.NOT_READY;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('destination')) {
      this.printButtonLabel_ =
          loadTimeData.getString(this.isPdf_() ? 'saveButton' : 'printButton');
    }

    if (changedProperties.has('state')) {
      this.updatePrintButtonEnabled_();
    }
  }

  protected onPrintClick_() {
    this.fire('print-requested');
  }

  protected onCancelClick_() {
    this.fire('cancel-requested');
  }

  private isPdf_(): boolean {
    return !!this.destination &&
        this.destination.type === PrinterType.PDF_PRINTER;
  }

  private updatePrintButtonEnabled_() {
    switch (this.state) {
      case State.READY:
        this.printButtonEnabled_ = true;
        if (this.firstLoad || this.lastState_ === State.PRINTING) {
          this.shadowRoot
              .querySelector<CrButtonElement>(
                  'cr-button.action-button')!.focus();
          this.fire('print-button-focused');
        }
        break;
      case State.NOT_READY:
      case State.PRINT_PENDING:
      case State.HIDDEN:
      case State.PRINTING:
      case State.SYSTEM_DIALOG:
      case State.ERROR:
      case State.FATAL_ERROR:
      case State.CLOSING:
        this.printButtonEnabled_ = false;
        break;
      default:
        assertNotReachedCase(this.state);
    }
    this.lastState_ = this.state;
  }
}

export type ButtonStripElement = PrintPreviewButtonStripElement;

declare global {
  interface HTMLElementTagNameMap {
    'print-preview-button-strip': PrintPreviewButtonStripElement;
  }
}

customElements.define(
    PrintPreviewButtonStripElement.is, PrintPreviewButtonStripElement);
