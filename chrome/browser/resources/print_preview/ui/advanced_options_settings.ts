// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/ui/advanced_settings_dialog.js';
import 'chrome/browser/resources/print_preview/ui/settings_section.js';
import 'ui/webui/resources/cr_elements/cr_button/cr_button.js';

import type {Destination} from 'chrome/browser/resources/print_preview/data/destination.js';
import {getCss} from 'chrome/browser/resources/print_preview/ui/advanced_options_settings.css.js';
import {getHtml} from 'chrome/browser/resources/print_preview/ui/advanced_options_settings.html.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {CrButtonElement} from 'ui/webui/resources/cr_elements/cr_button/cr_button.js';

interface PrintPreviewAdvancedOptionsSettingsElement {
  $: {
    button: CrButtonElement,
  };
}

class PrintPreviewAdvancedOptionsSettingsElement extends CrLitElement {
  static get is() {
    return 'print-preview-advanced-options-settings';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      disabled: {type: Boolean},
      destination: {type: Object},
      showAdvancedDialog_: {type: Boolean},
    };
  }

  accessor disabled: boolean = false;
  accessor destination: Destination|null = null;
  protected accessor showAdvancedDialog_: boolean = false;

  protected onButtonClick_() {
    this.showAdvancedDialog_ = true;
  }

  protected onDialogClose_() {
    this.showAdvancedDialog_ = false;
    this.$.button.focus();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'print-preview-advanced-options-settings':
        PrintPreviewAdvancedOptionsSettingsElement;
  }
}

export type AdvancedOptionsSettingsElement =
    PrintPreviewAdvancedOptionsSettingsElement;

customElements.define(
    PrintPreviewAdvancedOptionsSettingsElement.is,
    PrintPreviewAdvancedOptionsSettingsElement);
