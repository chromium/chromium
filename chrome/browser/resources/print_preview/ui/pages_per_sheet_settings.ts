// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/print_preview/ui/settings_section.js';

import {getHtml} from 'chrome/browser/resources/print_preview/ui/pages_per_sheet_settings.html.js';
import {getCss as getPrintPreviewSharedCss} from 'chrome/browser/resources/print_preview/ui/print_preview_shared.css.js';
import {SelectMixin} from 'chrome/browser/resources/print_preview/ui/select_mixin.js';
import {SettingsMixin} from 'chrome/browser/resources/print_preview/ui/settings_mixin.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import {getCss as getMdSelectLitCss} from 'ui/webui/resources/cr_elements/md_select_lit.css.js';

const PrintPreviewPagesPerSheetSettingsElementBase =
    SettingsMixin(SelectMixin(CrLitElement));

export class PrintPreviewPagesPerSheetSettingsElement extends
    PrintPreviewPagesPerSheetSettingsElementBase {
  static get is() {
    return 'print-preview-pages-per-sheet-settings';
  }

  static override get styles() {
    return [
      getPrintPreviewSharedCss(),
      getMdSelectLitCss(),
    ];
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      disabled: {type: Boolean},
    };
  }

  accessor disabled: boolean = false;

  override connectedCallback() {
    super.connectedCallback();

    this.onPagesPerSheetSettingChange_(this.getSettingValue('pagesPerSheet'));
    this.addSettingObserver('pagesPerSheet.value', (newValue: number) => {
      this.onPagesPerSheetSettingChange_(newValue);
    });
  }

  /**
   * @param newValue The new value of the pages per sheet setting.
   */
  private onPagesPerSheetSettingChange_(newValue: number) {
    this.selectedValue = newValue.toString();
  }

  override onProcessSelectChange(value: string) {
    this.setSetting('pagesPerSheet', parseInt(value, 10));
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'print-preview-pages-per-sheet-settings':
        PrintPreviewPagesPerSheetSettingsElement;
  }
}

export type PagesPerSheetSettingsElement =
    PrintPreviewPagesPerSheetSettingsElement;

customElements.define(
    PrintPreviewPagesPerSheetSettingsElement.is,
    PrintPreviewPagesPerSheetSettingsElement);
