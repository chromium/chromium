// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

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
      ${this.getOptions_().length > 0 ? html`
        <div id="options" role="group" aria-labelledby="heading">
          ${this.getOptions_().map((item, index) => html`
            <cr-button class="tonal-button option-button" data-index="${index}"
                ?disabled="${this.isSubmitted_()}"
                @click="${this.onOptionClick_}">
              ${item}
            </cr-button>
          `)}
        </div>
      ` : ''}
      ${this.showsBinaryApproval_() ? html`
        <cr-button id="approveButton" class="tonal-button"
            ?disabled="${this.isSubmitted_()}" @click="${this.onApproveClick_}">
          ${this.getApproveLabel_()}
        </cr-button>
      ` : ''}
      ${this.showsReplyInput_() ? html`
        <form id="replyForm" ?data-invalid="${this.isReplyTooLong_()}"
            @submit="${this.onReplySubmit_}">
          <input id="replyInput" type="text" .value="${this.replyText_}"
              placeholder="$i18n{promptReplyPlaceholder}"
              aria-label="$i18n{promptReplyPlaceholder}"
              aria-invalid="${this.isReplyTooLong_() ? 'true' : 'false'}"
              aria-describedby="${
                  this.isReplyTooLong_() ? 'replyError' : nothing}"
              ?disabled="${this.isSubmitted_()}" @input="${this.onReplyInput_}">
          <cr-icon-button id="sendReplyButton" iron-icon="cr:arrow-forward"
              aria-label="$i18n{promptReplySend}" title="$i18n{promptReplySend}"
              ?disabled="${!this.canSubmitReply_()}"
              @click="${this.onSendReplyClick_}">
          </cr-icon-button>
        </form>
        ${this.isReplyTooLong_() ? html`
          <p id="replyError" role="alert">$i18n{promptReplyTooLong}</p>
        ` : ''}
      ` : ''}
      <cr-button id="declineButton"
          class="${this.getOptions_().length > 0 ? '' : 'tonal-button'}"
          ?disabled="${this.isSubmitted_()}" @click="${this.onDeclineClick_}">
        ${this.getDeclineLabel_()}
      </cr-button>
    </div>
  </section>
` : ''}
<!--_html_template_end_-->`;
}
