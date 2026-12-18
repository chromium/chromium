// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ComposeResultTextElement} from 'chrome/browser/resources/compose/result_text.js';
import {html} from 'third_party/lit/v3_0/lit.rollup.js';

export function getHtml(this: ComposeResultTextElement) {
  return html`<!--_html_template_start_-->
<div id="root">
  <div id="resultText" class="result-text"
      ?hidden="${this.textInput.streamingEnabled}"
      contenteditable="plaintext-only" @focusin="${this.onFocusin_}"
      @focusout="${this.onFocusout_}" aria-label="$i18n{resultText}"><!--
  --></div>
  <div id="partialResultText" class="result-text"
      ?hidden="${!this.textInput.streamingEnabled}"
      contenteditable="${this.partialTextCanEdit_()}"
      @focusin="${this.onFocusin_}" @focusout="${this.onFocusout_}"><!--
    -->${this.displayedChunks_.map(item => html`<!--
      --><span>${item.text}</span><!--
    -->`)}<!--
  --></div>
</div>
<!--_html_template_end_-->`;
}
