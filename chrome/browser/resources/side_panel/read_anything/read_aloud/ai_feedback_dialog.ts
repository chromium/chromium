// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_checkbox/cr_checkbox.js';
import '//resources/cr_elements/cr_dialog/cr_dialog.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_textarea/cr_textarea.js';
import '//resources/cr_elements/icons.html.js';

import type {CrDialogElement} from '//resources/cr_elements/cr_dialog/cr_dialog.js';
import type {CrTextareaElement} from '//resources/cr_elements/cr_textarea/cr_textarea.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './ai_feedback_dialog.css.js';
import {getHtml} from './ai_feedback_dialog.html.js';
import {AiNegativeFeedbackReason} from './ai_playback_types.js';

export interface AiFeedbackOption {
  id: AiNegativeFeedbackReason;
  label: string;
}

// Detail of the 'ai-feedback-submitted' event.
export interface AiFeedbackSubmittedDetail {
  reasons: AiNegativeFeedbackReason[];
  otherText: string;
}

enum AiFeedbackDialogView {
  CHECKLIST,
  OTHER,
}

export interface AiFeedbackDialogElement {
  $: {
    aiFeedbackDialog: CrDialogElement,
  };
}

const AiFeedbackDialogElementBase = I18nMixinLit(CrLitElement);

// The negative feedback dialog for AI Playback. The host creates a new
// instance each time it is opened, so it always starts with no reasons
// selected rather than restoring a previous selection.
export class AiFeedbackDialogElement extends AiFeedbackDialogElementBase {
  static get is() {
    return 'ai-feedback-dialog';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      view_: {type: Number},
      selectedReasons_: {type: Array},
      otherFeedbackText_: {type: String},
    };
  }

  private accessor view_: AiFeedbackDialogView = AiFeedbackDialogView.CHECKLIST;
  protected accessor selectedReasons_: AiNegativeFeedbackReason[] = [];
  protected accessor otherFeedbackText_: string = '';
  // Gated behind ReadAnythingAiPlaybackFeedbackOther separately from the main
  // AI Playback UI until product and privacy review approve free-text launch.
  protected readonly isOtherEnabled_: boolean =
      loadTimeData.getBoolean('aiPlaybackFeedbackOtherEnabled');

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('view_')) {
      const previousView = changedPrivateProperties.get('view_');
      // Keep the native <dialog> accessible name scoped to the active view's
      // title rather than concatenating #backButton's label inside <h2>.
      this.$.aiFeedbackDialog.setTitleAriaLabel(
          this.isChecklistView_() ? this.i18n('aiPlaybackFeedbackDialogTitle') :
                                    this.i18n('aiPlaybackFeedbackReasonOther'));
      const isOpen = this.isConnected && this.$.aiFeedbackDialog.open;
      if (this.view_ === AiFeedbackDialogView.OTHER) {
        const textarea = this.shadowRoot.querySelector<CrTextareaElement>(
            '#otherFeedbackInput');
        // cr-textarea only sets aria-label via `label`, which also renders a
        // visible label; label the inner textarea directly instead.
        textarea?.$.input.setAttribute(
            'aria-label', this.i18n('aiPlaybackFeedbackOtherSubtitle'));
        if (isOpen) {
          textarea?.focusInput();
        }
      } else if (previousView === AiFeedbackDialogView.OTHER && isOpen) {
        this.shadowRoot.querySelector<HTMLElement>('#otherOptionRow')?.focus();
      }
    }
  }

  protected readonly reasonOptions_: AiFeedbackOption[] = [
    {
      id: AiNegativeFeedbackReason.NOT_FACTUALLY_CORRECT,
      label: loadTimeData.getString(
          'aiPlaybackFeedbackReasonNotFactuallyCorrect'),
    },
    {
      id: AiNegativeFeedbackReason.BAD_VOICE,
      label: loadTimeData.getString('aiPlaybackFeedbackReasonBadVoice'),
    },
    {
      id: AiNegativeFeedbackReason.NOT_ENGAGING,
      label: loadTimeData.getString('aiPlaybackFeedbackReasonNotEngaging'),
    },
    {
      id: AiNegativeFeedbackReason.OFFENSIVE,
      label: loadTimeData.getString('aiPlaybackFeedbackReasonOffensive'),
    },
    {
      id: AiNegativeFeedbackReason.TECHNICAL_ISSUE,
      label: loadTimeData.getString('aiPlaybackFeedbackReasonTechnicalIssue'),
    },
  ];

  protected onReasonCheckedChanged_(e: CustomEvent<{value: boolean}>) {
    const reason = (e.currentTarget as HTMLElement).dataset['reason'] as
        AiNegativeFeedbackReason;
    if (!reason) {
      return;
    }
    if (e.detail.value && !this.selectedReasons_.includes(reason)) {
      this.selectedReasons_ = [...this.selectedReasons_, reason];
    } else if (!e.detail.value) {
      this.selectedReasons_ =
          this.selectedReasons_.filter(item => item !== reason);
    }
  }

  protected isChecklistView_(): boolean {
    return this.view_ === AiFeedbackDialogView.CHECKLIST;
  }

  protected onOtherRowClick_() {
    if (!this.isOtherEnabled_) {
      return;
    }
    this.view_ = AiFeedbackDialogView.OTHER;
  }

  protected onBackClick_() {
    this.view_ = AiFeedbackDialogView.CHECKLIST;
  }

  protected onOtherTextValueChanged_(e: CustomEvent<{value: string}>) {
    this.otherFeedbackText_ = e.detail.value;
  }

  protected canSubmit_(): boolean {
    return this.selectedReasons_.length > 0 ||
        this.otherFeedbackText_.trim().length > 0;
  }

  protected onCancelButtonClick_() {
    this.$.aiFeedbackDialog.cancel();
  }

  protected onSubmitClick_() {
    if (!this.canSubmit_()) {
      return;
    }
    const otherText = this.otherFeedbackText_.trim();
    const detail: AiFeedbackSubmittedDetail = {
      reasons: [...this.selectedReasons_],
      otherText,
    };
    this.fire('ai-feedback-submitted', detail);
    this.$.aiFeedbackDialog.close();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ai-feedback-dialog': AiFeedbackDialogElement;
  }
}

customElements.define(AiFeedbackDialogElement.is, AiFeedbackDialogElement);
