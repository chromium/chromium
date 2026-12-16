// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/cr_elements/i18n_html.js';

import type {ExtensionsOptionsDialogElement} from './options_dialog.js';

export function getHtml(this: ExtensionsOptionsDialogElement) {
  return html`
<cr-dialog id="dialog" close-text="$i18n{close}" @close="${this.onClose_}"
    show-close-button>
  <div slot="title">
    <div id="icon-and-name-wrapper">
      <img id="icon" src="${this.data_?.iconUrl || ''}" alt="">
      <span>${this.data_?.name || ''}</span>
    </div>
  </div>
  <div slot="body" id="body"></div>
</cr-dialog>`;
}
