// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskPromptCardElement} from './prompt_card.js';

export function getHtml(this: ActorTaskPromptCardElement) {
  return html`<!--_html_template_start_-->
${this.request ? html`
  <section id="card" aria-labelledby="heading">
    <h2 id="heading">${this.getHeading_()}</h2>
    ${this.getMessage_() ? html`
      <p id="message">${this.getMessage_()}</p>
    ` : ''}
    <div id="actions">
      <cr-button id="approveButton" class="tonal-button"
          ?disabled="${this.isSubmitted_()}" @click="${this.onApproveClick_}">
        $i18n{promptConfirmApprove}
      </cr-button>
      <cr-button id="declineButton" class="tonal-button"
          ?disabled="${this.isSubmitted_()}" @click="${this.onDeclineClick_}">
        $i18n{promptConfirmDecline}
      </cr-button>
    </div>
  </section>
` : ''}
<!--_html_template_end_-->`;
}
