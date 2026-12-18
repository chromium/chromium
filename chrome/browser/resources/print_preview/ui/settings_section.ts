// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {getCss} from 'chrome/browser/resources/print_preview/ui/settings_section.css.js';
import {getHtml} from 'chrome/browser/resources/print_preview/ui/settings_section.html.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';

export class PrintPreviewSettingsSectionElement extends CrLitElement {
  static get is() {
    return 'print-preview-settings-section';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'print-preview-settings-section': PrintPreviewSettingsSectionElement;
  }
}

export type SettingsSectionElement = PrintPreviewSettingsSectionElement;

customElements.define(
    PrintPreviewSettingsSectionElement.is, PrintPreviewSettingsSectionElement);
