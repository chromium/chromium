// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {AiFeedbackDialogElement} from './ai_feedback_dialog.js';

export function getHtml(this: AiFeedbackDialogElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<cr-dialog id="aiFeedbackDialog" show-on-attach ignore-popstate
    consume-keydown-event>
  <div slot="title">
    ${this.isChecklistView_() ? html`
      <div class="dialog-title">$i18n{aiPlaybackFeedbackDialogTitle}</div>
    ` : html`
      <div class="dialog-title-row">
        <cr-icon-button id="backButton" iron-icon="cr:arrow-back"
            aria-label="$i18n{aiPlaybackFeedbackBack}"
            title="$i18n{aiPlaybackFeedbackBack}" @click="${this.onBackClick_}">
        </cr-icon-button>
        <div class="dialog-title">$i18n{aiPlaybackFeedbackReasonOther}</div>
      </div>
    `}
  </div>

  <div slot="header" class="dialog-subtitle">
    ${this.i18n(
        this.isChecklistView_() ? 'aiPlaybackFeedbackDialogSubtitle' :
                                  'aiPlaybackFeedbackOtherSubtitle')}
  </div>

  <div slot="body" class="feedback-body">
    ${this.isChecklistView_() ? html`
      <div id="reasonGroup" role="group"
          aria-label="$i18n{aiPlaybackFeedbackDialogSubtitle}">
        ${this.reasonOptions_.map(item => html`
          <cr-checkbox class="reason-checkbox" data-reason="${item.id}"
              ?checked="${this.selectedReasons_.includes(item.id)}"
              @checked-changed="${this.onReasonCheckedChanged_}">
            ${item.label}
          </cr-checkbox>
        `)}
        ${this.isOtherEnabled_ ? html`
          <button id="otherOptionRow" type="button"
              @click="${this.onOtherRowClick_}">
            <span>$i18n{aiPlaybackFeedbackReasonOther}</span>
            <cr-icon icon="cr:chevron-right" aria-hidden="true"></cr-icon>
          </button>
        ` : ''}
      </div>
    ` : html`
      <cr-textarea id="otherFeedbackInput"
          placeholder="$i18n{aiPlaybackFeedbackOtherPlaceholder}" rows="4"
          autogrow .value="${this.otherFeedbackText_}"
          @value-changed="${this.onOtherTextValueChanged_}">
      </cr-textarea>
    `}
  </div>

  <div slot="button-container">
    <cr-button class="cancel-button" id="cancelButton"
        @click="${this.onCancelButtonClick_}">
      $i18n{cancel}
    </cr-button>
    <cr-button class="action-button" id="submitButton"
        ?disabled="${!this.canSubmit_()}" @click="${this.onSubmitClick_}">
      $i18n{aiPlaybackFeedbackSubmit}
    </cr-button>
  </div>
</cr-dialog>
<!--_html_template_end_-->`;
  // clang-format on
}
